#include "ix.h"
#include "bplustree.h"
#include <cstring>
#include <iostream>

// -----------------------------------------------------------------------------
// IX_IndexHandle implementation
// -----------------------------------------------------------------------------
IX_IndexHandle::IX_IndexHandle()
    : pfFileHandle(nullptr), headerChanged(false), bptree(nullptr) {
    memset(&fileHdr, 0, sizeof(IX_FileHeader));
}

IX_IndexHandle::~IX_IndexHandle() {
    // flush header if needed (best-effort)
    if (pfFileHandle && headerChanged) {
        FlushHeader();
    }
    // delete B+tree helper if exists (doesn't close PF handle)
    if (bptree) {
        delete bptree;
        bptree = nullptr;
    }
    // Note: we do NOT close/delete pfFileHandle here ¡ª IX_Manager handles PF_FileHandle lifetime.
}

// Bind PF_FileHandle (called by IX_Manager::OpenIndex)
RC IX_IndexHandle::SetPFFileHandle(PF_FileHandle* pfFH) {
    // If previously bound, clear existing structures first
    if (bptree) {
        delete bptree;
        bptree = nullptr;
    }
    pfFileHandle = pfFH;
    headerChanged = false;
    memset(&fileHdr, 0, sizeof(IX_FileHeader));
    return IX_OK;
}

// LoadHeader: read page 0 into fileHdr and construct bptree helper
RC IX_IndexHandle::LoadHeader() {
    if (!pfFileHandle) return IX_INVALID;

    PF_PageHandle ph;
    RC rc = pfFileHandle->GetThisPage(0, ph);
    if (rc != 0) return rc;

    char* data = nullptr;
    ph.GetData(data);
    if (!data) {
        pfFileHandle->UnpinPage(0);
        return IX_INVALID;
    }

    // If file is newly created but uninitialized, ensure minimal validation
    // Copy header data
    memcpy(&fileHdr, data, sizeof(IX_FileHeader));

    // Mark header as loaded (not necessarily changed)
    headerChanged = false;

    // create bplustree helper if not present
    if (bptree) {
        delete bptree;
        bptree = nullptr;
    }
    bptree = new IX_BPlusTree(pfFileHandle, &fileHdr);

    // Unpin page 0
    pfFileHandle->UnpinPage(0);
    return IX_OK;
}

// Write cached fileHdr into page 0
RC IX_IndexHandle::WriteFileHeaderToPage0() {
    if (!pfFileHandle) return IX_INVALID;

    PF_PageHandle ph;
    RC rc = pfFileHandle->GetThisPage(0, ph);
    if (rc != 0) return rc;

    char* data = nullptr;
    ph.GetData(data);
    if (!data) {
        pfFileHandle->UnpinPage(0);
        return IX_INVALID;
    }

    memcpy(data, &fileHdr, sizeof(IX_FileHeader));
    pfFileHandle->MarkDirty(0);
    pfFileHandle->UnpinPage(0);
    headerChanged = false;
    return IX_OK;
}

// FlushHeader: write header if changed
RC IX_IndexHandle::FlushHeader() {
    if (!pfFileHandle) return IX_INVALID;
    if (!headerChanged) return IX_OK;
    return WriteFileHeaderToPage0();
}

// AllocateRootLeaf: initialize a new root leaf (used for empty index initialization)
// Note: normally CreateIndex in IX_Manager already does this; this function can be used
// by callers that need to ensure a root exists.
RC IX_IndexHandle::InitNewIndex() {
    if (!pfFileHandle) return IX_INVALID;

    // If fileHdr already indicates pages, we assume index exists
    if (fileHdr.numPages >= 1 && fileHdr.rootPage >= 0) {
        return IX_OK;
    }

    // Allocate page0 if not exist (we assume PF file has been created and at least one page exists;
    // but to be robust, check attempting to get page 0)
    PF_PageHandle ph0;
    RC rc = pfFileHandle->GetThisPage(0, ph0);
    if (rc != 0) {
        // page0 doesn't exist; allocate it
        rc = pfFileHandle->AllocatePage(ph0);
        if (rc != 0) return rc;
    }

    PageNum p0;
    ph0.GetPageNum(p0);
    char* p0data = nullptr;
    ph0.GetData(p0data);
    if (!p0data) {
        pfFileHandle->UnpinPage(p0);
        return IX_INVALID;
    }

    // initialize header default
    fileHdr.attrType = fileHdr.attrType; // no-op if not set
    fileHdr.attrLength = fileHdr.attrLength; // keep caller-provided or zero
    fileHdr.rootPage = -1;
    fileHdr.firstFree = -1;
    fileHdr.numPages = 1;
    fileHdr.keyCount = 0;

    // write header to page0
    memcpy(p0data, &fileHdr, sizeof(IX_FileHeader));
    pfFileHandle->MarkDirty(p0);
    pfFileHandle->UnpinPage(p0);

    // allocate root leaf page
    PF_PageHandle ph1;
    rc = pfFileHandle->AllocatePage(ph1);
    if (rc != 0) return rc;
    PageNum p1;
    ph1.GetPageNum(p1);
    char* p1data = nullptr;
    ph1.GetData(p1data);
    if (!p1data) {
        pfFileHandle->UnpinPage(p1);
        return IX_INVALID;
    }

    // init IX_PageHdr for leaf
    IX_PageHdr pageHdr;
    pageHdr.isLeaf = true;
    pageHdr.keyCount = 0;
    pageHdr.parent = -1;
    pageHdr.nextLeaf = -1;
    pageHdr.freeSpaceOffset = sizeof(IX_PageHdr);
    memcpy(p1data, &pageHdr, sizeof(IX_PageHdr));
    pfFileHandle->MarkDirty(p1);
    pfFileHandle->UnpinPage(p1);

    // update file header
    fileHdr.rootPage = p1;
    fileHdr.numPages = 2;
    fileHdr.firstFree = -1;
    fileHdr.keyCount = 0;
    headerChanged = true;

    // ensure bptree exists and reflects header
    if (bptree) delete bptree;
    bptree = new IX_BPlusTree(pfFileHandle, &fileHdr);

    return IX_OK;
}

// InsertEntry: insert (key, rid) via B+ tree
RC IX_IndexHandle::InsertEntry(const void* pData, const RID& rid) {
    if (!pfFileHandle || !pData) return IX_INVALID;

    // Ensure header loaded and bptree exists
    if (!bptree) {
        // lazy load header if not loaded yet
        RC rc = LoadHeader();
        if (rc != IX_OK) return rc;
    }

    // If no root yet, ensure tree initialized
    if (fileHdr.rootPage < 0) {
        RC rc = InitNewIndex();
        if (rc != IX_OK) return rc;
    }

    // call bplustree insert
    RC rc = bptree->Insert(pData, rid);
    if (rc != IX_OK) return rc;

    // bplustree implementation updates fileHdr->keyCount when insert succeeds
    headerChanged = true;
    return IX_OK;
}

// DeleteEntry: delete (key,rid) via B+ tree
RC IX_IndexHandle::DeleteEntry(const void* pData, const RID& rid) {
    if (!pfFileHandle || !pData) return IX_INVALID;
    if (!bptree) {
        RC rc = LoadHeader();
        if (rc != IX_OK) return rc;
    }
    RC rc = bptree->Delete(pData, rid);
    if (rc != IX_OK) return rc;
    headerChanged = true;
    return IX_OK;
}

// FindEntry: find one matching RID for the key
RC IX_IndexHandle::FindEntry(const void* pData, RID& rid) {
    if (!pfFileHandle || !pData) return IX_INVALID;
    if (!bptree) {
        RC rc = LoadHeader();
        if (rc != IX_OK) return rc;
    }
    return bptree->Search(pData, rid);
}

// ForcePages: flush via PF_FileHandle
RC IX_IndexHandle::ForcePages() {
    if (!pfFileHandle) return IX_INVALID;
    return pfFileHandle->ForcePages();
}
