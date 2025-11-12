#include "ix.h"
#include "pf.h"
#include "bits/stdc++.h"

using namespace std;

static string MakeIndexFileName(const char* relName, int attrNo) {
    string fname(relName);
    fname += "_";
    fname += to_string(attrNo);
    fname += ".idx";
    return fname;
}

// ---------------------------
// IX_Manager implementation
// ---------------------------
IX_Manager::IX_Manager(PF_Manager& pfMgr) : pfMgr(&pfMgr) {}

IX_Manager::~IX_Manager() {}

// CreateIndex:
// - create physical file via PF_Manager
// - open it, allocate page0 and page1
// - write IX_FileHeader to page0 and an empty leaf page to page1
// - append an IndexCatEntry into indexcat.tbl
RC IX_Manager::CreateIndex(const char* relName, int attrNo, AttrType attrType, int attrLength) {
    if (!relName) return IX_INVALID;

    string fname = MakeIndexFileName(relName, attrNo);

    // 1) create physical file
    RC rc = pfMgr->CreateFile(fname.c_str());
    if (rc != 0) {
        cerr << "[IX_Manager] CreateFile failed for " << fname << " rc=" << rc << endl;
        return rc;
    }

    // 2) open the file to initialize header + root
    PF_FileHandle pfFH;
    rc = pfMgr->OpenFile(fname.c_str(), pfFH);
    if (rc != 0) {
        cerr << "[IX_Manager] OpenFile failed for " << fname << " rc=" << rc << endl;
        return rc;
    }

    // Allocate page 0 (header page)
    PF_PageHandle ph0;
    rc = pfFH.AllocatePage(ph0);
    if (rc != 0) {
        pfMgr->CloseFile(pfFH);
        cerr << "[IX_Manager] Allocate page0 failed rc=" << rc << endl;
        return rc;
    }
    PageNum p0;
    ph0.GetPageNum(p0);
    char* p0data = nullptr;
    ph0.GetData(p0data);
    if (!p0data) {
        pfFH.UnpinPage(p0);
        pfMgr->CloseFile(pfFH);
        return IX_INVALID;
    }

    // Prepare header with placeholder values; we will create root next
    IX_FileHeader hdr;
    hdr.attrType = attrType;
    hdr.attrLength = attrLength;
    hdr.rootPage = -1;   // will set after creating root leaf
    hdr.firstFree = -1;  // no free pages yet
    hdr.numPages = 1;    // at least page0 exists
    hdr.keyCount = 0;

    // Temporarily write header to page0 (we'll update rootPage later)
    memcpy(p0data, &hdr, sizeof(IX_FileHeader));
    pfFH.MarkDirty(p0);
    pfFH.UnpinPage(p0);

    // 3) allocate initial root leaf page (page 1)
    PF_PageHandle ph1;
    rc = pfFH.AllocatePage(ph1);
    if (rc != 0) {
        // cleanup: close file (we leave file on disk as empty header)
        pfMgr->CloseFile(pfFH);
        cerr << "[IX_Manager] Allocate page1 failed rc=" << rc << endl;
        return rc;
    }
    PageNum p1;
    ph1.GetPageNum(p1);
    char* p1data = nullptr;
    ph1.GetData(p1data);
    if (!p1data) {
        pfFH.UnpinPage(p1);
        pfMgr->CloseFile(pfFH);
        return IX_INVALID;
    }

    // Initialize page1 as an empty leaf page
    IX_PageHdr pageHdr;
    pageHdr.isLeaf = true;
    pageHdr.keyCount = 0;
    pageHdr.parent = -1;
    pageHdr.nextLeaf = -1;
    pageHdr.freeSpaceOffset = sizeof(IX_PageHdr);
    // write page header at beginning of page1 data
    memcpy(p1data, &pageHdr, sizeof(IX_PageHdr));
    pfFH.MarkDirty(p1);
    pfFH.UnpinPage(p1);

    // 4) update file header (rootPage = p1, numPages = 2)
    // re-open page0 to write updated header (or use GetThisPage)
    PF_PageHandle ph0w;
    rc = pfFH.GetThisPage(p0, ph0w);
    if (rc != 0) {
        pfMgr->CloseFile(pfFH);
        cerr << "[IX_Manager] GetThisPage page0 failed rc=" << rc << endl;
        return rc;
    }
    char* p0dataw = nullptr;
    ph0w.GetData(p0dataw);
    hdr.rootPage = p1;
    hdr.firstFree = -1;
    hdr.numPages = 2;
    hdr.keyCount = 0;
    memcpy(p0dataw, &hdr, sizeof(IX_FileHeader));
    pfFH.MarkDirty(p0);
    pfFH.UnpinPage(p0);

    // 5) close file
    pfMgr->CloseFile(pfFH);

    // 6) register in indexcat.tbl (append)
    IndexCatEntry entry;
    memset(&entry, 0, sizeof(IndexCatEntry));
    strncpy(entry.relName, relName, MAXNAME);
    // we don't know attribute name here; caller supplies attrNo - store attrNo in indexNo
    entry.indexNo = attrNo;
    snprintf(entry.indexFileName, MAXNAME, "%s", fname.c_str());
    // attrName left empty if caller didn't provide; could be filled by higher layer

    ofstream idxOut("indexcat.tbl", ios::binary | ios::app);
    if (!idxOut.is_open()) {
        cerr << "[IX_Manager] Warning: cannot open indexcat.tbl to register index\n";
    }
    else {
        idxOut.write((char*)&entry, sizeof(IndexCatEntry));
        idxOut.close();
    }

    return IX_OK;
}

// DestroyIndex:
// - remove index file from disk via PF_Manager::DestroyFile
// - remove its entry in indexcat.tbl (rewrite excluding the entry)
RC IX_Manager::DestroyIndex(const char* relName, int attrNo) {
    if (!relName) return IX_INVALID;

    string fname = MakeIndexFileName(relName, attrNo);

    // remove file via PF
    RC rc = pfMgr->DestroyFile(fname.c_str());
    if (rc != 0) {
        cerr << "[IX_Manager] DestroyFile failed for " << fname << " rc=" << rc << endl;
        // continue to attempt removing catalog entry anyway
    }

    // rewrite indexcat.tbl excluding matching entries
    vector<IndexCatEntry> entries;
    ifstream idxIn("indexcat.tbl", ios::binary);
    if (idxIn.is_open()) {
        IndexCatEntry e;
        while (idxIn.read((char*)&e, sizeof(IndexCatEntry))) {
            // match by relName and indexNo(attrNo) and filename
            if (strcmp(e.relName, relName) == 0 && e.indexNo == attrNo) {
                // skip this
                continue;
            }
            entries.push_back(e);
        }
        idxIn.close();
    }

    ofstream idxOut("indexcat.tbl", ios::binary | ios::trunc);
    if (idxOut.is_open()) {
        for (auto& ee : entries) idxOut.write((char*)&ee, sizeof(IndexCatEntry));
        idxOut.close();
    }
    else {
        cerr << "[IX_Manager] Warning: cannot rewrite indexcat.tbl\n";
    }

    return IX_OK;
}

// OpenIndex:
// - Open PF file, allocate PF_FileHandle on heap, call ixHandle.SetPFFileHandle(ptr),
// - call ixHandle.LoadHeader() to cache header and optionally construct bplustree helper
RC IX_Manager::OpenIndex(const char* relName, int attrNo, IX_IndexHandle& ixHandle) {
    if (!relName) return IX_INVALID;

    string fname = MakeIndexFileName(relName, attrNo);

    PF_FileHandle* pfFH = new PF_FileHandle();
    RC rc = pfMgr->OpenFile(fname.c_str(), *pfFH);
    if (rc != 0) {
        delete pfFH;
        cerr << "[IX_Manager] OpenFile failed for " << fname << " rc=" << rc << endl;
        return rc;
    }

    // bind to ixHandle
    ixHandle.SetPFFileHandle(pfFH);

    // load header into ixHandle (will be implemented in ix_indexhandle.cpp)
    rc = ixHandle.LoadHeader();
    if (rc != 0) {
        // cleanup on error
        pfMgr->CloseFile(*pfFH);
        delete pfFH;
        return rc;
    }

    // B+ tree helper will be created by ixHandle.LoadHeader() or lazily on first use.
    return IX_OK;
}

// CloseIndex:
// - flush header (if changed) and close PF file and free PF_FileHandle memory
RC IX_Manager::CloseIndex(IX_IndexHandle& ixHandle) {
    PF_FileHandle* pfFH = ixHandle.GetPFFileHandle();
    if (!pfFH) return IX_INVALID;

    // flush header
    ixHandle.FlushHeader();

    // close file via PF_Manager
    RC rc = pfMgr->CloseFile(*pfFH);
    if (rc != 0) {
        cerr << "[IX_Manager] CloseFile failed rc=" << rc << endl;
        // still attempt to delete pointer
    }

    // free PF_FileHandle memory allocated in OpenIndex
    delete pfFH;
    ixHandle.SetPFFileHandle(nullptr);

    return IX_OK;
}
