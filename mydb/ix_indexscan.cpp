// ix_indexscan.cpp
#include "ix.h"
#include <cstring>
#include <iostream>

using namespace std;

// -----------------------------------------------------------------------------
// 构造 / 析构
// -----------------------------------------------------------------------------
IX_IndexScan::IX_IndexScan()
    : ixHandle(nullptr),
    compOp(NO_OP),
    curLeafPage(-1),
    curSlotIndex(0),
    scanOpen(false) {
}

IX_IndexScan::~IX_IndexScan() {
    if (scanOpen)
        CloseScan();
}

// -----------------------------------------------------------------------------
// OpenScan
// -----------------------------------------------------------------------------
RC IX_IndexScan::OpenScan(IX_IndexHandle& handle, CompOp op, const void* value) {
    if (scanOpen)
        return IX_INVALID; // 不能重复打开扫描
    if (handle.GetPFFileHandle() == nullptr)
        return IX_INVALID;

    ixHandle = &handle;
    compOp = op;

    // 拷贝比较值（若有）
    compValue.clear();
    if (value && op != NO_OP) {
        int len = handle.GetFileHeader().attrLength;
        compValue.resize(len);
        memcpy(compValue.data(), value, len);
    }

    // 从 B+树 根节点开始找到第一个叶节点
    PageNum root = handle.GetFileHeader().rootPage;
    if (root < 0)
        return IX_EOF;

    PF_FileHandle* pfFH = handle.GetPFFileHandle();
    PF_PageHandle ph;
    RC rc = pfFH->GetThisPage(root, ph);
    if (rc != 0)
        return rc;

    // 遍历直到叶子节点
    char* pData = nullptr;
    ph.GetData(pData);
    IX_PageHdr pageHdr;
    memcpy(&pageHdr, pData, sizeof(IX_PageHdr));

    while (!pageHdr.isLeaf) {
        // 取第一个子页
        PageNum nextPage;
        memcpy(&nextPage, pData + sizeof(IX_PageHdr), sizeof(PageNum));
        pfFH->UnpinPage(pageHdr.parent >= 0 ? pageHdr.parent : root);

        rc = pfFH->GetThisPage(nextPage, ph);
        if (rc != 0)
            return rc;
        ph.GetData(pData);
        memcpy(&pageHdr, pData, sizeof(IX_PageHdr));
    }

    // 当前叶页为扫描起点
    curLeafPage = pageHdr.parent >= 0 ? pageHdr.parent : root;
    pfFH->UnpinPage(root);

    curSlotIndex = 0;
    scanOpen = true;

    return IX_OK;
}

// -----------------------------------------------------------------------------
// GetNextEntry
// -----------------------------------------------------------------------------
RC IX_IndexScan::GetNextEntry(RID& rid) {
    if (!scanOpen || !ixHandle || !ixHandle->GetPFFileHandle())
        return IX_INVALID;

    PF_FileHandle* pfFH = ixHandle->GetPFFileHandle();

    while (curLeafPage >= 0) {
        PF_PageHandle ph;
        RC rc = pfFH->GetThisPage(curLeafPage, ph);
        if (rc != 0)
            return rc;

        char* pData = nullptr;
        ph.GetData(pData);

        IX_PageHdr pageHdr;
        memcpy(&pageHdr, pData, sizeof(IX_PageHdr));

        if (!pageHdr.isLeaf) {
            pfFH->UnpinPage(curLeafPage);
            return IX_INVALID;
        }

        // 计算页中 key/rid 数组起点
        char* keyStart = pData + sizeof(IX_PageHdr);
        int keyLen = ixHandle->GetFileHeader().attrLength;

        // 逐条扫描
        while (curSlotIndex < pageHdr.keyCount) {
            char* keyPtr = keyStart + curSlotIndex * (keyLen + sizeof(RID));
            RID* ridPtr = (RID*)(keyPtr + keyLen);

            bool match = false;
            if (compOp == NO_OP) {
                match = true;
            }
            else if (compOp == EQ_OP) {
                match = (memcmp(keyPtr, compValue.data(), keyLen) == 0);
            }
            else if (compOp == LT_OP) {
                match = (memcmp(keyPtr, compValue.data(), keyLen) < 0);
            }
            else if (compOp == LE_OP) {
                match = (memcmp(keyPtr, compValue.data(), keyLen) <= 0);
            }
            else if (compOp == GT_OP) {
                match = (memcmp(keyPtr, compValue.data(), keyLen) > 0);
            }
            else if (compOp == GE_OP) {
                match = (memcmp(keyPtr, compValue.data(), keyLen) >= 0);
            }
            else if (compOp == NE_OP) {
                match = (memcmp(keyPtr, compValue.data(), keyLen) != 0);
            }

            curSlotIndex++;

            if (match) {
                rid = *ridPtr;
                pfFH->UnpinPage(curLeafPage);
                return IX_OK;
            }
        }

        // 当前页扫描完，跳到 nextLeaf
        curLeafPage = pageHdr.nextLeaf;
        curSlotIndex = 0;
        pfFH->UnpinPage(pageHdr.parent >= 0 ? pageHdr.parent : curLeafPage);
    }

    return IX_EOF;
}

// -----------------------------------------------------------------------------
// CloseScan
// -----------------------------------------------------------------------------
RC IX_IndexScan::CloseScan() {
    if (!scanOpen)
        return IX_INVALID;
    ixHandle = nullptr;
    compValue.clear();
    curLeafPage = -1;
    curSlotIndex = 0;
    scanOpen = false;
    return IX_OK;
}
