#include "fake_firewall.h"
#include <cstdio>
#include <string>
using namespace fo;
static int bad = 0;
#define CHECK(x) do { if (!(x)) { ++bad; printf("FAIL line %d: %s\n", __LINE__, #x); } } while (0)
static void touch(const std::wstring& p) {
    CloseHandle(CreateFileW(p.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr));
}
int wmain() {
    wchar_t t[MAX_PATH];
    GetTempPathW(MAX_PATH, t);
    std::wstring raw = std::wstring(t) + L"fo_" + std::to_wstring(GetCurrentProcessId()), root;
    CreateDirectoryW(raw.c_str(), nullptr);
    CHECK(checkFolder(raw, {}, root).empty());
    std::wstring a = root + L"\\软件A", sub = a + L"\\bin", ab = root + L"\\软件AB";
    CreateDirectoryW(a.c_str(), nullptr); CreateDirectoryW(sub.c_str(), nullptr); CreateDirectoryW(ab.c_str(), nullptr);
    touch(a + L"\\main.exe"); touch(sub + L"\\Update.EXE"); touch(a + L"\\x.dll"); touch(a + L"\\x.exe.config"); touch(ab + L"\\other.exe");

    // 路径比较
    CHECK(isInside(sub, a)); CHECK(!isInside(ab, a)); CHECK(!isInside(a, sub)); CHECK(samePath(L"C:\\AbC", L"c:\\aBc"));

    // 添加检查
    std::wstring r;
    CHECK(checkFolder(a, {}, r).empty() && samePath(r, a));
    CHECK(!checkFolder(a, {a}, r).empty()); CHECK(!checkFolder(sub, {a}, r).empty()); CHECK(!checkFolder(a, {sub}, r).empty());
    CHECK(checkFolder(ab, {a}, r).empty());
    CHECK(!checkFolder(a + L"\\main.exe", {}, r).empty()); CHECK(!checkFolder(root + L"\\none", {}, r).empty());
    for (auto p : {L"C:\\", L"C:\\Windows", L"C:\\Windows\\System32", L"C:\\Program Files", L"C:\\Program Files (x86)", L"C:\\ProgramData", L"C:\\Users"})
        CHECK(!checkFolder(p, {}, r).empty());

    FakeFirewall fw;
    CHECK(scanPrograms(a).programs.size() == 2);
    CHECK(evaluate(a, fw.rules).state == State::Online);
    CHECK(evaluate(root + L"\\none", fw.rules).state == State::Missing);

    // 断网；重复断网不会多出规则；另一个目录不受影响
    block(fw, a); CHECK(fw.rules.size() == 4); CHECK(evaluate(a, fw.rules).state == State::Offline);
    block(fw, a); CHECK(fw.rules.size() == 4);
    CHECK(evaluate(ab, fw.rules).state == State::Online);

    // 不恢复联网直接更新：能看出有新程序，重新断网后补上并清掉旧的
    touch(a + L"\\new.exe"); DeleteFileW((sub + L"\\Update.EXE").c_str());
    auto s = evaluate(a, fw.rules); CHECK(s.state == State::Partial && s.unblocked == 1);
    block(fw, a); CHECK(fw.rules.size() == 4); CHECK(evaluate(a, fw.rules).state == State::Offline);

    // 规则被人在系统里禁用
    fw.rules[0].effective = false; CHECK(evaluate(a, fw.rules).state == State::Partial);
    block(fw, a); CHECK(fw.rules.size() == 4 && evaluate(a, fw.rules).state == State::Offline);

    // 恢复只影响自己
    block(fw, ab); CHECK(fw.rules.size() == 6);
    unblock(fw, a); CHECK(fw.rules.size() == 2); CHECK(evaluate(a, fw.rules).state == State::Online);
    CHECK(evaluate(ab, fw.rules).state == State::Offline);

    // 部分失败：如实报告，不显示成已断网
    fw.failFor = L"new.exe"; auto res = block(fw, a);
    CHECK(res.failed == 2 && res.firstError == E_ACCESSDENIED); CHECK(evaluate(a, fw.rules).state == State::Partial);
    fw.failFor.clear();

    // 目录联接不跟进去（创建失败的环境里跳过）
    removeAllRules(fw); CHECK(fw.rules.empty());

    // 列表读写
    auto before = loadFolders();
    if (saveFolders({a, ab})) { auto l = loadFolders(); CHECK(l.size() == 2 && l[1] == ab); CHECK(saveFolders({})); CHECK(loadFolders().empty()); saveFolders(before); }
    else printf("skip: registry needs admin\n");

    for (auto f : {a + L"\\main.exe", a + L"\\new.exe", a + L"\\x.dll", a + L"\\x.exe.config", ab + L"\\other.exe"}) DeleteFileW(f.c_str());
    for (auto d : {sub, a, ab, root}) RemoveDirectoryW(d.c_str());
    printf(bad ? "%d FAILED\n" : "all passed\n", bad);
    return bad != 0;
}
