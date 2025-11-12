#pragma once

#include "ix.h"
#include "pf.h"
#include "rm.h"    // for RID, AttrType etc.

/*
 bplustree.h

 Implements a B+ tree helper class used by IX_IndexHandle.
 The B+ tree implementation is responsible for:
  - searching down the tree to find leaf pages
  - inserting (with splits)
  - deleting (with merges/redistribution)
  - supporting searches / range scans (leaf chaining)

 The IX layer (ix_indexhandle.cpp) will construct an IX_BPlusTree
 with a PF_FileHandle* and IX_FileHeader* (cached header from page 0).
 The B+ tree uses PF_FileHandle to load/modify pages via GetThisPage/AllocatePage/MarkDirty/UnpinPage.
*/

/* Maximum page size constant is defined in PF layer (PF_PAGE_SIZE) */

/* Comparison utility: compare two keys according to attribute type & length */
int IX_CompareKeys(const void* a, const void* b, AttrType type, int length);

/* B+ tree node abstraction that maps a disk page into in-memory operations.
   A BPT_Node instance does not own page memory: it maps onto page buffer
   returned via PF_PageHandle::GetData(). All modifications must be followed
   by calling MarkDirty(pageNum) on PF_FileHandle and UnpinPage(pageNum) when done.

   The serialized layout of a node's page (logical view) is:
   [IX_PageHdr][slot/key/pointer area ...][record data area ...]
   Concrete offsets/packing performed by implementation in bplustree.cpp.
*/
class BPT_Node {
public:
    BPT_Node(PF_FileHandle* pfh, PageNum pageNum, IX_FileHeader* fileHdr, bool forNew = false);
    ~BPT_Node();

    // initialize a new node (leaf/non-leaf)
    RC Init(bool isLeaf, PageNum parent = -1);

    // load existing node (reads page buffer)
    RC Load();

    // persist any modified header/backing data (calls PF_FileHandle->MarkDirty)
    RC Persist();

    // accessors
    bool IsLeaf() const;
    int  KeyCount() const;
    PageNum GetPageNum() const;
    PageNum GetParent() const;
    void SetParent(PageNum p);

    PageNum GetNextLeaf() const;
    void SetNextLeaf(PageNum nxt);

    // Key/pointer operations:
    // - In leaf: keys[i] paired with rids[i]
    // - In internal: keys[i] paired with childs[i+1] (convention)
    RC GetKey(int idx, void* outBuf) const;
    RC SetKey(int idx, const void* key);
    RC InsertKeyAt(int idx, const void* key, const RID& ridOrChild); // in leaf rid; in non-leaf child pageNum encoded in RID.page
    RC RemoveKeyAt(int idx, RID& outRidOrChild); // remove key+ptr, return removed ptr

    // Find first position where key <= node.keys[pos] (i.e. lower_bound)
    int FindKeyPosition(const void* key) const;

    // For leaf nodes: get RID at position
    RID GetRIDAt(int idx) const;

    // split this node: create rhs node (new page allocated by caller),
    // move half of keys to rhs; return median key (to be inserted in parent).
    RC Split(PageNum rhsPage, void* medianKeyOut, BPT_Node& rhsNode);

    // merge rhs into this node (this is left node), assumes compatibility
    RC Merge(BPT_Node& rhsNode);

    // check whether node has room for an entry (given key size and RID size)
    bool HasRoomForInsert(int keyLen, int ridSize) const;

    // debug
    void Print(std::ostream& os) const;

    // mark page dirty / unpin helpers (wrappers around pfh)
    void MarkDirty();
    void Unpin();

//private:
    PF_FileHandle* pfh;
    PageNum pageNum;
    IX_FileHeader* fileHdr;
    bool loaded;
    bool dirty;

    // In-memory cached pointers (point into page buffer):
    char* pageBuf;       // pointer returned from PF_PageHandle::GetData
    // page buffer layout helpers are internal implementation detail
    // and will be handled in bplustree.cpp
};

/* IX_BPlusTree - high-level B+ tree algorithm implementation
   Provides public methods used by IX_IndexHandle:
     - Insert(key, rid)
     - Delete(key, rid)
     - Search(key, ridOut)
     - FindRange(startKey, compOp, value)  (range scans supported via IX_IndexScan)
*/
class IX_BPlusTree {
public:
    IX_BPlusTree(PF_FileHandle* pfh, IX_FileHeader* hdr);
    ~IX_BPlusTree();

    // Insert (key, rid) into tree. Uses node splits & updates fileHdr.rootPage as needed.
    RC Insert(const void* key, const RID& rid);

    // Delete (key, rid) from tree. Uses merge/redistribute logic. If key not found return IX_INVALID or specific RC.
    RC Delete(const void* key, const RID& rid);

    // Exact search (find one RID matching key). If found returns IX_OK and sets ridOut.
    RC Search(const void* key, RID& ridOut);

    // Range search: find first leaf+slot satisfying compOp and value.
    // Returns pageNum and slot index where scan should start (or IX_EOF).
    RC FindFirstMatchingLeaf(const void* value, CompOp compOp, PageNum& leafPageOut, int& slotIndexOut);

    // Utility: print tree structure (for debugging)
    void PrintTree(std::ostream& os);

private:
    PF_FileHandle* pfh;      // PF file handle used to access pages
    IX_FileHeader* fileHdr;  // pointer to cached file header (owned by IX_IndexHandle)
    int keyLength;           // key length in bytes (from fileHdr->attrLength)
    AttrType keyType;        // attr type

    // Internal helpers implementing recursive algorithms
    RC InsertRecursive(PageNum pageNum, const void* key, const RID& rid, void*& upKey, PageNum& newChildPage);
    RC DeleteRecursive(PageNum pageNum, const void* key, const RID& rid, bool& shrunk);

    // helpers for splitting/merging at node level (wrap BPT_Node methods)
    RC SplitNode(BPT_Node& node, PageNum& newPageNum, void* medianKey);
    RC MergeNodes(BPT_Node& left, BPT_Node& right, const void* parentKey);

    // find leaf page for a key (returns pageNum pinned via GetThisPage; caller must unpin)
    RC FindLeaf(PageNum startRoot, const void* key, PageNum& leafPageOut);

    // compare key helper (uses IX_CompareKeys)
    inline int CompareKeys(const void* a, const void* b) const {
        return IX_CompareKeys(a, b, keyType, keyLength);
    }

    // allocate a new page and initialize as node
    RC AllocateNode(PageNum& pageNumOut, bool isLeaf);

    // free a page (if tree supports page reuse) - optional
    RC FreeNode(PageNum pageNum);

    // utility to decide minimum occupancy (e.g., ceil(order/2) - depends on node capacity)
    int MinimumKeysPerNode() const;

    // debug printing helpers
    void PrintNodeRecursive(PageNum pageNum, std::ostream& os, int depth);

    // disallow copying
    IX_BPlusTree(const IX_BPlusTree&) = delete;
    IX_BPlusTree& operator=(const IX_BPlusTree&) = delete;
};



