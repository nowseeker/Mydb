// bplustree.cpp
#include "bplustree.h"
#include <cstring>
#include <cassert>
#include <iostream>

using std::cerr;
using std::endl;
using std::min;
using std::max;
using std::ostream;

/* Utility: compare two keys according to attribute type & length.
   Returns <0 if a<b, 0 if equal, >0 if a>b.
*/
int IX_CompareKeys(const void* a, const void* b, AttrType type, int length) {
    if (!a || !b) return 0;
    if (type == AttrType::INT) {
        int ia = 0, ib = 0;
        memcpy(&ia, a, sizeof(int));
        memcpy(&ib, b, sizeof(int));
        return (ia < ib) ? -1 : (ia > ib) ? 1 : 0;
    }
    else if (type == AttrType::FLOAT) {
        float fa = 0, fb = 0;
        memcpy(&fa, a, sizeof(float));
        memcpy(&fb, b, sizeof(float));
        if (fa < fb) return -1;
        if (fa > fb) return 1;
        return 0;
    }
    else { // STRING: compare up to length bytes
        return strncmp((const char*)a, (const char*)b, (size_t)length);
    }
}

/* ---------------------------
   BPT_Node implementation
   ---------------------------
   Node maps to a single page. We implement a simple fixed slot layout:
   [IX_PageHdr][Keys area][Ptr area]
   For leaf:
     Keys: N slots of keyLen bytes
     Ptrs: N slots of RID (serialized as two ints: page, slot)
   For internal:
     Keys: N slots (separators)
     Ptrs: N+1 child PageNum entries (we will store childs after keys)
   This is a simple layout that favors clarity over extreme packing efficiency.
*/

static inline int RID_SerializeSize() {
    return sizeof(PageNum) + sizeof(SlotNum);
}

BPT_Node::BPT_Node(PF_FileHandle* pfh_, PageNum pageNum_, IX_FileHeader* fileHdr_, bool forNew)
    : pfh(pfh_), pageNum(pageNum_), fileHdr(fileHdr_), loaded(false), dirty(false), pageBuf(nullptr) {
    if (forNew) {
        Init(true, -1); // default to leaf initialization; caller may overwrite
    }
    else {
        Load();
    }
}

BPT_Node::~BPT_Node() {
    if (loaded) {
        // ensure unpinned if still pinned
        Unpin();
    }
}

RC BPT_Node::Init(bool isLeaf, PageNum parent) {
    // Acquire page buffer (page is already allocated and pinned by caller)
    PF_PageHandle ph;
    RC rc = pfh->GetThisPage(pageNum, ph);
    if (rc != 0) return rc;
    char* data = nullptr;
    ph.GetData(data);
    if (!data) {
        pfh->UnpinPage(pageNum);
        return IX_INVALID;
    }

    // initialize header
    IX_PageHdr hdr;
    hdr.isLeaf = isLeaf;
    hdr.keyCount = 0;
    hdr.parent = parent;
    hdr.nextLeaf = -1;
    hdr.freeSpaceOffset = sizeof(IX_PageHdr);
    memcpy(data, &hdr, sizeof(IX_PageHdr));

    // mark dirty and keep buffer pointer for this node
    pfh->MarkDirty(pageNum);
    // keep pageBuf to allow further operations without re-getting (but respect PF semantics)
    pageBuf = data;
    loaded = true;
    dirty = true;
    // Note: do not unpin here; leave to caller to unpin when done
    return IX_OK;
}

RC BPT_Node::Load() {
    if (loaded) return IX_OK;
    PF_PageHandle ph;
    RC rc = pfh->GetThisPage(pageNum, ph);
    if (rc != 0) return rc;
    ph.GetData(pageBuf);
    if (!pageBuf) {
        pfh->UnpinPage(pageNum);
        return IX_INVALID;
    }
    loaded = true;
    dirty = false;
    return IX_OK;
}

RC BPT_Node::Persist() {
    if (!loaded) return IX_INVALID;
    if (dirty) {
        pfh->MarkDirty(pageNum);
        dirty = false;
    }
    return IX_OK;
}

void BPT_Node::MarkDirty() {
    dirty = true;
}

void BPT_Node::Unpin() {
    if (!loaded) return;
    pfh->UnpinPage(pageNum);
    loaded = false;
    pageBuf = nullptr;
}

bool BPT_Node::IsLeaf() const {
    if (!pageBuf) return false;
    IX_PageHdr hdr;
    memcpy(&hdr, pageBuf, sizeof(IX_PageHdr));
    return hdr.isLeaf;
}

int BPT_Node::KeyCount() const {
    if (!pageBuf) return 0;
    IX_PageHdr hdr;
    memcpy(&hdr, pageBuf, sizeof(IX_PageHdr));
    return hdr.keyCount;
}

PageNum BPT_Node::GetPageNum() const { return pageNum; }

PageNum BPT_Node::GetParent() const {
    IX_PageHdr hdr;
    memcpy(&hdr, pageBuf, sizeof(IX_PageHdr));
    return hdr.parent;
}

void BPT_Node::SetParent(PageNum p) {
    IX_PageHdr hdr;
    memcpy(&hdr, pageBuf, sizeof(IX_PageHdr));
    hdr.parent = p;
    memcpy(pageBuf, &hdr, sizeof(IX_PageHdr));
    MarkDirty();
}

PageNum BPT_Node::GetNextLeaf() const {
    IX_PageHdr hdr;
    memcpy(&hdr, pageBuf, sizeof(IX_PageHdr));
    return hdr.nextLeaf;
}

void BPT_Node::SetNextLeaf(PageNum nxt) {
    IX_PageHdr hdr;
    memcpy(&hdr, pageBuf, sizeof(IX_PageHdr));
    hdr.nextLeaf = nxt;
    memcpy(pageBuf, &hdr, sizeof(IX_PageHdr));
    MarkDirty();
}

/* Layout helpers:
   After IX_PageHdr at offset H:
   For leaf:
      keys start at offset H
      keys area size = maxSlots * keyLen
      rids area follows keys area: maxSlots * RID_SerializeSize()
   For internal:
      keys start at offset H
      keys area size = maxSlots * keyLen
      child pointers area follows: (maxSlots+1) * sizeof(PageNum)
   We compute maxSlots from page size, hdr size, keyLen, pointerSize.
*/
static int ComputeMaxSlots(int pageSize, int keyLen, bool isLeaf) {
    int hdr = sizeof(IX_PageHdr);
    int pointerSize = isLeaf ? RID_SerializeSize() : sizeof(PageNum);
    // We require keys + pointers fit into page
    // For leaf: total = hdr + N*(keyLen + pointerSize)
    // For internal: total = hdr + N*keyLen + (N+1)*pointerSize
    // Solve for N conservatively:
    int N = (pageSize - hdr) / (keyLen + pointerSize + 1); // +1 small slack
    if (N < 2) N = 2;
    return N;
}

RC BPT_Node::GetKey(int idx, void* outBuf) const {
    IX_PageHdr hdr;
    memcpy(&hdr, pageBuf, sizeof(IX_PageHdr));
    int keyLen = fileHdr->attrLength;
    bool leaf = hdr.isLeaf;
    int maxSlots = ComputeMaxSlots(PF_PAGE_SIZE, keyLen, leaf);
    if (idx < 0 || idx >= hdr.keyCount) return IX_INVALID;
    int keysOffset = sizeof(IX_PageHdr);
    char* keyPtr = pageBuf + keysOffset + idx * keyLen;
    memcpy(outBuf, keyPtr, keyLen);
    return IX_OK;
}

RC BPT_Node::SetKey(int idx, const void* key) {
    IX_PageHdr hdr;
    memcpy(&hdr, pageBuf, sizeof(IX_PageHdr));
    int keyLen = fileHdr->attrLength;
    if (idx < 0 || idx > hdr.keyCount) return IX_INVALID; // allow append at end
    char* keyPtr = pageBuf + sizeof(IX_PageHdr) + idx * keyLen;
    memcpy(keyPtr, key, keyLen);
    MarkDirty();
    return IX_OK;
}

RC BPT_Node::InsertKeyAt(int idx, const void* key, const RID& ridOrChild) {
    // Insert key at position idx, shift subsequent keys/pointers right
    IX_PageHdr hdr;
    memcpy(&hdr, pageBuf, sizeof(IX_PageHdr));
    int keyLen = fileHdr->attrLength;
    bool leaf = hdr.isLeaf;
    int n = hdr.keyCount;
    if (idx < 0 || idx > n) return IX_INVALID;

    int keysOffset = sizeof(IX_PageHdr);
    char* keysBase = pageBuf + keysOffset;
    // shift keys
    memmove(keysBase + (idx + 1) * keyLen, keysBase + idx * keyLen, (n - idx) * keyLen);
    memcpy(keysBase + idx * keyLen, key, keyLen);

    if (leaf) {
        // pointers are RIDs stored after keys area
        int ridOffset = keysOffset + ComputeMaxSlots(PF_PAGE_SIZE, keyLen, true) * keyLen;
        char* ridBase = pageBuf + ridOffset;
        int ridSize = RID_SerializeSize();
        memmove(ridBase + (idx + 1) * ridSize, ridBase + idx * ridSize, (n - idx) * ridSize);
        // serialize RID (page, slot)
        PageNum p = ridOrChild.Page();
        SlotNum s = ridOrChild.Slot();
        memcpy(ridBase + idx * ridSize, &p, sizeof(PageNum));
        memcpy(ridBase + idx * ridSize + sizeof(PageNum), &s, sizeof(SlotNum));
    }
    else {
        // internal: child pointers area after keys
        int childOffset = keysOffset + ComputeMaxSlots(PF_PAGE_SIZE, keyLen, false) * keyLen;
        char* childBase = pageBuf + childOffset;
        // we store (N+1) childs as PageNum array
        memmove(childBase + (idx + 1 + 1) * sizeof(PageNum), childBase + (idx + 1) * sizeof(PageNum),
            (n - idx) * sizeof(PageNum));
        // the RID passed holds page number in Page() field (we use that)
        PageNum childPage = ridOrChild.Page();
        memcpy(childBase + (idx + 1) * sizeof(PageNum), &childPage, sizeof(PageNum));
    }

    // increase keyCount
    hdr.keyCount = n + 1;
    memcpy(pageBuf, &hdr, sizeof(IX_PageHdr));
    MarkDirty();
    return IX_OK;
}

RC BPT_Node::RemoveKeyAt(int idx, RID& outRidOrChild) {
    IX_PageHdr hdr;
    memcpy(&hdr, pageBuf, sizeof(IX_PageHdr));
    int keyLen = fileHdr->attrLength;
    bool leaf = hdr.isLeaf;
    int n = hdr.keyCount;
    if (idx < 0 || idx >= n) return IX_INVALID;

    int keysOffset = sizeof(IX_PageHdr);
    char* keysBase = pageBuf + keysOffset;
    // copy removed key pointer out if needed
    if (leaf) {
        int ridOffset = keysOffset + ComputeMaxSlots(PF_PAGE_SIZE, keyLen, true) * keyLen;
        char* ridBase = pageBuf + ridOffset;
        PageNum p; SlotNum s;
        memcpy(&p, ridBase + idx * RID_SerializeSize(), sizeof(PageNum));
        memcpy(&s, ridBase + idx * RID_SerializeSize() + sizeof(PageNum), sizeof(SlotNum));
        outRidOrChild = RID(p, s);
        // shift rids left
        memmove(ridBase + idx * RID_SerializeSize(), ridBase + (idx + 1) * RID_SerializeSize(), (n - idx - 1) * RID_SerializeSize());
    }
    else {
        int childOffset = keysOffset + ComputeMaxSlots(PF_PAGE_SIZE, keyLen, false) * keyLen;
        char* childBase = pageBuf + childOffset;
        PageNum childPage;
        memcpy(&childPage, childBase + (idx + 1) * sizeof(PageNum), sizeof(PageNum));
        outRidOrChild = RID(childPage, 0);
        // shift children left
        memmove(childBase + (idx + 1) * sizeof(PageNum), childBase + (idx + 2) * sizeof(PageNum), (n - idx - 1) * sizeof(PageNum));
    }

    // shift keys left
    memmove(keysBase + idx * keyLen, keysBase + (idx + 1) * keyLen, (n - idx - 1) * keyLen);

    hdr.keyCount = n - 1;
    memcpy(pageBuf, &hdr, sizeof(IX_PageHdr));
    MarkDirty();
    return IX_OK;
}

int BPT_Node::FindKeyPosition(const void* key) const {
    IX_PageHdr hdr;
    memcpy(&hdr, pageBuf, sizeof(IX_PageHdr));
    int n = hdr.keyCount;
    int keyLen = fileHdr->attrLength;
    for (int i = 0; i < n; ++i) {
        const char* kptr = pageBuf + sizeof(IX_PageHdr) + i * keyLen;
        int cmp = IX_CompareKeys(kptr, key, fileHdr->attrType, keyLen);
        if (cmp >= 0) return i;
    }
    return n;
}

RID BPT_Node::GetRIDAt(int idx) const {
    int keyLen = fileHdr->attrLength;
    int ridOffset = sizeof(IX_PageHdr) + ComputeMaxSlots(PF_PAGE_SIZE, keyLen, true) * keyLen;
    PageNum p; SlotNum s;
    memcpy(&p, pageBuf + ridOffset + idx * RID_SerializeSize(), sizeof(PageNum));
    memcpy(&s, pageBuf + ridOffset + idx * RID_SerializeSize() + sizeof(PageNum), sizeof(SlotNum));
    return RID(p, s);
}

bool BPT_Node::HasRoomForInsert(int keyLen, int ridSize) const {
    // check header and compute if key+ptr fits in page
    IX_PageHdr hdr;
    memcpy(&hdr, pageBuf, sizeof(IX_PageHdr));
    bool leaf = hdr.isLeaf;
    int maxSlots = ComputeMaxSlots(PF_PAGE_SIZE, keyLen, leaf);
    return (hdr.keyCount < maxSlots);
}

RC BPT_Node::Split(PageNum rhsPage, void* medianKeyOut, BPT_Node& rhsNode) {
    // rhsPage already allocated and rhsNode constructed to map it (caller ensures)
    IX_PageHdr hdr;
    memcpy(&hdr, pageBuf, sizeof(IX_PageHdr));
    int n = hdr.keyCount;
    int keyLen = fileHdr->attrLength;
    bool leaf = hdr.isLeaf;

    int mid = n / 2;

    // copy keys [mid .. n-1] to rhs
    for (int i = mid; i < n; ++i) {
        void* kbuf = malloc(keyLen);
        memcpy(kbuf, pageBuf + sizeof(IX_PageHdr) + i * keyLen, keyLen);
        // get corresponding pointer
        if (leaf) {
            RID r = GetRIDAt(i);
            rhsNode.InsertKeyAt(rhsNode.KeyCount(), kbuf, r);
        }
        else {
            // internal: copy key and child pointers appropriately
            PageNum child;
            int childOffset = sizeof(IX_PageHdr) + ComputeMaxSlots(PF_PAGE_SIZE, keyLen, false) * keyLen;
            memcpy(&child, pageBuf + childOffset + (i + 1) * sizeof(PageNum), sizeof(PageNum));
            rhsNode.InsertKeyAt(rhsNode.KeyCount(), kbuf, RID(child, 0));
        }
        free(kbuf);
    }

    // median key to be pushed up (for internal, median is key at mid; for leaf, use first key of rhs)
    void* median = malloc(keyLen);
    if (leaf) {
        rhsNode.GetKey(0, median);
    }
    else {
        GetKey(mid, median);
    }
    memcpy(medianKeyOut, median, keyLen);
    free(median);

    // remove moved keys from this node: we simply reduce keyCount
    hdr.keyCount = mid;
    memcpy(pageBuf, &hdr, sizeof(IX_PageHdr));
    MarkDirty();

    // set parent relationships
    rhsNode.SetParent(hdr.parent);
    if (leaf) {
        rhsNode.SetNextLeaf(GetNextLeaf());
        SetNextLeaf(rhsNode.GetPageNum());
    }

    return IX_OK;
}

RC BPT_Node::Merge(BPT_Node& rhsNode) {
    // Append rhs keys into this node, adjust nextLeaf if leaf
    IX_PageHdr hdr;
    memcpy(&hdr, pageBuf, sizeof(IX_PageHdr));
    int keyLen = fileHdr->attrLength;
    int start = hdr.keyCount;
    int rhsCount = rhsNode.KeyCount();
    for (int i = 0; i < rhsCount; ++i) {
        char* kbuf = (char*)malloc(keyLen);
        rhsNode.GetKey(i, kbuf);
        RID r = rhsNode.GetRIDAt(i);
        InsertKeyAt(start + i, kbuf, r);
        free(kbuf);
    }
    if (hdr.isLeaf) {
        SetNextLeaf(rhsNode.GetNextLeaf());
    }
    // rhsNode can be freed by caller
    return IX_OK;
}

void BPT_Node::Print(std::ostream& os) const {
    IX_PageHdr hdr;
    memcpy(&hdr, pageBuf, sizeof(IX_PageHdr));
    os << "[Page " << pageNum << " leaf=" << hdr.isLeaf << " keys=" << hdr.keyCount << "]\n";
}

/* ---------------------------
   IX_BPlusTree implementation
   ---------------------------
*/

IX_BPlusTree::IX_BPlusTree(PF_FileHandle* pfh_, IX_FileHeader* hdr_)
    : pfh(pfh_), fileHdr(hdr_), keyLength(hdr_->attrLength), keyType(hdr_->attrType) {
    // nothing more
}

IX_BPlusTree::~IX_BPlusTree() {}

RC IX_BPlusTree::AllocateNode(PageNum& pageNumOut, bool isLeaf) {
    PF_PageHandle ph;
    RC rc = pfh->AllocatePage(ph);
    if (rc != 0) return rc;
    ph.GetPageNum(pageNumOut);
    // initialize via BPT_Node::Init
    BPT_Node tmp(pfh, pageNumOut, fileHdr, true);
    // but tmp.Init already invoked in BPT_Node ctor for new page, ensure leaf flag set
    IX_PageHdr hdr;
    memcpy(&hdr, tmp.pageBuf, sizeof(IX_PageHdr));
    hdr.isLeaf = isLeaf;
    memcpy(tmp.pageBuf, &hdr, sizeof(IX_PageHdr));
    tmp.MarkDirty();
    // leave page pinned to caller? Our contract: AllocateNode leaves page pinned. Unpin when done.
    return IX_OK;
}

RC IX_BPlusTree::FindLeaf(PageNum startRoot, const void* key, PageNum& leafPageOut) {
    if (startRoot < 0) return IX_INVALID;
    PageNum cur = startRoot;
    while (true) {
        PF_PageHandle ph;
        RC rc = pfh->GetThisPage(cur, ph);
        if (rc != 0) return rc;
        char* data = nullptr;
        ph.GetData(data);
        if (!data) { pfh->UnpinPage(cur); return IX_INVALID; }
        IX_PageHdr hdr;
        memcpy(&hdr, data, sizeof(IX_PageHdr));
        if (hdr.isLeaf) {
            // found leaf; leave it pinned and return
            leafPageOut = cur;
            return IX_OK;
        }
        else {
            // find child to descend to
            int n = hdr.keyCount;
            int i;
            // linear search; find first key greater than target
            int keyLen = keyLength;
            int chosen = -1;
            for (i = 0; i < n; ++i) {
                char tmpk[256];
                if (keyLen > 256) return IX_INVALID;
                memcpy(tmpk, data + sizeof(IX_PageHdr) + i * keyLen, keyLen);
                int cmp = CompareKeys(key, tmpk);
                if (cmp < 0) { chosen = i; break; }
            }
            if (chosen == -1) {
                // go to rightmost child
                int childOffset = sizeof(IX_PageHdr) + ComputeMaxSlots(PF_PAGE_SIZE, keyLen, false) * keyLen;
                PageNum child;
                memcpy(&child, data + childOffset + (n) * sizeof(PageNum), sizeof(PageNum));
                pfh->UnpinPage(cur);
                cur = child;
            }
            else {
                int childOffset = sizeof(IX_PageHdr) + ComputeMaxSlots(PF_PAGE_SIZE, keyLen, false) * keyLen;
                PageNum child;
                memcpy(&child, data + childOffset + (chosen) * sizeof(PageNum), sizeof(PageNum));
                pfh->UnpinPage(cur);
                cur = child;
            }
        }
    }
    return IX_OK;
}

RC IX_BPlusTree::Search(const void* key, RID& ridOut) {
    PageNum leaf;
    RC rc = FindLeaf(fileHdr->rootPage, key, leaf);
    if (rc != 0) return rc;
    // leaf is pinned
    PF_PageHandle ph;
    rc = pfh->GetThisPage(leaf, ph); // We already had pinned in FindLeaf? For safety, do GetThisPage
    if (rc != 0) return rc;
    char* data = nullptr;
    ph.GetData(data);
    IX_PageHdr hdr;
    memcpy(&hdr, data, sizeof(IX_PageHdr));
    int keyLen = keyLength;
    int n = hdr.keyCount;
    for (int i = 0; i < n; ++i) {
        char kbuf[256];
        memcpy(kbuf, data + sizeof(IX_PageHdr) + i * keyLen, keyLen);
        if (CompareKeys(kbuf, key) == 0) {
            PageNum p; SlotNum s;
            int ridOffset = sizeof(IX_PageHdr) + ComputeMaxSlots(PF_PAGE_SIZE, keyLen, true) * keyLen;
            memcpy(&p, data + ridOffset + i * RID_SerializeSize(), sizeof(PageNum));
            memcpy(&s, data + ridOffset + i * RID_SerializeSize() + sizeof(PageNum), sizeof(SlotNum));
            ridOut = RID(p, s);
            pfh->UnpinPage(leaf);
            return IX_OK;
        }
    }
    pfh->UnpinPage(leaf);
    return IX_INVALID;
}

RC IX_BPlusTree::Insert(const void* key, const RID& rid) {
    // recursive insert from root
    if (fileHdr->rootPage < 0) {
        // tree empty, allocate root
        PageNum newRoot;
        RC rc = AllocateNode(newRoot, true);
        if (rc != 0) return rc;
        fileHdr->rootPage = newRoot;
        fileHdr->numPages++;
    }
    void* upKey = malloc(keyLength);
    PageNum newChild = -1;
    RC rc = InsertRecursive(fileHdr->rootPage, key, rid, upKey, newChild);
    if (rc != 0 && rc != IX_OK) {
        free(upKey);
        return rc;
    }
    if (newChild != -1) {
        // root was split, create new root
        PageNum newRoot;
        rc = AllocateNode(newRoot, false);
        if (rc != 0) { free(upKey); return rc; }
        // set new root keys: upKey and two children
        // pin newRoot page
        PF_PageHandle phRoot;
        pfh->GetThisPage(newRoot, phRoot);
        char* buf = nullptr;
        phRoot.GetData(buf);
        IX_PageHdr rhdr;
        rhdr.isLeaf = false;
        rhdr.keyCount = 1;
        rhdr.parent = -1;
        rhdr.nextLeaf = -1;
        rhdr.freeSpaceOffset = sizeof(IX_PageHdr);
        memcpy(buf, &rhdr, sizeof(IX_PageHdr));
        // set key 0
        memcpy(buf + sizeof(IX_PageHdr) + 0 * keyLength, upKey, keyLength);
        // set children: left = old root, right = newChild
        int childOffset = sizeof(IX_PageHdr) + ComputeMaxSlots(PF_PAGE_SIZE, keyLength, false) * keyLength;
        memcpy(buf + childOffset + 0 * sizeof(PageNum), &fileHdr->rootPage, sizeof(PageNum));
        memcpy(buf + childOffset + 1 * sizeof(PageNum), &newChild, sizeof(PageNum));
        pfh->MarkDirty(newRoot);
        pfh->UnpinPage(newRoot);
        // update old root's parent and newChild's parent
        PF_PageHandle phOld;
        pfh->GetThisPage(fileHdr->rootPage, phOld);
        char* oldBuf = nullptr; phOld.GetData(oldBuf);
        IX_PageHdr oldHdr; memcpy(&oldHdr, oldBuf, sizeof(IX_PageHdr));
        oldHdr.parent = newRoot; memcpy(oldBuf, &oldHdr, sizeof(IX_PageHdr));
        pfh->MarkDirty(fileHdr->rootPage);
        pfh->UnpinPage(fileHdr->rootPage);

        PF_PageHandle phNewChild; pfh->GetThisPage(newChild, phNewChild);
        char* ncBuf = nullptr; phNewChild.GetData(ncBuf);
        IX_PageHdr ncHdr; memcpy(&ncHdr, ncBuf, sizeof(IX_PageHdr));
        ncHdr.parent = newRoot; memcpy(ncBuf, &ncHdr, sizeof(IX_PageHdr));
        pfh->MarkDirty(newChild);
        pfh->UnpinPage(newChild);

        fileHdr->rootPage = newRoot;
        fileHdr->numPages++;
    }
    free(upKey);
    fileHdr->keyCount++;
    return IX_OK;
}

RC IX_BPlusTree::InsertRecursive(PageNum pageNum, const void* key, const RID& rid, void*& upKey, PageNum& newChildPage) {
    // pin page
    PF_PageHandle ph;
    RC rc = pfh->GetThisPage(pageNum, ph);
    if (rc != 0) return rc;
    char* data = nullptr;
    ph.GetData(data);
    if (!data) { pfh->UnpinPage(pageNum); return IX_INVALID; }
    IX_PageHdr hdr; memcpy(&hdr, data, sizeof(IX_PageHdr));
    int keyLen = keyLength;

    if (hdr.isLeaf) {
        // leaf insertion
        BPT_Node node(pfh, pageNum, fileHdr);
        node.Load();
        if (node.HasRoomForInsert(keyLen, RID_SerializeSize())) {
            int pos = node.FindKeyPosition(key);
            node.InsertKeyAt(pos, key, rid);
            node.Persist();
            node.Unpin();
            pfh->UnpinPage(pageNum);
            newChildPage = -1;
            return IX_OK;
        }
        else {
            // split leaf
            // allocate rhs page
            PF_PageHandle phNew;
            rc = pfh->AllocatePage(phNew);
            if (rc != 0) { pfh->UnpinPage(pageNum); return rc; }
            PageNum rhsPage; phNew.GetPageNum(rhsPage);
            BPT_Node rhs(pfh, rhsPage, fileHdr, true);
            rhs.Load();
            // create node wrapper for lhs
            BPT_Node lhs(pfh, pageNum, fileHdr);
            lhs.Load();
            // insert key into lhs temporarily by creating buffer of all keys + new then redistribute in split
            // Simplification: insert new key into a temporary vector, then redistribute evenly
            std::vector<char> allkeys((lhs.KeyCount() + 1) * keyLen);
            std::vector<RID> allrids(lhs.KeyCount() + 1);
            // copy existing
            for (int i = 0; i < lhs.KeyCount(); ++i) {
                lhs.GetKey(i, allkeys.data() + i * keyLen);
                allrids[i] = lhs.GetRIDAt(i);
            }
            int insertPos = lhs.FindKeyPosition(key);
            // shift to make room
            for (int i = lhs.KeyCount(); i > insertPos; --i) {
                memcpy(allkeys.data() + i * keyLen, allkeys.data() + (i - 1) * keyLen, keyLen);
                allrids[i] = allrids[i - 1];
            }
            memcpy(allkeys.data() + insertPos * keyLen, key, keyLen);
            allrids[insertPos] = rid;
            int total = lhs.KeyCount() + 1;
            int mid = total / 2;
            // clear lhs and rhs and rewrite
            // reset lhs keyCount to 0 in header:
            IX_PageHdr lhsHdr; memcpy(&lhsHdr, lhs.pageBuf, sizeof(IX_PageHdr));
            lhsHdr.keyCount = 0; memcpy(lhs.pageBuf, &lhsHdr, sizeof(IX_PageHdr));
            lhs.MarkDirty();
            // write first mid to lhs
            for (int i = 0; i < mid; ++i) {
                lhs.InsertKeyAt(i, allkeys.data() + i * keyLen, allrids[i]);
            }
            // write remaining to rhs
            for (int i = mid; i < total; ++i) {
                rhs.InsertKeyAt(rhs.KeyCount(), allkeys.data() + i * keyLen, allrids[i]);
            }
            // median key to push up is first key in rhs
            rhs.GetKey(0, upKey);
            // adjust leaf links
            rhs.SetNextLeaf(lhs.GetNextLeaf());
            lhs.SetNextLeaf(rhs.GetPageNum());

            // persist and unpin
            lhs.Persist(); lhs.Unpin();
            rhs.Persist(); rhs.Unpin();

            pfh->UnpinPage(pageNum);
            pfh->UnpinPage(rhsPage);

            newChildPage = rhs.GetPageNum();
            return IX_OK;
        }
    }
    else {
        // internal node: find child to descend
        int i;
        int n = hdr.keyCount;
        int chosen = -1;
        for (i = 0; i < n; ++i) {
            char tmpk[256]; if (keyLen > 256) return IX_INVALID;
            memcpy(tmpk, data + sizeof(IX_PageHdr) + i * keyLen, keyLen);
            int cmp = CompareKeys(key, tmpk);
            if (cmp < 0) { chosen = i; break; }
        }
        PageNum child;
        int childOffset = sizeof(IX_PageHdr) + ComputeMaxSlots(PF_PAGE_SIZE, keyLen, false) * keyLen;
        if (chosen == -1) {
            memcpy(&child, data + childOffset + (n) * sizeof(PageNum), sizeof(PageNum));
        }
        else {
            memcpy(&child, data + childOffset + (chosen) * sizeof(PageNum), sizeof(PageNum));
        }
        pfh->UnpinPage(pageNum);

        // recursive
        void* childUpKey = malloc(keyLen);
        PageNum childNew = -1;
        rc = InsertRecursive(child, key, rid, childUpKey, childNew);
        if (rc != 0) { free(childUpKey); return rc; }

        if (childNew == -1) { free(childUpKey); return IX_OK; } // child didn't split

        // need to insert childUpKey & childNew into this node
        PF_PageHandle phThis;
        rc = pfh->GetThisPage(pageNum, phThis);
        if (rc != 0) { free(childUpKey); return rc; }
        char* thisbuf = nullptr; phThis.GetData(thisbuf);
        IX_PageHdr thisHdr; memcpy(&thisHdr, thisbuf, sizeof(IX_PageHdr));
        BPT_Node thisNode(pfh, pageNum, fileHdr); thisNode.Load();
        if (thisNode.HasRoomForInsert(keyLen, sizeof(PageNum))) {
            // find position to insert
            int pos = thisNode.FindKeyPosition(childUpKey);
            // childNew should be placed at pos+1 (convention), we use InsertKeyAt to place key and child
            thisNode.InsertKeyAt(pos, childUpKey, RID(childNew, 0));
            thisNode.Persist();
            thisNode.Unpin();
            free(childUpKey);
            return IX_OK;
        }
        else {
            // need to split internal node: allocate rhs
            PF_PageHandle phNew; rc = pfh->AllocatePage(phNew);
            if (rc != 0) { pfh->UnpinPage(pageNum); free(childUpKey); return rc; }
            PageNum rhsPage; phNew.GetPageNum(rhsPage);
            BPT_Node rhs(pfh, rhsPage, fileHdr, true);
            rhs.Load();
            BPT_Node lhs(pfh, pageNum, fileHdr); lhs.Load();
            // gather keys+childs as temporary arrays, insert new key, then split
            int tot = lhs.KeyCount() + 1;
            std::vector<char> allk((tot)*keyLen);
            std::vector<PageNum> allc(tot + 1);
            // copy existing
            for (int ii = 0; ii < lhs.KeyCount(); ++ii) {
                lhs.GetKey(ii, allk.data() + ii * keyLen);
            }
            // copy children
            int childOff = sizeof(IX_PageHdr) + ComputeMaxSlots(PF_PAGE_SIZE, keyLen, false) * keyLen;
            // read child pointer 0
            PageNum c0; memcpy(&c0, thisbuf + childOff + 0 * sizeof(PageNum), sizeof(PageNum));
            allc[0] = c0;
            for (int ii = 0; ii < lhs.KeyCount(); ++ii) {
                PageNum ctmp; memcpy(&ctmp, thisbuf + childOff + (ii + 1) * sizeof(PageNum), sizeof(PageNum));
                allc[ii + 1] = ctmp;
            }
            // find insertion pos
            int pos = lhs.FindKeyPosition(childUpKey);
            // shift keys and children to insert
            for (int ii = tot - 1; ii > pos; --ii) {
                memcpy(allk.data() + ii * keyLen, allk.data() + (ii - 1) * keyLen, keyLen);
            }
            for (int ii = tot; ii > pos + 1; --ii) {
                allc[ii] = allc[ii - 1];
            }
            memcpy(allk.data() + pos * keyLen, childUpKey, keyLen);
            allc[pos + 1] = childNew;
            // split
            int mid = tot / 2;
            // rebuild lhs and rhs
            IX_PageHdr lhsHdr; memcpy(&lhsHdr, lhs.pageBuf, sizeof(IX_PageHdr));
            lhsHdr.keyCount = 0; memcpy(lhs.pageBuf, &lhsHdr, sizeof(IX_PageHdr));
            lhs.MarkDirty();
            for (int ii = 0; ii < mid; ++ii) {
                lhs.InsertKeyAt(ii, allk.data() + ii * keyLen, RID(allc[ii + 1], 0));
            }
            // median = allk[mid]
            void* median = malloc(keyLen);
            memcpy(median, allk.data() + mid * keyLen, keyLen);
            for (int ii = mid + 1; ii < tot; ++ii) {
                rhs.InsertKeyAt(rhs.KeyCount(), allk.data() + ii * keyLen, RID(allc[ii + 1], 0));
            }
            // set children pointers: left child 0 is allc[0] etc - we already left them via InsertKeyAt using RID(page,0)
            lhs.Persist(); rhs.Persist();
            lhs.Unpin(); rhs.Unpin();
            pfh->UnpinPage(pageNum);
            pfh->UnpinPage(rhsPage);
            // propagate median up
            memcpy(upKey, median, keyLen);
            newChildPage = rhsPage;
            free(median);
            free(childUpKey);
            return IX_OK;
        }
    }
    // should not reach here
    pfh->UnpinPage(pageNum);
    return IX_OK;
}

RC IX_BPlusTree::Delete(const void* key, const RID& rid) {
    // Simplified skeleton: find leaf, remove entry if exists. No merge/redistribute implemented here (can be added).
    PageNum leaf;
    RC rc = FindLeaf(fileHdr->rootPage, key, leaf);
    if (rc != 0) return rc;
    PF_PageHandle ph;
    rc = pfh->GetThisPage(leaf, ph);
    if (rc != 0) return rc;
    char* data = nullptr; ph.GetData(data);
    IX_PageHdr hdr; memcpy(&hdr, data, sizeof(IX_PageHdr));
    int keyLen = keyLength;
    int n = hdr.keyCount;
    for (int i = 0; i < n; ++i) {
        char kbuf[256]; memcpy(kbuf, data + sizeof(IX_PageHdr) + i * keyLen, keyLen);
        if (CompareKeys(kbuf, key) == 0) {
            // match key; check RID
            PageNum p; SlotNum s;
            int ridOffset = sizeof(IX_PageHdr) + ComputeMaxSlots(PF_PAGE_SIZE, keyLen, true) * keyLen;
            memcpy(&p, data + ridOffset + i * RID_SerializeSize(), sizeof(PageNum));
            memcpy(&s, data + ridOffset + i * RID_SerializeSize() + sizeof(PageNum), sizeof(SlotNum));
            if (p == rid.Page() && s == rid.Slot()) {
                // remove by shifting
                // shift rids
                char* ridBase = data + ridOffset;
                memmove(ridBase + i * RID_SerializeSize(), ridBase + (i + 1) * RID_SerializeSize(), (n - i - 1) * RID_SerializeSize());
                // shift keys
                char* keyBase = data + sizeof(IX_PageHdr);
                memmove(keyBase + i * keyLen, keyBase + (i + 1) * keyLen, (n - i - 1) * keyLen);
                hdr.keyCount = n - 1;
                memcpy(data, &hdr, sizeof(IX_PageHdr));
                pfh->MarkDirty(leaf);
                pfh->UnpinPage(leaf);
                fileHdr->keyCount--;
                return IX_OK;
            }
        }
    }
    pfh->UnpinPage(leaf);
    return IX_INVALID;
}

RC IX_BPlusTree::FindFirstMatchingLeaf(const void* value, CompOp compOp, PageNum& leafPageOut, int& slotIndexOut) {
    // For simplicity, if compOp == EQ_OP we search exact; for range choose leftmost matching leaf.
    if (fileHdr->rootPage < 0) return IX_EOF;
    // start at leftmost leaf
    PageNum cur = fileHdr->rootPage;
    // descend to leftmost
    while (true) {
        PF_PageHandle ph; RC rc = pfh->GetThisPage(cur, ph);
        if (rc != 0) return rc;
        char* data = nullptr; ph.GetData(data);
        IX_PageHdr hdr; memcpy(&hdr, data, sizeof(IX_PageHdr));
        if (hdr.isLeaf) {
            // scan this leaf for first match
            int keyLen = keyLength;
            for (int i = 0; i < hdr.keyCount; ++i) {
                char kbuf[256]; memcpy(kbuf, data + sizeof(IX_PageHdr) + i * keyLen, keyLen);
                bool match = false;
                int cmp = CompareKeys(kbuf, value);
                switch (compOp) {
                case EQ_OP: match = (cmp == 0); break;
                case LT_OP: match = (cmp < 0); break;
                case GT_OP: match = (cmp > 0); break;
                case LE_OP: match = (cmp <= 0); break;
                case GE_OP: match = (cmp >= 0); break;
                default: match = true; break;
                }
                if (match) {
                    leafPageOut = cur;
                    slotIndexOut = i;
                    pfh->UnpinPage(cur);
                    return IX_OK;
                }
            }
            // not found in this leaf - move to next leaf
            PageNum next = hdr.nextLeaf;
            pfh->UnpinPage(cur);
            if (next == -1) return IX_EOF;
            cur = next;
            continue;
        }
        else {
            // go to leftmost child
            int childOffset = sizeof(IX_PageHdr) + ComputeMaxSlots(PF_PAGE_SIZE, keyLength, false) * keyLength;
            PageNum child; memcpy(&child, data + childOffset + 0 * sizeof(PageNum), sizeof(PageNum));
            pfh->UnpinPage(cur);
            cur = child;
        }
    }
    return IX_EOF;
}

void IX_BPlusTree::PrintTree(std::ostream& os) {
    PrintNodeRecursive(fileHdr->rootPage, os, 0);
}

void IX_BPlusTree::PrintNodeRecursive(PageNum pageNum, std::ostream& os, int depth) {
    if (pageNum < 0) return;
    PF_PageHandle ph; RC rc = pfh->GetThisPage(pageNum, ph);
    if (rc != 0) return;
    char* data = nullptr; ph.GetData(data);
    IX_PageHdr hdr; memcpy(&hdr, data, sizeof(IX_PageHdr));
    for (int i = 0; i < depth; ++i) os << "  ";
    os << "Page " << pageNum << " leaf=" << hdr.isLeaf << " keys=" << hdr.keyCount << "\n";
    if (!hdr.isLeaf) {
        // print children recursively
        int keyLen = keyLength;
        int childOffset = sizeof(IX_PageHdr) + ComputeMaxSlots(PF_PAGE_SIZE, keyLen, false) * keyLen;
        int n = hdr.keyCount;
        for (int i = 0; i <= n; ++i) {
            PageNum c; memcpy(&c, data + childOffset + i * sizeof(PageNum), sizeof(PageNum));
            PrintNodeRecursive(c, os, depth + 1);
        }
    }
    pfh->UnpinPage(pageNum);
}

/* ===========================================================
   扩展补全：B+ 树删除递归 / 节点分裂 / 节点合并 / 释放节点等函数
   =========================================================== */

RC IX_BPlusTree::DeleteRecursive(PageNum pageNum, const void* key, const RID& rid, bool& shrunk) {
    shrunk = false;
    PF_PageHandle ph;
    RC rc = pfh->GetThisPage(pageNum, ph);
    if (rc != 0) return rc;
    char* data = nullptr;
    ph.GetData(data);
    IX_PageHdr hdr;
    memcpy(&hdr, data, sizeof(IX_PageHdr));
    int keyLen = keyLength;

    if (hdr.isLeaf) {
        // --- 在叶子节点中查找并删除 ---
        int n = hdr.keyCount;
        int pos = -1;
        for (int i = 0; i < n; ++i) {
            char kbuf[256];
            memcpy(kbuf, data + sizeof(IX_PageHdr) + i * keyLen, keyLen);
            if (CompareKeys(kbuf, key) == 0) {
                // 比较 RID 是否匹配
                int ridOffset = sizeof(IX_PageHdr) + ComputeMaxSlots(PF_PAGE_SIZE, keyLen, true) * keyLen;
                PageNum p; SlotNum s;
                memcpy(&p, data + ridOffset + i * RID_SerializeSize(), sizeof(PageNum));
                memcpy(&s, data + ridOffset + i * RID_SerializeSize() + sizeof(PageNum), sizeof(SlotNum));
                if (p == rid.Page() && s == rid.Slot()) {
                    pos = i;
                    break;
                }
            }
        }

        if (pos == -1) {
            pfh->UnpinPage(pageNum);
            return IX_INVALID;  // 未找到
        }

        // --- 删除记录 ---
        char* keyBase = data + sizeof(IX_PageHdr);
        char* ridBase = data + sizeof(IX_PageHdr) + ComputeMaxSlots(PF_PAGE_SIZE, keyLen, true) * keyLen;
        memmove(keyBase + pos * keyLen, keyBase + (pos + 1) * keyLen, (n - pos - 1) * keyLen);
        memmove(ridBase + pos * RID_SerializeSize(), ridBase + (pos + 1) * RID_SerializeSize(),
            (n - pos - 1) * RID_SerializeSize());
        hdr.keyCount = n - 1;
        memcpy(data, &hdr, sizeof(IX_PageHdr));
        pfh->MarkDirty(pageNum);
        pfh->UnpinPage(pageNum);

        // 判断是否低于最小键数
        if (hdr.keyCount < MinimumKeysPerNode() && hdr.parent != -1)
            shrunk = true;

        fileHdr->keyCount--;
        return IX_OK;
    }
    else {
        // --- 内部节点：递归向下 ---
        int n = hdr.keyCount;
        int chosen = n;
        for (int i = 0; i < n; ++i) {
            char tmpk[256];
            memcpy(tmpk, data + sizeof(IX_PageHdr) + i * keyLen, keyLen);
            int cmp = CompareKeys(key, tmpk);
            if (cmp < 0) {
                chosen = i;
                break;
            }
        }
        int childOffset = sizeof(IX_PageHdr) + ComputeMaxSlots(PF_PAGE_SIZE, keyLen, false) * keyLen;
        PageNum child;
        memcpy(&child, data + childOffset + chosen * sizeof(PageNum), sizeof(PageNum));

        pfh->UnpinPage(pageNum);

        bool childShrunk = false;
        rc = DeleteRecursive(child, key, rid, childShrunk);
        if (rc != IX_OK) return rc;

        if (!childShrunk) return IX_OK;

        // --- 子节点删除后可能低于最小值，需要尝试合并 ---
        PF_PageHandle phThis;
        rc = pfh->GetThisPage(pageNum, phThis);
        if (rc != 0) return rc;
        char* thisData = nullptr;
        phThis.GetData(thisData);
        IX_PageHdr thisHdr;
        memcpy(&thisHdr, thisData, sizeof(IX_PageHdr));

        // 重新加载左右兄弟（可优化，这里用简单线性方式）
        // 找到 child 在当前节点中的索引
        int childIdx = -1;
        for (int i = 0; i <= thisHdr.keyCount; ++i) {
            PageNum ptmp;
            memcpy(&ptmp, thisData + childOffset + i * sizeof(PageNum), sizeof(PageNum));
            if (ptmp == child) {
                childIdx = i;
                break;
            }
        }

        if (childIdx == -1) {
            pfh->UnpinPage(pageNum);
            return IX_INVALID;
        }

        PageNum leftSibling = (childIdx > 0)
            ? *(PageNum*)(thisData + childOffset + (childIdx - 1) * sizeof(PageNum))
            : -1;
        PageNum rightSibling = (childIdx < thisHdr.keyCount)
            ? *(PageNum*)(thisData + childOffset + (childIdx + 1) * sizeof(PageNum))
            : -1;

        // 若有右兄弟可合并
        if (rightSibling != -1) {
            BPT_Node leftNode(pfh, child, fileHdr);
            leftNode.Load();
            BPT_Node rightNode(pfh, rightSibling, fileHdr);
            rightNode.Load();
            // parent key 在 childIdx 位置
            void* parentKey = malloc(keyLen);
            memcpy(parentKey, thisData + sizeof(IX_PageHdr) + childIdx * keyLen, keyLen);
            MergeNodes(leftNode, rightNode, parentKey);
            free(parentKey);
            // 删除 parent 中对应 key
            RID dummy;
            BPT_Node parentNode(pfh, pageNum, fileHdr);
            parentNode.Load();
            parentNode.RemoveKeyAt(childIdx, dummy);
            parentNode.Persist();
            parentNode.Unpin();
            leftNode.Unpin();
            rightNode.Unpin();
            FreeNode(rightSibling);
        }
        pfh->UnpinPage(pageNum);
        shrunk = (thisHdr.keyCount < MinimumKeysPerNode() && pageNum != fileHdr->rootPage);
        return IX_OK;
    }
}

RC IX_BPlusTree::SplitNode(BPT_Node& node, PageNum& newPageNum, void* medianKey) {
    PF_PageHandle phNew;
    RC rc = pfh->AllocatePage(phNew);
    if (rc != 0) return rc;
    phNew.GetPageNum(newPageNum);
    BPT_Node rhs(pfh, newPageNum, fileHdr, true);
    rhs.Load();

    node.Split(newPageNum, medianKey, rhs);

    rhs.Persist();
    rhs.Unpin();
    return IX_OK;
}

RC IX_BPlusTree::MergeNodes(BPT_Node& left, BPT_Node& right, const void* parentKey) {
    // 简单合并：将 right 的所有键追加到 left
    RC rc = left.Merge(right);
    if (rc != IX_OK) return rc;
    left.Persist();
    return IX_OK;
}

RC IX_BPlusTree::FreeNode(PageNum pageNum) {
    // 释放页面
    RC rc = pfh->DisposePage(pageNum);
    return rc;
}

int IX_BPlusTree::MinimumKeysPerNode() const {
    // 页至少要留一半空间利用率，最小键数 = MaxSlots/2
    bool dummyLeaf = true;
    int maxSlots = (PF_PAGE_SIZE - sizeof(IX_PageHdr)) /
        (fileHdr->attrLength + (int)sizeof(PageNum));
    return max(1, maxSlots / 2);
}

