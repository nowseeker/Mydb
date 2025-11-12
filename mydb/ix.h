#pragma once
#include "db.h"
#include "pf.h"
#include "rm.h"
#include "catalog.h"    // 引用已有的数据字典定义（RelCatEntry / AttrCatEntry）. :contentReference[oaicite:1]{index=1}

/*
  IX layer common header
  - IX_Manager: create/open/destroy/close index files
  - IX_IndexHandle: operate a single index file (insert/delete/find)
  - IX_IndexScan: range scan over an index
  - IX_FileHeader / IX_PageHdr: on-disk headers
  - IndexCatEntry: index catalog entry (indexcat.tbl)
*/



// Index catalog entry (persisted in indexcat.tbl)
struct IndexCatEntry {
    char relName[MAXNAME + 1];     // relation name
    char attrName[MAXNAME + 1];    // attribute name
    int  indexNo;                  // index number (within relation)
    char indexFileName[MAXNAME + 1]; // physical index filename, e.g. "<rel>_<attrno>.idx"
};

// On-disk index file header (page 0)
struct IX_FileHeader {
    AttrType attrType;     // key type (INT, FLOAT, STRING)
    int attrLength;        // key length in bytes (for STRING means max length)
    PageNum rootPage;      // root page number of the B+ tree (or -1 if empty)
    PageNum firstFree;     // first free page in free list (or -1)
    int numPages;          // total pages in file
    int keyCount;          // total number of keys (index entries)
};

// Per-page header used for B+ tree pages
struct IX_PageHdr {
    bool isLeaf;           // whether this page is a leaf
    int  keyCount;         // number of keys stored in this page
    PageNum parent;        // parent page number (-1 for root)
    PageNum nextLeaf;      // for leaf pages: pointer to next leaf (or -1)
    int  freeSpaceOffset;  // offset of free space area (for flexible layout)
    // Note: actual keys/ptrs stored after this header in a page buffer
};

// Forward declarations
class IX_IndexHandle;
class IX_Manager;
class IX_IndexScan;
class IX_BPlusTree; // implemented in bplustree.h/cpp

// -----------------------------------------------------------------------------
// IX_Manager - manages creation, destruction, opening, closing of index files
// Uses PF_Manager to create/delete/open physical files and constructs IX_IndexHandle
// -----------------------------------------------------------------------------
class IX_Manager {
public:
    IX_Manager(PF_Manager& pfMgr);
    ~IX_Manager();

    // Create an index file for relation relName on attribute number attrNo.
    // attrType and attrLength describe the attribute's type/length.
    // This must: create PF file, initialize file header page (IX_FileHeader),
    // create an initial empty root leaf page, and register IndexCatEntry (indexcat.tbl).
    RC CreateIndex(const char* relName, int attrNo, AttrType attrType, int attrLength);

    // Destroy an index file (delete physical file and remove indexcat entry)
    RC DestroyIndex(const char* relName, int attrNo);

    // Open an existing index file and populate ixHandle (calls PF_Manager::OpenFile)
    RC OpenIndex(const char* relName, int attrNo, IX_IndexHandle& ixHandle);

    // Close an opened index file (flush header if changed then PF_Manager::CloseFile)
    RC CloseIndex(IX_IndexHandle& ixHandle);

private:
    PF_Manager* pfMgr; // pointer to PF manager (not owned)
};

// -----------------------------------------------------------------------------
// IX_IndexHandle - handle for an opened index file
// - Similar role to RM_FileHandle: holds PF_FileHandle pointer and cached header.
// - All operations must call into B+ tree implementation (in ix_btree.cpp)
// -----------------------------------------------------------------------------
// -----------------------------------------------------------------------------
// IX_IndexHandle - handle for an opened index file
// -----------------------------------------------------------------------------
class IX_IndexHandle {
    friend class IX_Manager;
public:
    IX_IndexHandle();
    ~IX_IndexHandle();

    // 绑定 PF 层文件句柄
    RC SetPFFileHandle(PF_FileHandle* pfFH);

    // 读取/写回索引文件头 (第 0 页)
    RC LoadHeader();
    RC FlushHeader();

    // 插入 / 删除 / 查找 (key, rid)
    RC InsertEntry(const void* pData, const RID& rid);
    RC DeleteEntry(const void* pData, const RID& rid);
    RC FindEntry(const void* pData, RID& rid);

    // 刷新缓冲页到磁盘
    RC ForcePages();

    // 获取内部状态
    PF_FileHandle* GetPFFileHandle() const { return pfFileHandle; }
    const IX_FileHeader& GetFileHeader() const { return fileHdr; }
    bool IsHeaderChanged() const { return headerChanged; }

private:
    // 内部工具函数
    RC WriteFileHeaderToPage0();   // 将 fileHdr 写入第 0 页
    RC InitNewIndex();             // 创建空索引：初始化文件头与根页

private:
    PF_FileHandle* pfFileHandle;   // PF 层文件句柄
    IX_FileHeader fileHdr;         // 索引文件头缓存
    bool headerChanged;            // 文件头是否修改
    IX_BPlusTree* bptree;          // B+树算法层（封装）
};
//class IX_IndexHandle {
//    friend class IX_Manager;
//public:
//    IX_IndexHandle();
//    ~IX_IndexHandle();
//
//    // Bind PF_FileHandle created/opened by IX_Manager
//    RC SetPFFileHandle(PF_FileHandle* pfFH);
//
//    // Persist/Load header
//    RC LoadHeader();    // load IX_FileHeader from page 0 into fileHdr
//    RC FlushHeader();   // write cached fileHdr back to page 0 if headerChanged
//
//    // Insert a (key, rid) entry into the index
//    // pData points to a key value in the caller's format (caller must ensure proper length/type)
//    RC InsertEntry(const void* pData, const RID& rid);
//
//    // Delete a (key, rid) entry from the index (delete only one matching entry)
//    RC DeleteEntry(const void* pData, const RID& rid);
//
//    // Find an entry: if key is found, return one matching RID (if multiple, returns any)
//    RC FindEntry(const void* pData, RID& rid);
//
//    // Force index file pages to disk
//    RC ForcePages();
//
//    // Accessors
//    PF_FileHandle* GetPFFileHandle() const { return pfFileHandle; }
//    const IX_FileHeader& GetFileHeader() const { return fileHdr; }
//    bool IsHeaderChanged() const { return headerChanged; }
//
//private:
//    // lower-level helpers - implemented internally
//    RC WriteFileHeaderToPage0();   // write fileHdr into page 0
//    RC AllocateRootLeaf();         // create initial empty root leaf page (used at CreateIndex)
//
//private:
//    PF_FileHandle* pfFileHandle; // PF file handle (owned by PF_Manager context)
//    IX_FileHeader fileHdr;       // cached file header (page 0)
//    bool headerChanged;          // whether cached header modified and needs flush
//    IX_BPlusTree* bptree;        // pointer to in-memory helper (constructed on Open)
//};

// -----------------------------------------------------------------------------
// IX_IndexScan - perform index range scans
// -----------------------------------------------------------------------------
class IX_IndexScan {
public:
    IX_IndexScan();
    ~IX_IndexScan();

    // Open a scan on an opened index handle.
    // compOp is comparison operator (EQ_OP, LT_OP, GT_OP, LE_OP, GE_OP, NE_OP)
    // value points to the comparison value (for NO_OP, value may be nullptr).
    RC OpenScan(IX_IndexHandle& ixHandle, CompOp compOp, const void* value);

    // Get next matching entry's RID. Returns IX_EOF when no more entries.
    RC GetNextEntry(RID& rid);

    // Close scan and release resources
    RC CloseScan();

private:
    IX_IndexHandle* ixHandle;   // index being scanned (non-owning)
    CompOp compOp;
    std::vector<char> compValue; // value buffer (copied)
    PageNum curLeafPage;        // current leaf page being scanned
    int curSlotIndex;           // slot index within current leaf
    bool scanOpen;
};

// -----------------------------------------------------------------------------
// Error codes specific to IX layer (extend project RC namespace)
#define IX_OK 0
#define IX_EOF (-116)    // no more entries
#define IX_INVALID (-117)
#define IX_PAGE_FULL (-118)

