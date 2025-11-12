#include <bits/stdc++.h>
#include "pf.h"
#include "rm.h"
#include "ix.h"
#include "catalog.h"
using namespace std;

// 模拟磁盘容量上限（可被用户覆盖）
int g_diskBlocks = 10000;



// ====================== 菜单打印 ==========================
void PrintMenu() {
    cout << "\n========== MyDB 数据库系统 ==========\n";
    cout << "1. 建表\n";
    cout << "2. 查看数据字典内容\n";
    cout << "3. 选择表\n";
    cout << "4. 查询记录\n";
    cout << "5. 插入数据\n";
    cout << "6. 删除数据\n";
    cout << "7. 更新数据\n";
    cout << "8. 关闭当前表\n";
    cout << "9. 删除表\n";
    cout << "10. 输出表所有记录\n";
    cout << "11. 批量插入数据\n";
    cout << "12. 显示缓冲池信息\n";
    cout << "13. help（显示菜单）\n";
    cout << "14. 重组表\n";
    cout << "15. 创建索引\n";
    cout << "16. 删除索引\n";
    cout << "17. 查询记录plus\n";
    cout << "18. 插入数据plus\n";
    cout << "19. 删除数据plus\n";
    cout << "20. 更新数据plus（框架）\n";
    cout << "21. 批量插入数据plus\n";
    cout << "22. 打印索引表\n";
    cout << "0. 保存并退出系统\n";
    cout << "=======================================\n";
}

// ====================== 数据字典与索引目录操作 ======================

// Append index entry
void SaveIndexCatalogEntry(const IndexCatEntry& entry) {
    ofstream f("indexcat.tbl", ios::binary | ios::app);
    if (!f.is_open()) return;
    f.write((char*)&entry, sizeof(IndexCatEntry));
    f.close();
}

// Load all index entries
vector<IndexCatEntry> LoadAllIndexCatalog() {
    vector<IndexCatEntry> v;
    ifstream f("indexcat.tbl", ios::binary);
    if (!f.is_open()) return v;
    IndexCatEntry e;
    while (f.read((char*)&e, sizeof(IndexCatEntry))) v.push_back(e);
    f.close();
    return v;
}

// Write back full index catalog (overwrite)
void OverwriteIndexCatalog(const vector<IndexCatEntry>& entries) {
    ofstream f("indexcat.tbl", ios::binary | ios::trunc);
    if (!f.is_open()) return;
    for (auto& e : entries) f.write((char*)&e, sizeof(IndexCatEntry));
    f.close();
}

// Fetch index entries for a relation
vector<IndexCatEntry> LoadIndexCatalogForRel(const string& relName) {
    vector<IndexCatEntry> out;
    auto all = LoadAllIndexCatalog();
    for (auto& e : all) {
        if (strcmp(e.relName, relName.c_str()) == 0) out.push_back(e);
    }
    return out;
}

// Find index entry for rel.attr (returns nullptr if not found)
bool FindIndexEntry(const string& relName, const string& attrName, IndexCatEntry& outEntry) {
    auto all = LoadAllIndexCatalog();
    for (auto& e : all) {
        if (strcmp(e.relName, relName.c_str()) == 0 && strcmp(e.attrName, attrName.c_str()) == 0) {
            outEntry = e;
            return true;
        }
    }
    return false;
}

// Remove index entry (by rel+attr), return whether removed
bool RemoveIndexEntry(const string& relName, const string& attrName) {
    auto all = LoadAllIndexCatalog();
    bool removed = false;
    vector<IndexCatEntry> keep;
    for (auto& e : all) {
        if (strcmp(e.relName, relName.c_str()) == 0 && strcmp(e.attrName, attrName.c_str()) == 0) {
            removed = true;
            continue;
        }
        keep.push_back(e);
    }
    if (removed) OverwriteIndexCatalog(keep);
    return removed;
}

// Update attrcat.tbl: set indexNo for attribute, or -1 to clear
void UpdateAttrIndexNo(const string& relName, const string& attrName, int indexNo) {
    // read all attr entries and rewrite
    ifstream in("attrcat.tbl", ios::binary);
    if (!in.is_open()) return;
    vector<AttrCatEntry> attrs;
    AttrCatEntry a;
    while (in.read((char*)&a, sizeof(AttrCatEntry))) {
        attrs.push_back(a);
    }
    in.close();

    for (auto& e : attrs) {
        if (strcmp(e.relName, relName.c_str()) == 0 && strcmp(e.attrName, attrName.c_str()) == 0) {
            e.indexNo = indexNo;
        }
    }

    ofstream out("attrcat.tbl", ios::binary | ios::trunc);
    for (auto& e : attrs) out.write((char*)&e, sizeof(AttrCatEntry));
    out.close();
}

// ====================== 复用你已给出的函数（略微调整的补充） ======================

// 你之前已经给出的函数（InputTableSchema、SaveCatalog、LoadCatalog、BuildRecordBuffer、PrintRecord 等）
// 这里我把这些函数复用（与之前保持一致）：
void SaveCatalog(const RelCatEntry& relEntry, const vector<AttrCatEntry>& attrs) {
    ofstream relFile("relcat.tbl", ios::binary | ios::app);
    relFile.write((char*)&relEntry, sizeof(RelCatEntry));
    relFile.close();

    ofstream attrFile("attrcat.tbl", ios::binary | ios::app);
    for (const auto& a : attrs)
        attrFile.write((char*)&a, sizeof(AttrCatEntry));
    attrFile.close();
}

void LoadCatalog(RelCatEntry& relEntry, vector<AttrCatEntry>& attrs, const string& tableName) {
    ifstream relFile("relcat.tbl", ios::binary);
    while (relFile.read((char*)&relEntry, sizeof(RelCatEntry))) {
        if (strcmp(relEntry.relName, tableName.c_str()) == 0)
            break;
    }
    relFile.close();

    ifstream attrFile("attrcat.tbl", ios::binary);
    AttrCatEntry attr;
    while (attrFile.read((char*)&attr, sizeof(AttrCatEntry))) {
        if (strcmp(attr.relName, tableName.c_str()) == 0)
            attrs.push_back(attr);
    }
    attrFile.close();
}

void UpdateCatalogRecordCount(const string& tableName, int newCount) {
    fstream relFile("relcat.tbl", ios::in | ios::out | ios::binary);
    if (!relFile.is_open()) {
        return;
    }

    RelCatEntry rel;
    streampos pos;
    while (true) {
        pos = relFile.tellg();
        if (!relFile.read((char*)&rel, sizeof(RelCatEntry)))
            break;

        if (strcmp(rel.relName, tableName.c_str()) == 0) {
            rel.recordCount = newCount;
            relFile.seekp(pos);
            relFile.write((char*)&rel, sizeof(RelCatEntry));
            break;
        }
    }
    relFile.close();
}

void PrintCatalog() {
    ifstream relFile("relcat.tbl", ios::binary);
    ifstream attrFile("attrcat.tbl", ios::binary);
    if (!relFile.is_open() || !attrFile.is_open()) {
        cout << "数据字典文件不存在。\n";
        return;
    }

    vector<RelCatEntry> tables;
    RelCatEntry rel;
    while (relFile.read((char*)&rel, sizeof(RelCatEntry))) {
        tables.push_back(rel);
    }
    relFile.close();

    vector<AttrCatEntry> attrs;
    AttrCatEntry a;
    while (attrFile.read((char*)&a, sizeof(AttrCatEntry))) {
        attrs.push_back(a);
    }
    attrFile.close();

    cout << "\n========== 数据字典内容 ==========\n";
    for (auto& t : tables) {
        cout << "表名: " << t.relName
            << " | 属性数: " << t.attrCount
            << " | 记录数: " << t.recordCount
            << " | 固定部分大小: " << t.fixedRecordSize
            << " | 变长属性数: " << t.varAttrCount << endl;

        for (auto& attr : attrs) {
            if (strcmp(attr.relName, t.relName) == 0) {
                cout << "  - " << attr.attrName << " ("
                    << (attr.attrType == AttrType::INT ? "INT" :
                        attr.attrType == AttrType::FLOAT ? "FLOAT" : "STRING")
                    << "), offset=" << attr.offset << ", indexNo=" << attr.indexNo << endl;
            }
        }
        cout << "-----------------------------------\n";
    }
}

// InputTableSchema, BuildRecordBuffer, PrintRecord (we reuse prior definitions)
void InputTableSchema(RelCatEntry& relEntry, vector<AttrCatEntry>& attrs) {
    cout << "请输入表名: ";
    cin >> relEntry.relName;
    relEntry.indexCount = 0;
    relEntry.recordCount = 0;
    relEntry.fixedRecordSize = 0;
    relEntry.varAttrCount = 0;

    cout << "请输入属性（格式: 名称 类型[INT|FLOAT|STRING]，空行结束）:\n";
    cin.ignore();
    string line;
    int count = 0;

    while (true) {
        cout << "属性" << count + 1 << ": ";
        getline(cin, line);
        if (line.empty()) break;

        char name[64], type[32];
        if (sscanf(line.c_str(), "%s %s", name, type) != 2) continue;

        AttrCatEntry a{};
        strcpy(a.relName, relEntry.relName);
        strcpy(a.attrName, name);
        if (strcmp(type, "INT") == 0)
            a.attrType = AttrType::INT;
        else if (strcmp(type, "FLOAT") == 0)
            a.attrType = AttrType::FLOAT;
        else
            a.attrType = AttrType::STRING;

        if (a.attrType == AttrType::STRING) {
            a.attrSize = 0;
            a.offset = -1;
            a.varIndex = relEntry.varAttrCount++;
        }
        else if (a.attrType == AttrType::INT) {
            a.attrSize = sizeof(int);
            a.offset = relEntry.fixedRecordSize;
            relEntry.fixedRecordSize += sizeof(int);
        }
        else {
            a.attrSize = sizeof(float);
            a.offset = relEntry.fixedRecordSize;
            relEntry.fixedRecordSize += sizeof(float);
        }

        a.indexNo = -1;
        attrs.push_back(a);
        count++;
    }
    relEntry.attrCount = count;
}

void BuildRecordBuffer(const vector<AttrCatEntry>& attrs, vector<char>& buffer) {
    buffer.clear();
    for (auto& a : attrs) {
        cout << "请输入属性 " << a.attrName << ": ";
        if (a.attrType == AttrType::INT) {
            int v; cin >> v;
            buffer.insert(buffer.end(), (char*)&v, (char*)&v + sizeof(int));
        }
        else if (a.attrType == AttrType::FLOAT) {
            float f; cin >> f;
            buffer.insert(buffer.end(), (char*)&f, (char*)&f + sizeof(float));
        }
        else {
            string s; cin >> s;
            int len = s.size();
            buffer.insert(buffer.end(), (char*)&len, (char*)&len + sizeof(int));
            buffer.insert(buffer.end(), s.begin(), s.end());
        }
    }
}

void PrintRecord(const vector<AttrCatEntry>& attrs, const char* pData) {
    int offset = 0;
    for (auto& a : attrs) {
        cout << "  " << a.attrName << " = ";
        if (a.attrType == AttrType::INT) {
            cout << *(int*)(pData + offset);
            offset += sizeof(int);
        }
        else if (a.attrType == AttrType::FLOAT) {
            cout << *(float*)(pData + offset);
            offset += sizeof(float);
        }
        else {
            int len = *(int*)(pData + offset);
            offset += sizeof(int);
            string s(pData + offset, len);
            cout << s;
            offset += len;
        }
        cout << endl;
    }
}

// ---------------------- 帮助函数：通过记录二进制内容查找 RID ----------------------
// 用于 InsertPlus：在插入之后扫描并找到与刚插入的数据完全相同的记录，返回 first matching RID
bool FindRIDByRecordBuffer(RM_FileHandle& fh, const vector<char>& buffer, RID& outRid) {
    PF_PageHandle ph;
    if (fh.GetPFFileHandle()->GetFirstPage(ph) != 0) return false;
    while (true) {
        char* pPageData;
        PageNum pageNum;
        ph.GetData(pPageData);
        ph.GetPageNum(pageNum);
        RM_PageHdr* pHdr = reinterpret_cast<RM_PageHdr*>(pPageData);
        RM_SlotEntry* slotDir = reinterpret_cast<RM_SlotEntry*>(pPageData + sizeof(RM_PageHdr));
        for (int i = 0; i < pHdr->recordCount; i++) {
            RM_SlotEntry& slot = slotDir[i];
            if (!(slot.flags & 0x01)) continue;
            // Compare raw record bytes
            char* recPtr = pPageData + slot.offset;
            if (slot.length == (int)buffer.size() && memcmp(recPtr, buffer.data(), slot.length) == 0) {
                outRid = RID(pageNum, i);
                return true;
            }
        }
        PF_PageHandle nextPh;
        if (fh.GetPFFileHandle()->GetNextPage(pageNum, nextPh) != 0) break;
        ph = nextPh;
    }
    return false;
}

// ---------------------- 主程序 ----------------------
int main() {
    cout << "==== MyDB 系统初始化 ====\n";
    int bufferSize;
    cout << "请输入缓冲池块数+4: ";
    cin >> bufferSize;
    cout << "请输入磁盘块数上限: ";
    cin >> g_diskBlocks;

    extern int PF_BUFFER_SIZE;
    PF_BUFFER_SIZE = bufferSize;

    PF_Manager g_pfMgr;
    RM_Manager g_rmMgr(g_pfMgr);
    IX_Manager g_ixMgr(g_pfMgr);

    RM_FileHandle g_openFile;
    bool g_hasOpenTable = false;
    string g_currentTableName;

    cout << "系统初始化完成。\n";
    PrintMenu();

    int choice;
    while (true) {
        if (g_hasOpenTable) {
            cout << "当前对 " << g_currentTableName << " 表操作 >>> 请输入操作编号 (13 查看帮助): ";
        }
        else {
            cout << "\n>>> 请输入操作编号 (13 查看帮助): ";
        }
        cin >> choice;

        if (choice == 0) {
            cout << "保存并退出系统...\n";
            if (g_hasOpenTable) g_rmMgr.CloseFile(g_openFile);
            break;
        }

        else if (choice == 1) {
            RelCatEntry rel{};
            vector<AttrCatEntry> attrs;
            InputTableSchema(rel, attrs);
            SaveCatalog(rel, attrs);
            string fileName = string(rel.relName) + ".tbl";
            g_rmMgr.CreateFile(fileName.c_str());
            cout << "表创建成功: " << rel.relName << endl;
        }

        else if (choice == 2) {
            PrintCatalog();
        }

        else if (choice == 3) {
            cout << "请输入要选择的表名: ";
            cin >> g_currentTableName;
            string fileName = g_currentTableName + ".tbl";
            RM_FileHandle fh;
            if (g_rmMgr.OpenFile(fileName.c_str(), fh) == 0) {
                g_openFile = fh;
                g_hasOpenTable = true;
                cout << "表已打开: " << g_currentTableName << endl;
            }
            else {
                cout << "打开表失败。\n";
            }
        }

        else if (choice == 4) { // 原始查询（按 RID）
            if (!g_hasOpenTable) { cout << "未选择表。\n"; continue; }
            int page, slot;
            cout << "请输入 RID (页号 槽号): ";
            cin >> page >> slot;
            RID rid(page, slot);

            RelCatEntry rel;
            vector<AttrCatEntry> attrs;
            LoadCatalog(rel, attrs, g_currentTableName);

            RM_Record rec;
            if (g_openFile.GetRec(rid, rec) != 0) {
                cout << "查询失败，该记录不存在。\n";
                continue;
            }

            char* pData;
            rec.GetData(pData);
            cout << "\n记录内容:\n";
            PrintRecord(attrs, pData);
        }

        else if (choice == 5) { // 原始插入
            if (!g_hasOpenTable) { cout << "请先选择表！\n"; continue; }
            RelCatEntry rel;
            vector<AttrCatEntry> attrs;
            LoadCatalog(rel, attrs, g_currentTableName);
            vector<char> buf;
            BuildRecordBuffer(attrs, buf);
            g_openFile.InsertRec(buf.data(), buf.size());
            cout << "插入成功！（RID 由系统自动分配）\n";
        }

        else if (choice == 6) { // 原始删除（按 RID）
            if (!g_hasOpenTable) { cout << "未选择表。\n"; continue; }
            int page, slot;
            cout << "请输入 RID (页号 槽号): ";
            cin >> page >> slot;
            RID rid(page, slot);
            g_openFile.DeleteRec(rid);
            cout << "删除成功。\n";
        }

        else if (choice == 7) { // 原始更新（按 RID）
            if (!g_hasOpenTable) { cout << "未选择表。\n"; continue; }
            int page, slot;
            cout << "请输入 RID (页号 槽号): ";
            cin >> page >> slot;
            RID rid(page, slot);
            RelCatEntry rel;
            vector<AttrCatEntry> attrs;
            LoadCatalog(rel, attrs, g_currentTableName);
            vector<char> buf;
            BuildRecordBuffer(attrs, buf);
            g_openFile.UpdateRec(rid, buf.data(), buf.size());
            cout << "更新成功。\n";
        }

        else if (choice == 8) {
            if (!g_hasOpenTable) {
                cout << "当前未打开任何表。\n"; continue;
            }
            g_rmMgr.CloseFile(g_openFile);
            g_hasOpenTable = false;
            cout << "表已关闭。\n";
        }

        else if (choice == 9) {
            cout << "请输入要删除的表名: ";
            string t; cin >> t;
            string fileName = t + ".tbl";
            g_rmMgr.DestroyFile(fileName.c_str());
            cout << "表 " << t << " 已删除。\n";
        }

        else if (choice == 10) {
            if (!g_hasOpenTable) {
                cout << "请先选择表！\n";
                continue;
            }

            cout << "\n=========== 输出表所有记录 ===========" << endl;
            RelCatEntry rel;
            vector<AttrCatEntry> attrs;
            LoadCatalog(rel, attrs, g_currentTableName);

            int pageCount = 0, recordCount = 0;
            PF_PageHandle pageHandle;
            if (g_openFile.GetPFFileHandle()->GetFirstPage(pageHandle) != 0) {
                cout << "该表为空。\n";
                continue;
            }

            while (true) {
                char* pPageData;
                PageNum pageNum;
                pageHandle.GetData(pPageData);
                pageHandle.GetPageNum(pageNum);

                RM_PageHdr* pHdr = reinterpret_cast<RM_PageHdr*>(pPageData);
                RM_SlotEntry* slotDir = reinterpret_cast<RM_SlotEntry*>(pPageData + sizeof(RM_PageHdr));

                cout << "\n--- 页 " << pageNum << " ---\n";
                for (int i = 0; i < pHdr->recordCount; i++) {
                    RM_SlotEntry& slot = slotDir[i];
                    if (slot.flags & 0x01) { // 有效记录
                        RID rid(pageNum, i);
                        RM_Record rec;
                        if (g_openFile.GetRec(rid, rec) == 0) {
                            char* recData;
                            rec.GetData(recData);
                            cout << "RID(" << pageNum << "," << i << "): " << endl;
                            PrintRecord(attrs, recData);
                            recordCount++;
                        }
                    }
                }

                PF_PageHandle nextPage;
                if (g_openFile.GetPFFileHandle()->GetNextPage(pageNum, nextPage) != 0) break;
                pageHandle = nextPage;
                pageCount++;
            }

            cout << "\n=== 输出完成，共 " << pageCount + 1
                << " 页，" << recordCount << " 条记录 ===\n";

            UpdateCatalogRecordCount(g_currentTableName, recordCount);
        }

        else if (choice == 11) {
            if (!g_hasOpenTable) {
                cout << "请先选择表！\n";
                continue;
            }

            int count;
            cout << "请输入批量插入的记录数: ";
            cin >> count;

            RelCatEntry rel;
            vector<AttrCatEntry> attrs;
            LoadCatalog(rel, attrs, g_currentTableName);

            srand((unsigned)time(nullptr));
            for (int i = 0; i < count; ++i) {
                vector<char> buf;
                for (auto& a : attrs) {
                    if (a.attrType == AttrType::INT) {
                        int v = rand() % 10000;
                        buf.insert(buf.end(), (char*)&v, (char*)&v + sizeof(int));
                    }
                    else if (a.attrType == AttrType::FLOAT) {
                        float f = (float)(rand() % 10000) / 100.0f;
                        buf.insert(buf.end(), (char*)&f, (char*)&f + sizeof(float));
                    }
                    else {
                        int len = 3 + rand() % 8;
                        string s;
                        for (int j = 0; j < len; ++j)
                            s.push_back('A' + rand() % 26);
                        buf.insert(buf.end(), (char*)&len, (char*)&len + sizeof(int));
                        buf.insert(buf.end(), s.begin(), s.end());
                    }
                }
                g_openFile.InsertRec(buf.data(), buf.size());
            }

            cout << "已随机生成并插入 " << count << " 条记录！\n";
        }

        else if (choice == 12) {
            cout << "\n=== 缓冲池状态 ===\n";
            g_pfMgr.PrintBuffer();
        }

        else if (choice == 13) {
            PrintMenu();
        }

        else if (choice == 14) { // 重组表文件
            if (!g_hasOpenTable) {
                cout << "请先打开表再重组。\n";
                continue;
            }
            cout << "开始重组紧凑表 [" << g_currentTableName << "]...\n";
            RC rc = g_openFile.CompactFile();
            if (rc != 0) {
                cout << "紧凑表失败，错误码: " << rc << endl;
            }
            else {
                cout << "紧凑表完成。已删除记录已移除，页面已重组。\n";
            }
        }

        // ========== 新增索引相关功能 ==========

        else if (choice == 15) { // 创建索引（需先选择表）
            if (!g_hasOpenTable) { cout << "请先选择表！\n"; continue; }
            RelCatEntry rel; vector<AttrCatEntry> attrs;
            LoadCatalog(rel, attrs, g_currentTableName);
            cout << "表 " << g_currentTableName << " 的属性如下：\n";
            for (int i = 0; i < (int)attrs.size(); ++i) {
                cout << i << ": " << attrs[i].attrName << " ("
                    << (attrs[i].attrType == AttrType::INT ? "INT" :
                        attrs[i].attrType == AttrType::FLOAT ? "FLOAT" : "STRING")
                    << "), indexNo=" << attrs[i].indexNo << "\n";
            }
            cout << "请选择要建立索引的属性编号: ";
            int ai; cin >> ai;
            if (ai < 0 || ai >= (int)attrs.size()) { cout << "无效属性编号\n"; continue; }
            AttrCatEntry& attr = attrs[ai];
            if (attr.indexNo >= 0) { cout << "该属性已存在索引，indexNo=" << attr.indexNo << "\n"; continue; }

            // 生成索引文件名
            char idxfile[MAXNAME + 1];
            snprintf(idxfile, MAXNAME, "%s_%d.idx", g_currentTableName.c_str(), ai);

            RC rc = g_ixMgr.CreateIndex(g_currentTableName.c_str(), ai, attr.attrType, (attr.attrType == AttrType::STRING ? attr.attrSize : attr.attrSize));
            if (rc != 0) {
                cout << "CreateIndex 失败，返回码: " << rc << "\n";
                continue;
            }
            // 保存 indexcat
            IndexCatEntry ice;
            memset(&ice, 0, sizeof(ice));
            strcpy(ice.relName, g_currentTableName.c_str());
            strcpy(ice.attrName, attr.attrName);
            ice.indexNo = ai;
            snprintf(ice.indexFileName, MAXNAME, "%s_%d.idx", g_currentTableName.c_str(), ai);
            SaveIndexCatalogEntry(ice);

            // 更新 attrcat 中的 indexNo
            UpdateAttrIndexNo(g_currentTableName, string(attr.attrName), ai);

            cout << "索引已创建: " << ice.indexFileName << "\n";
        }

        else if (choice == 16) { // 删除索引（需先选择表）
            if (!g_hasOpenTable) { cout << "请先选择表！\n"; continue; }
            auto idxs = LoadIndexCatalogForRel(g_currentTableName);
            if (idxs.empty()) { cout << "该表没有索引。\n"; continue; }
            cout << "该表索引列表：\n";
            for (int i = 0; i < (int)idxs.size(); ++i) {
                cout << i << ": " << idxs[i].attrName << " -> " << idxs[i].indexFileName << "\n";
            }
            cout << "请选择要删除的索引编号: ";
            int sel; cin >> sel;
            if (sel < 0 || sel >= (int)idxs.size()) { cout << "非法编号\n"; continue; }
            IndexCatEntry chosen = idxs[sel];

            // Destroy index file using IX_Manager
            RC rc = g_ixMgr.DestroyIndex(chosen.relName, chosen.indexNo);
            if (rc != 0) {
                cout << "DestroyIndex 失败，返回码: " << rc << "\n";
            }
            else {
                RemoveIndexEntry(chosen.relName, chosen.attrName);
                UpdateAttrIndexNo(chosen.relName, string(chosen.attrName), -1);
                cout << "索引 " << chosen.indexFileName << " 已删除并从目录移除。\n";
            }
        }

        else if (choice == 17) { // 查询记录PLUS（支持索引或全表扫描）
            if (!g_hasOpenTable) { cout << "请先选择表！\n"; continue; }
            RelCatEntry rel; vector<AttrCatEntry> attrs;
            LoadCatalog(rel, attrs, g_currentTableName);
            cout << "请选择查询属性（编号）：\n";
            for (int i = 0; i < (int)attrs.size(); ++i) {
                cout << i << ": " << attrs[i].attrName << " ("
                    << (attrs[i].attrType == AttrType::INT ? "INT" : attrs[i].attrType == AttrType::FLOAT ? "FLOAT" : "STRING")
                    << "), indexNo=" << attrs[i].indexNo << "\n";
            }
            int ai; cin >> ai;
            if (ai < 0 || ai >= (int)attrs.size()) { cout << "非法属性\n"; continue; }
            AttrCatEntry& attr = attrs[ai];

            // Query type selection
            bool useRange = false;
            int v1_int = 0, v2_int = 0; float v1_f = 0.0f, v2_f = 0.0f;
            string s_val;
            if (attr.attrType == AttrType::INT) {
                cout << "选择查询类型：1 定值查询 2 范围查询: ";
                int t; cin >> t;
                if (t == 1) {
                    cout << "输入整数值: "; cin >> v1_int;
                }
                else {
                    cout << "输入下限: "; cin >> v1_int;
                    cout << "输入上限: "; cin >> v2_int;
                    useRange = true;
                }
            }
            else if (attr.attrType == AttrType::FLOAT) {
                cout << "选择查询类型：1 定值查询 2 范围查询: ";
                int t; cin >> t;
                if (t == 1) {
                    cout << "输入浮点值: "; cin >> v1_f;
                }
                else {
                    cout << "输入下限: "; cin >> v1_f;
                    cout << "输入上限: "; cin >> v2_f;
                    useRange = true;
                }
            }
            else {
                cout << "STRING 类型：仅支持定值查询。输入字符串: ";
                cin >> s_val;
            }

            // If attribute has index -> use index
            if (attr.indexNo >= 0) {
                // Open index
                IX_IndexHandle ixh;
                RC rc = g_ixMgr.OpenIndex(g_currentTableName.c_str(), ai, ixh);
                if (rc != 0) { cout << "打开索引失败，回退到全表扫描。\n"; }
                else {
                    // Use index-based search
                    if (!useRange && attr.attrType == AttrType::INT) {
                        int key = v1_int;
                        RID rid;
                        if (ixh.FindEntry(&key, rid) == IX_OK) {
                            // show record
                            RM_Record rec;
                            if (g_openFile.GetRec(rid, rec) == 0) {
                                char* pData; rec.GetData(pData);
                                PrintRecord(attrs, pData);
                            }
                            else cout << "索引指向记录不存在。\n";
                        }
                        else cout << "索引未找到匹配记录。\n";
                    }
                    else if (!useRange && attr.attrType == AttrType::FLOAT) {
                        float key = v1_f;
                        RID rid;
                        if (ixh.FindEntry(&key, rid) == IX_OK) {
                            RM_Record rec;
                            if (g_openFile.GetRec(rid, rec) == 0) {
                                char* pData; rec.GetData(pData);
                                PrintRecord(attrs, pData);
                            }
                        }
                        else cout << "索引未找到匹配记录。\n";
                    }
                    else if (!useRange && attr.attrType == AttrType::STRING) {
                        // string: attrLength may be 0 for varlen; here we pass c-string (implementation expects fixed len)
                        // We'll pass raw c-string pointer
                        const char* keyC = s_val.c_str();
                        RID rid;
                        if (ixh.FindEntry(keyC, rid) == IX_OK) {
                            RM_Record rec;
                            if (g_openFile.GetRec(rid, rec) == 0) {
                                char* pData; rec.GetData(pData);
                                PrintRecord(attrs, pData);
                            }
                        }
                        else cout << "索引未找到匹配记录。\n";
                    }
                    else {
                        // Range query via index scan (use IX_IndexScan)
                        IX_IndexScan scan;
                        // For INT/FLOAT we start from lower bound (GE_OP)
                        if (attr.attrType == AttrType::INT) {
                            int low = v1_int;
                            scan.OpenScan(ixh, GE_OP, &low);
                            RID r;
                            while (scan.GetNextEntry(r) != IX_EOF) {
                                // need to check upper bound
                                RM_Record rec;
                                if (g_openFile.GetRec(r, rec) == 0) {
                                    char* pData; rec.GetData(pData);
                                    // extract attr value
                                    int val;
                                    // compute offset in record: we need to parse record structure consistent with BuildRecordBuffer
                                    // For simplicity, we assume fixed order and fixed length attributes at front
                                    int offset = 0;
                                    for (int k = 0; k < (int)attrs.size(); ++k) {
                                        if (k == ai) { val = *(int*)(pData + offset); break; }
                                        if (attrs[k].attrType == AttrType::INT) offset += sizeof(int);
                                        else if (attrs[k].attrType == AttrType::FLOAT) offset += sizeof(float);
                                        else { int len = *(int*)(pData + offset); offset += sizeof(int) + len; }
                                    }
                                    if (val > v2_int) break;
                                    PrintRecord(attrs, pData);
                                }
                            }
                            scan.CloseScan();
                        }
                        else if (attr.attrType == AttrType::FLOAT) {
                            float low = v1_f;
                            float up = v2_f;
                            IX_IndexScan scan2;
                            scan2.OpenScan(ixh, GE_OP, &low);
                            RID r;
                            while (scan2.GetNextEntry(r) != IX_EOF) {
                                RM_Record rec;
                                if (g_openFile.GetRec(r, rec) == 0) {
                                    char* pData; rec.GetData(pData);
                                    float val;
                                    int offset = 0;
                                    for (int k = 0; k < (int)attrs.size(); ++k) {
                                        if (k == ai) { val = *(float*)(pData + offset); break; }
                                        if (attrs[k].attrType == AttrType::INT) offset += sizeof(int);
                                        else if (attrs[k].attrType == AttrType::FLOAT) offset += sizeof(float);
                                        else { int len = *(int*)(pData + offset); offset += sizeof(int) + len; }
                                    }
                                    if (val > up) break;
                                    PrintRecord(attrs, pData);
                                }
                            }
                            scan2.CloseScan();
                        }
                    }
                    g_ixMgr.CloseIndex(ixh);
                    continue; // done
                } // if OpenIndex failed -> fall back to full scan
            }

            // no index or index open failed -> full table scan + filter
            // Similar to option 10 but only print matching records
            PF_PageHandle ph;
            if (g_openFile.GetPFFileHandle()->GetFirstPage(ph) != 0) { cout << "表为空。\n"; continue; }
            int matched = 0;
            while (true) {
                char* pPageData; PageNum pnum;
                ph.GetData(pPageData); ph.GetPageNum(pnum);
                RM_PageHdr* pHdr = reinterpret_cast<RM_PageHdr*>(pPageData);
                RM_SlotEntry* slots = reinterpret_cast<RM_SlotEntry*>(pPageData + sizeof(RM_PageHdr));
                for (int i = 0; i < pHdr->recordCount; ++i) {
                    if (!(slots[i].flags & 0x01)) continue;
                    RID rid(pnum, i);
                    RM_Record rec;
                    if (g_openFile.GetRec(rid, rec) != 0) continue;
                    char* pData; rec.GetData(pData);

                    // extract attribute value
                    bool ok = false;
                    int offset = 0;
                    for (int k = 0; k < (int)attrs.size(); ++k) {
                        if (k == ai) {
                            if (attr.attrType == AttrType::INT) {
                                int val = *(int*)(pData + offset);
                                if (!useRange) ok = (val == v1_int);
                                else ok = (val >= v1_int && val <= v2_int);
                            }
                            else if (attr.attrType == AttrType::FLOAT) {
                                float val = *(float*)(pData + offset);
                                if (!useRange) ok = (fabs(val - v1_f) < 1e-6f);
                                else ok = (val >= v1_f && val <= v2_f);
                            }
                            else {
                                int len = *(int*)(pData + offset); offset += sizeof(int);
                                string s(pData + offset, len);
                                ok = (s == s_val);
                            }
                            break;
                        }
                        if (attrs[k].attrType == AttrType::INT) offset += sizeof(int);
                        else if (attrs[k].attrType == AttrType::FLOAT) offset += sizeof(float);
                        else { int len = *(int*)(pData + offset); offset += sizeof(int) + len; }
                    }
                    if (ok) { PrintRecord(attrs, pData); matched++; }
                }
                PF_PageHandle nextPh;
                if (g_openFile.GetPFFileHandle()->GetNextPage(pnum, nextPh) != 0) break;
                ph = nextPh;
            }
            cout << "查询结束，共匹配 " << "若干" << " 条（已输出）\n";
        }

        else if (choice == 18) { // 插入数据PLUS（若有索引则更新索引）
            if (!g_hasOpenTable) { cout << "请先选择表！\n"; continue; }
            RelCatEntry rel; vector<AttrCatEntry> attrs;
            LoadCatalog(rel, attrs, g_currentTableName);
            vector<char> buf;
            BuildRecordBuffer(attrs, buf);
            // insert into table
            g_openFile.InsertRec(buf.data(), buf.size());
            cout << "记录已插入表文件，正在查找新记录的 RID...\n";
            RID gotRid;
            bool found = FindRIDByRecordBuffer(g_openFile, buf, gotRid);
            if (!found) {
                cout << "无法找到刚插入的记录 RID（可能为并发或重复）。索引未更新。\n";
                continue;
            }
            cout << "新记录 RID=(" << gotRid.Page() << "," << gotRid.Slot() << ")\n";

            // 更新所有对这个表并在属性上有索引的索引文件
            auto idxs = LoadIndexCatalogForRel(g_currentTableName);
            for (auto& ie : idxs) {
                // find attribute value in record buffer to use as key
                int ai = ie.indexNo;
                if (ai < 0 || ai >= (int)attrs.size()) continue;
                AttrCatEntry& attr = attrs[ai];

                // extract value from buf
                // Since BuildRecordBuffer stores attributes sequentially, parse it
                const char* ptr = buf.data();
                int offset = 0;
                for (int k = 0; k < ai; ++k) {
                    if (attrs[k].attrType == AttrType::INT) offset += sizeof(int);
                    else if (attrs[k].attrType == AttrType::FLOAT) offset += sizeof(float);
                    else { int len = *(int*)(ptr + offset); offset += sizeof(int) + len; }
                }
                PF_FileHandle* dummy = g_openFile.GetPFFileHandle(); (void)dummy;
                // build key buffer
                if (attr.attrType == AttrType::INT) {
                    int key = *(int*)(buf.data() + offset);
                    IX_IndexHandle ixh;
                    if (g_ixMgr.OpenIndex(g_currentTableName.c_str(), ai, ixh) == 0) {
                        ixh.InsertEntry(&key, gotRid);
                        g_ixMgr.CloseIndex(ixh);
                    }
                }
                else if (attr.attrType == AttrType::FLOAT) {
                    float key = *(float*)(buf.data() + offset);
                    IX_IndexHandle ixh;
                    if (g_ixMgr.OpenIndex(g_currentTableName.c_str(), ai, ixh) == 0) {
                        ixh.InsertEntry(&key, gotRid);
                        g_ixMgr.CloseIndex(ixh);
                    }
                }
                else {
                    int len = *(int*)(buf.data() + offset);
                    offset += sizeof(int);
                    string s(buf.data() + offset, len);
                    IX_IndexHandle ixh;
                    if (g_ixMgr.OpenIndex(g_currentTableName.c_str(), ai, ixh) == 0) {
                        ixh.InsertEntry(s.c_str(), gotRid);
                        g_ixMgr.CloseIndex(ixh);
                    }
                }
            }
            cout << "若存在索引，已完成索引更新。\n";
        }

        else if (choice == 19) { // 删除数据PLUS：先通过查询plus获取 RID（这里为简化，我们复用查询plus逻辑）
            if (!g_hasOpenTable) { cout << "请先选择表！\n"; continue; }
            cout << "请先通过 查询记录plus (选 17) 确认要删除的记录并记录 RID，然后输入 RID 以执行删除。\n";
            cout << "请输入要删除记录的 RID (页号 槽号): ";
            int p, s; cin >> p >> s;
            RID rid(p, s);
            // before deleting, try to remove from indexes: we must fetch record data to extract key(s)
            RelCatEntry rel; vector<AttrCatEntry> attrs;
            LoadCatalog(rel, attrs, g_currentTableName);
            RM_Record rec;
            if (g_openFile.GetRec(rid, rec) != 0) {
                cout << "找不到指定 RID。\n"; continue;
            }
            char* recData; rec.GetData(recData);

            // for each index on this table, extract key and delete entry from index
            auto idxs = LoadIndexCatalogForRel(g_currentTableName);
            for (auto& ie : idxs) {
                int ai = ie.indexNo;
                if (ai < 0 || ai >= (int)attrs.size()) continue;
                AttrCatEntry& attr = attrs[ai];
                // locate attribute in recData
                int offset = 0;
                for (int k = 0; k < ai; ++k) {
                    if (attrs[k].attrType == AttrType::INT) offset += sizeof(int);
                    else if (attrs[k].attrType == AttrType::FLOAT) offset += sizeof(float);
                    else { int len = *(int*)(recData + offset); offset += sizeof(int) + len; }
                }
                IX_IndexHandle ixh;
                if (g_ixMgr.OpenIndex(g_currentTableName.c_str(), ai, ixh) != 0) continue;
                if (attr.attrType == AttrType::INT) {
                    int key = *(int*)(recData + offset);
                    ixh.DeleteEntry(&key, rid);
                }
                else if (attr.attrType == AttrType::FLOAT) {
                    float key = *(float*)(recData + offset);
                    ixh.DeleteEntry(&key, rid);
                }
                else {
                    int len = *(int*)(recData + offset); offset += sizeof(int);
                    string s(recData + offset, len);
                    ixh.DeleteEntry(s.c_str(), rid);
                }
                g_ixMgr.CloseIndex(ixh);
            }
            // delete from table
            g_openFile.DeleteRec(rid);
            cout << "记录删除完毕，索引（如存在）也已相应更新。\n";
        }

        else if (choice == 20) { // 更新数据PLUS 框架（不实现具体细节）
            cout << "更新数据PLUS 功能框架：\n";
            cout << "1) 先通过 查询记录plus (17) 确定要修改的记录（并得到 RID）\n";
            cout << "2) 删除该记录（并从索引中删除，见 19）\n";
            cout << "3) 插入新记录（并更新索引，见 18）\n";
            cout << "该流程暂为手动组合操作，计划后续加入一键式实现。\n";
        }

        else if (choice == 21) { // 批量插入数据PLUS（若有索引则更新）
            if (!g_hasOpenTable) { cout << "请先选择表！\n"; continue; }
            int count; cout << "请输入批量插入的记录数: "; cin >> count;
            RelCatEntry rel; vector<AttrCatEntry> attrs;
            LoadCatalog(rel, attrs, g_currentTableName);
            srand((unsigned)time(nullptr));
            for (int i = 0; i < count; ++i) {
                vector<char> buf;
                for (auto& a : attrs) {
                    if (a.attrType == AttrType::INT) {
                        int v = rand() % 10000;
                        buf.insert(buf.end(), (char*)&v, (char*)&v + sizeof(int));
                    }
                    else if (a.attrType == AttrType::FLOAT) {
                        float f = (float)(rand() % 10000) / 100.0f;
                        buf.insert(buf.end(), (char*)&f, (char*)&f + sizeof(float));
                    }
                    else {
                        int len = 3 + rand() % 8;
                        string s;
                        for (int j = 0; j < len; ++j) s.push_back('A' + rand() % 26);
                        buf.insert(buf.end(), (char*)&len, (char*)&len + sizeof(int));
                        buf.insert(buf.end(), s.begin(), s.end());
                    }
                }
                g_openFile.InsertRec(buf.data(), buf.size());
                RID newRid;
                if (!FindRIDByRecordBuffer(g_openFile, buf, newRid)) continue;
                // update indexes just like in choice 18
                auto idxs = LoadIndexCatalogForRel(g_currentTableName);
                for (auto& ie : idxs) {
                    int ai = ie.indexNo; if (ai < 0 || ai >= (int)attrs.size()) continue;
                    AttrCatEntry& attr = attrs[ai];
                    int offset = 0;
                    for (int k = 0; k < ai; ++k) {
                        if (attrs[k].attrType == AttrType::INT) offset += sizeof(int);
                        else if (attrs[k].attrType == AttrType::FLOAT) offset += sizeof(float);
                        else { int len = *(int*)(buf.data() + offset); offset += sizeof(int) + len; }
                    }
                    if (attr.attrType == AttrType::INT) {
                        int key = *(int*)(buf.data() + offset);
                        IX_IndexHandle ixh;
                        if (g_ixMgr.OpenIndex(g_currentTableName.c_str(), ai, ixh) == 0) {
                            ixh.InsertEntry(&key, newRid); g_ixMgr.CloseIndex(ixh);
                        }
                    }
                    else if (attr.attrType == AttrType::FLOAT) {
                        float key = *(float*)(buf.data() + offset);
                        IX_IndexHandle ixh;
                        if (g_ixMgr.OpenIndex(g_currentTableName.c_str(), ai, ixh) == 0) {
                            ixh.InsertEntry(&key, newRid); g_ixMgr.CloseIndex(ixh);
                        }
                    }
                    else {
                        int len = *(int*)(buf.data() + offset); offset += sizeof(int);
                        string s(buf.data() + offset, len);
                        IX_IndexHandle ixh;
                        if (g_ixMgr.OpenIndex(g_currentTableName.c_str(), ai, ixh) == 0) {
                            ixh.InsertEntry(s.c_str(), newRid); g_ixMgr.CloseIndex(ixh);
                        }
                    }
                }
            }
            cout << "批量插入完成，并已尝试更新索引（如存在）。\n";
        }

        else if (choice == 22) { // 打印索引表
            if (!g_hasOpenTable) { cout << "请先选择表！\n"; continue; }
            auto idxs = LoadIndexCatalogForRel(g_currentTableName);
            if (idxs.empty()) { cout << "该表没有索引。\n"; continue; }
            cout << "该表索引列表：\n";
            for (int i = 0; i < (int)idxs.size(); ++i) {
                cout << i << ": " << idxs[i].attrName << " -> " << idxs[i].indexFileName << "\n";
            }
            cout << "请选择要打印的索引编号: ";
            int sel; cin >> sel;
            if (sel < 0 || sel >= (int)idxs.size()) { cout << "非法编号\n"; continue; }
            IndexCatEntry chosen = idxs[sel];

            // open index file and print raw pages
            IX_IndexHandle ixh;
            if (g_ixMgr.OpenIndex(chosen.relName, chosen.indexNo, ixh) != 0) {
                cout << "打开索引文件失败。\n"; continue;
            }
            PF_FileHandle* pfh = ixh.GetPFFileHandle();
            PF_PageHandle ph;
            if (pfh->GetFirstPage(ph) != 0) { cout << "索引文件为空。\n"; g_ixMgr.CloseIndex(ixh); continue; }
            cout << "打印索引文件页内容 (keyLength=" << ixh.GetFileHeader().attrLength << ")\n";
            while (true) {
                char* data; PageNum pnum;
                ph.GetData(data); ph.GetPageNum(pnum);
                IX_PageHdr hdr;
                memcpy(&hdr, data, sizeof(IX_PageHdr));
                cout << "--- 页 " << pnum << " leaf=" << hdr.isLeaf << " keys=" << hdr.keyCount << " nextLeaf=" << hdr.nextLeaf << " ---\n";
                int keyLen = ixh.GetFileHeader().attrLength;
                int maxSlots = (PF_PAGE_SIZE - sizeof(IX_PageHdr)) / (keyLen + (int)sizeof(PageNum));
                char* keyBase = data + sizeof(IX_PageHdr);
                // for leaf, rids after keys
                if (hdr.isLeaf) {
                    char* ridBase = keyBase + maxSlots * keyLen;
                    for (int k = 0; k < hdr.keyCount; ++k) {
                        cout << "key[" << k << "] = ";
                        // print raw bytes (interpret INT/FLOAT/STRING accordingly)
                        if (ixh.GetFileHeader().attrType == AttrType::INT) {
                            int val; memcpy(&val, keyBase + k * keyLen, sizeof(int)); cout << val;
                        }
                        else if (ixh.GetFileHeader().attrType == AttrType::FLOAT) {
                            float fv; memcpy(&fv, keyBase + k * keyLen, sizeof(float)); cout << fv;
                        }
                        else {
                            string s(keyBase + k * keyLen, keyLen);
                            // trim trailing zeros
                            size_t pos = s.find('\0'); if (pos != string::npos) s.resize(pos);
                            cout << s;
                        }
                        PageNum rp; SlotNum rs;
                        memcpy(&rp, ridBase + k * (sizeof(PageNum) + sizeof(SlotNum)), sizeof(PageNum));
                        memcpy(&rs, ridBase + k * (sizeof(PageNum) + sizeof(SlotNum)) + sizeof(PageNum), sizeof(SlotNum));
                        cout << "  => RID(" << rp << "," << rs << ")\n";
                    }
                }
                else {
                    // internal nodes: print keys and child pointers
                    int childOff = sizeof(IX_PageHdr) + maxSlots * keyLen;
                    for (int k = 0; k < hdr.keyCount; ++k) {
                        cout << "key[" << k << "] = ";
                        if (ixh.GetFileHeader().attrType == AttrType::INT) {
                            int val; memcpy(&val, keyBase + k * keyLen, sizeof(int)); cout << val;
                        }
                        else if (ixh.GetFileHeader().attrType == AttrType::FLOAT) {
                            float fv; memcpy(&fv, keyBase + k * keyLen, sizeof(float)); cout << fv;
                        }
                        else {
                            string s(keyBase + k * keyLen, keyLen); size_t pos = s.find('\0'); if (pos != string::npos) s.resize(pos);
                            cout << s;
                        }
                        PageNum child;
                        memcpy(&child, data + childOff + (k + 1) * sizeof(PageNum), sizeof(PageNum));
                        cout << "  child=" << child << "\n";
                    }
                }

                PF_PageHandle next;
                if (pfh->GetNextPage(pnum, next) != 0) break;
                ph = next;
            }
            g_ixMgr.CloseIndex(ixh);
        }

        else {
            cout << "无效选项，请重新输入。\n";
        }
    }

    cout << "系统已退出。\n";
    return 0;
}
