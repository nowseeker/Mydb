#include <bits/stdc++.h>
#include "pf.h"
#include "rm.h"
#include "ix.h"
#include "catalog.h"
using namespace std;

// ================================================================
// 测试 IX 层：索引创建、插入、查找、扫描、删除
// ================================================================

int main() {
    cout << "========== IX 层功能测试 ==========\n";

    // 1. 初始化 PF 管理器和 IX 管理器
    PF_Manager pfMgr;
    IX_Manager ixMgr(pfMgr);

    const char* relName = "student";
    int attrNo = 0;
    AttrType attrType = AttrType::INT;
    int attrLength = sizeof(int);

    // 2. 创建索引文件
    cout << "[1] 创建索引文件...\n";
    RC rc = ixMgr.CreateIndex(relName, attrNo, attrType, attrLength);
    if (rc != 0) {
        cout << "索引文件创建失败，可能已存在。\n";
    }
    else {
        cout << "索引文件创建成功。\n";
    }

    // 3. 打开索引文件
    cout << "[2] 打开索引文件...\n";
    IX_IndexHandle ixHandle;
    rc = ixMgr.OpenIndex(relName, attrNo, ixHandle);
    if (rc != 0) {
        cout << "打开索引文件失败。\n";
        return -1;
    }

    // 4. 插入若干 (key, RID)
    cout << "[3] 插入记录到索引...\n";
    vector<int> keys = { 10, 20, 15, 30, 25, 5, 35 };
    for (int i = 0; i < (int)keys.size(); i++) {
        RID rid(i + 1, i);  // 页号 = i+1, 槽号 = i
        rc = ixHandle.InsertEntry(&keys[i], rid);
        if (rc == 0)
            cout << "插入 key=" << keys[i] << " RID=(" << rid.Page() << "," << rid.Slot() << ")\n";
        else
            cout << "插入失败 key=" << keys[i] << "\n";
    }

    // 5. 查找某个 key
    cout << "\n[4] 查找 key=15 ...\n";
    RID foundRid;
    rc = ixHandle.FindEntry(&keys[2], foundRid);
    if (rc == 0)
        cout << "找到 key=15 -> RID=(" << foundRid.Page() << "," << foundRid.Slot() << ")\n";
    else
        cout << "未找到 key=15\n";

    // 6. 范围扫描（>=15）
    cout << "\n[5] 范围扫描 key>=15:\n";
    IX_IndexScan scan;
    rc = scan.OpenScan(ixHandle, GE_OP, &keys[2]);
    if (rc != 0) {
        cout << "扫描打开失败。\n";
        ixMgr.CloseIndex(ixHandle);
        return -1;
    }

    RID scanRid;
    int cnt = 0;
    while (scan.GetNextEntry(scanRid) != IX_EOF) {
        cout << "扫描到 RID=(" << scanRid.Page() << "," << scanRid.Slot() << ")\n";
        cnt++;
    }
    cout << "共扫描到 " << cnt << " 条记录。\n";
    scan.CloseScan();

    // 7. 删除一个 key
    cout << "\n[6] 删除 key=20\n";
    RID delRid(2, 1);
    rc = ixHandle.DeleteEntry(&keys[1], delRid);
    if (rc == 0)
        cout << "删除成功。\n";
    else
        cout << "删除失败。\n";

    // 8. 再次扫描所有记录
    cout << "\n[7] 扫描全部记录:\n";
    rc = scan.OpenScan(ixHandle, NO_OP, nullptr);
    if (rc == 0) {
        while (scan.GetNextEntry(scanRid) != IX_EOF) {
            cout << "RID=(" << scanRid.Page() << "," << scanRid.Slot() << ")\n";
        }
        scan.CloseScan();
    }

    // 9. 关闭索引文件
    cout << "\n[8] 关闭索引文件...\n";
    ixMgr.CloseIndex(ixHandle);
    cout << "索引文件已关闭。\n";

    // 10. 删除索引文件
    cout << "\n[9] 删除索引文件...\n";
    rc = ixMgr.DestroyIndex(relName, attrNo);
    if (rc == 0)
        cout << "索引文件删除成功。\n";
    else
        cout << "索引文件删除失败。\n";

    cout << "\n========== IX 测试完成 ==========\n";
    return 0;
}
