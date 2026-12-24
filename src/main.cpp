// 离线文件夹：一个窗口，逐个文件夹断网或恢复联网。
#include "core.h"
#include "resource.h"

#include <commctrl.h>
#include <shellapi.h>
#include <shobjidl.h>
#include <uxtheme.h>
#include <vssym32.h>
#include <windowsx.h>
#include <algorithm>
#include <thread>

#ifdef FO_FAKE_FIREWALL
#include "../tests/fake_firewall.h"
#endif

using namespace fo;

namespace {

constexpr wchar_t kTitle[] = L"离线文件夹";
constexpr wchar_t kClass[] = L"FolderOfflineWindow";
enum : int { IDC_LIST = 100, IDC_ADD, IDC_REMOVE, IDM_BLOCK, IDM_UNBLOCK, IDM_OPEN };
enum : UINT { WM_JOB_DONE = WM_APP + 1, WM_JOB_PROGRESS };
enum class JobType { Refresh, Block, Unblock, Remove };
enum : int { COL_FOLDER, COL_STATE, COL_ACTION };

struct JobResult {
    JobType type;
    std::wstring folder;
    std::vector<std::wstring> folders;
    std::vector<FolderStatus> statuses;
    ApplyResult applied;
    HRESULT error = S_OK;
    std::wstring warning;
    bool listSaved = true;
};

HWND g_wnd, g_list, g_add, g_remove, g_status;
HFONT g_font;
HIMAGELIST g_rowHeight;
UINT g_dpi = 96;
bool g_busy = false, g_refreshing = false, g_closeWhenDone = false;
// 切回窗口会自动刷新。刷新期间的操作先记下来，刷新完再执行，不能丢掉用户的点击。
JobType g_pendingJob = JobType::Refresh;  // Refresh 表示没有
std::wstring g_pendingFolder;
std::vector<std::wstring> g_pendingAdds;
ULONGLONG g_lastRefresh = 0;
std::vector<std::wstring> g_folders;
std::vector<FolderStatus> g_rows;
COLORREF g_statusColor;

bool blocked() { return g_busy && !g_refreshing; }
int px(int v) { return MulDiv(v, static_cast<int>(g_dpi), 96); }

std::unique_ptr<Firewall> openFirewall(HRESULT& hr) {
#ifdef FO_FAKE_FIREWALL
    struct Shared : Firewall {
        static FakeFirewall& f() { static FakeFirewall x; return x; }
        HRESULT list(std::vector<Rule>& o) override { return f().list(o); }
        HRESULT addBlock(const std::wstring& a, const std::wstring& b, bool c) override { return f().addBlock(a, b, c); }
        HRESULT remove(const std::wstring& n) override { return f().remove(n); }
        std::wstring warning() override { return L""; }
    };
    hr = S_OK;
    return std::make_unique<Shared>();
#else
    return openWindowsFirewall(hr);
#endif
}

std::wstring errorText(HRESULT hr) {
    wchar_t* s = nullptr;
    FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr,
                   static_cast<DWORD>(hr), 0, reinterpret_cast<LPWSTR>(&s), 0, nullptr);
    std::wstring t = s ? s : L"未知错误\n";
    LocalFree(s);
    wchar_t code[32];
    swprintf(code, 32, L"（0x%08lX）", static_cast<unsigned long>(hr));
    while (!t.empty() && (t.back() == L'\n' || t.back() == L'\r')) t.pop_back();
    return t + code;
}

void message(const std::wstring& text, UINT icon = MB_ICONINFORMATION) {
    MessageBoxW(g_wnd, text.c_str(), kTitle, MB_OK | icon);
}

void setStatus(const std::wstring& t, COLORREF c = GetSysColor(COLOR_GRAYTEXT)) {
    g_statusColor = c;
    SetWindowTextW(g_status, t.c_str());
    InvalidateRect(g_status, nullptr, TRUE);
}

const FolderStatus* selected() {
    int i = ListView_GetNextItem(g_list, -1, LVNI_SELECTED);
    return i >= 0 && i < static_cast<int>(g_rows.size()) ? &g_rows[i] : nullptr;
}

void updateControls() {
    EnableWindow(g_add, !blocked());
    EnableWindow(g_remove, !blocked() && selected());
}

std::wstring stateText(const FolderStatus& s) {
    std::wstring t;
    switch (s.state) {
    case State::Online: t = L"可以联网"; break;
    case State::Offline: t = L"已断网，共 " + std::to_wstring(s.programs) + L" 个程序"; break;
    case State::Partial: t = std::to_wstring(s.unblocked) + L" 个程序还能联网"; break;
    case State::NoPrograms: t = L"没有找到程序"; break;
    case State::Missing: t = L"文件夹不存在"; break;
    }
    if (s.incomplete) t += L"（部分子文件夹读不了）";
    return t;
}

COLORREF stateColor(const FolderStatus& s) {
    switch (s.state) {
    case State::Offline: return s.incomplete ? RGB(176, 88, 0) : RGB(16, 124, 16);
    case State::Partial: return RGB(176, 88, 0);
    case State::Missing: case State::NoPrograms: return GetSysColor(COLOR_GRAYTEXT);
    default: return GetSysColor(COLOR_WINDOWTEXT);
    }
}

// 每行的主按钮。返回 nullptr 表示没有可做的操作。
const wchar_t* actionText(const FolderStatus& s, JobType& type) {
    type = JobType::Unblock;
    if (s.state == State::Online) { type = JobType::Block; return L"断网"; }
    if (s.state == State::Partial) { type = JobType::Block; return L"重新断网"; }
    if (s.state == State::Offline) return L"恢复联网";
    return s.rules ? L"清除规则" : nullptr;
}

void fillList() {
    std::wstring keep = selected() ? selected()->folder : L"";
    SendMessageW(g_list, WM_SETREDRAW, FALSE, 0);
    ListView_DeleteAllItems(g_list);
    for (int i = 0; i < static_cast<int>(g_rows.size()); ++i) {
        LVITEMW it{};
        it.mask = LVIF_TEXT;
        it.iItem = i;
        it.pszText = const_cast<wchar_t*>(g_rows[i].folder.c_str());
        ListView_InsertItem(g_list, &it);
        std::wstring st = stateText(g_rows[i]);
        ListView_SetItemText(g_list, i, COL_STATE, const_cast<wchar_t*>(st.c_str()));
        JobType t;
        const wchar_t* a = actionText(g_rows[i], t);
        ListView_SetItemText(g_list, i, COL_ACTION, const_cast<wchar_t*>(a ? a : L""));
        if (samePath(keep, g_rows[i].folder))
            ListView_SetItemState(g_list, i, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
    }
    SendMessageW(g_list, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(g_list, nullptr, TRUE);
}

void startJob(JobType type, const std::wstring& folder = L"") {
    if (g_busy) {
        if (g_refreshing && type != JobType::Refresh) { g_pendingJob = type; g_pendingFolder = folder; }
        return;
    }
    g_busy = true;
    g_refreshing = type == JobType::Refresh;
    updateControls();
    InvalidateRect(g_list, nullptr, FALSE);
    if (!g_refreshing) setStatus(L"正在处理…");
    else if (g_rows.empty()) setStatus(L"正在检查…");
    std::thread([type, folder, folders = g_folders, wnd = g_wnd]() mutable {
        auto res = std::make_unique<JobResult>();
        res->type = type;
        res->folder = folder;
        HRESULT co = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        {
            HRESULT hr = S_OK;
            auto fw = openFirewall(hr);
            if (!fw) {
                res->error = hr;
            } else {
                Progress progress = [wnd](size_t d, size_t t) { PostMessageW(wnd, WM_JOB_PROGRESS, d, t); };
                if (type == JobType::Block) res->applied = block(*fw, folder, progress);
                if (type == JobType::Unblock || type == JobType::Remove) res->applied = unblock(*fw, folder, progress);
                if (type == JobType::Remove && !res->applied.failed) {
                    auto next = folders;
                    next.erase(std::remove_if(next.begin(), next.end(),
                                              [&](const std::wstring& f) { return samePath(f, folder); }), next.end());
                    if ((res->listSaved = saveFolders(next))) folders = next;
                }
                // 状态永远从防火墙和磁盘重新读，不靠自己记
                std::vector<Rule> rules;
                res->error = fw->list(rules);
                if (SUCCEEDED(res->error)) {
                    for (const auto& r : rules)  // 列表丢了也能从规则里找回来
                        if (!r.folder.empty() &&
                            std::none_of(folders.begin(), folders.end(), [&](const std::wstring& f) { return samePath(f, r.folder); }))
                            folders.push_back(r.folder);
                    for (const auto& f : folders) res->statuses.push_back(evaluate(f, rules));
                }
                res->warning = fw->warning();
            }
        }
        if (SUCCEEDED(co)) CoUninitialize();
        res->folders = std::move(folders);
        JobResult* raw = res.release();
        if (!PostMessageW(wnd, WM_JOB_DONE, 0, reinterpret_cast<LPARAM>(raw))) delete raw;
    }).detach();
}

void addFolders(const std::vector<std::wstring>& inputs);

void finishJob(std::unique_ptr<JobResult> r) {
    g_busy = g_refreshing = false;
    g_lastRefresh = GetTickCount64();
    if (SUCCEEDED(r->error)) {
        g_folders = std::move(r->folders);
        g_rows = std::move(r->statuses);
        fillList();
    }
    updateControls();
    if (g_pendingJob != JobType::Refresh) {
        JobType t = g_pendingJob;
        g_pendingJob = JobType::Refresh;
        startJob(t, std::move(g_pendingFolder));
        return;
    }
    if (!g_pendingAdds.empty()) {
        auto adds = std::move(g_pendingAdds);
        g_pendingAdds.clear();
        addFolders(adds);
        if (g_busy) return;
    }
    if (FAILED(r->error)) setStatus(L"无法读取 Windows 防火墙：" + errorText(r->error), RGB(196, 43, 28));
    else if (!r->warning.empty()) setStatus(r->warning, RGB(196, 43, 28));
    else if (g_rows.empty()) setStatus(L"点“添加文件夹”，或把软件所在的文件夹拖进来。");
    else setStatus(L"更新软件前先恢复联网，更新完再断网。");
    if (g_closeWhenDone) { DestroyWindow(g_wnd); return; }

    // 刷新失败只在底部提示：弹窗关闭会再次触发刷新，变成弹个不停
    if (FAILED(r->error)) {
        if (r->type != JobType::Refresh) message(L"无法读取 Windows 防火墙：\n" + errorText(r->error), MB_ICONERROR);
    } else if (r->applied.failed)
        message(L"有 " + std::to_wstring(r->applied.failed) + L" 项没有完成，列表里显示的是当前的实际状态。\n\n" +
                errorText(r->applied.firstError), MB_ICONWARNING);
    else if (!r->listSaved) message(L"无法保存文件夹列表。", MB_ICONWARNING);
    else if (r->type == JobType::Block && r->applied.incomplete)
        message(L"有些子文件夹读不了，里面的程序可能没有断网。", MB_ICONWARNING);
}

void addFolders(const std::vector<std::wstring>& inputs) {
    if (g_busy) {
        if (g_refreshing) g_pendingAdds.insert(g_pendingAdds.end(), inputs.begin(), inputs.end());
        return;
    }
    std::wstring errors;
    auto next = g_folders;
    for (const auto& in : inputs) {
        std::wstring real;
        std::wstring why = checkFolder(in, next, real);
        if (why.empty()) next.push_back(real);
        else errors += (errors.empty() ? L"" : L"\n\n") + in + L"\n" + why;
    }
    if (next.size() != g_folders.size()) {
        if (saveFolders(next)) {
            g_folders = next;
            startJob(JobType::Refresh);
        } else {
            errors += L"\n\n无法保存文件夹列表。";
        }
    }
    if (!errors.empty()) message(errors, MB_ICONWARNING);
}

void pickFolder() {
    IFileOpenDialog* dlg = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dlg)))) return;
    FILEOPENDIALOGOPTIONS o = 0;
    dlg->GetOptions(&o);
    dlg->SetOptions(o | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_ALLOWMULTISELECT);
    dlg->SetTitle(L"选择要断网的软件文件夹");
    std::vector<std::wstring> paths;
    IShellItemArray* items = nullptr;
    if (SUCCEEDED(dlg->Show(g_wnd)) && SUCCEEDED(dlg->GetResults(&items))) {
        DWORD n = 0;
        items->GetCount(&n);
        for (DWORD i = 0; i < n; ++i) {
            IShellItem* it = nullptr;
            PWSTR p = nullptr;
            if (SUCCEEDED(items->GetItemAt(i, &it))) {
                if (SUCCEEDED(it->GetDisplayName(SIGDN_FILESYSPATH, &p))) paths.emplace_back(p);
                CoTaskMemFree(p);
                it->Release();
            }
        }
        items->Release();
    }
    dlg->Release();
    if (!paths.empty()) addFolders(paths);
}

void removeSelected() {
    const FolderStatus* s = selected();
    if (!s || blocked()) return;
    std::wstring folder = s->folder;
    if (s->rules && MessageBoxW(g_wnd, (folder + L"\n\n从列表移除后，这个文件夹会恢复联网。要移除吗？").c_str(), kTitle,
                                MB_OKCANCEL | MB_ICONQUESTION) != IDOK)
        return;
    startJob(JobType::Remove, folder);
}

void runRowAction(int row) {
    if (blocked() || row < 0 || row >= static_cast<int>(g_rows.size())) return;
    JobType t;
    if (actionText(g_rows[row], t)) startJob(t, std::wstring(g_rows[row].folder));
}

void contextMenu(POINT pt) {
    const FolderStatus* s = selected();
    if (!s || blocked()) return;
    if (pt.x == -1 && pt.y == -1) {
        RECT rc{};
        ListView_GetItemRect(g_list, ListView_GetNextItem(g_list, -1, LVNI_SELECTED), &rc, LVIR_LABEL);
        pt = {rc.left, rc.bottom};
        ClientToScreen(g_list, &pt);
    }
    std::wstring folder = s->folder;
    HMENU m = CreatePopupMenu();
    bool canBlock = s->state == State::Online || s->state == State::Partial;
    AppendMenuW(m, MF_STRING | (canBlock ? 0 : MF_GRAYED), IDM_BLOCK, L"断网");
    AppendMenuW(m, MF_STRING | (s->rules ? 0 : MF_GRAYED), IDM_UNBLOCK, L"恢复联网");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING | (s->state == State::Missing ? MF_GRAYED : 0), IDM_OPEN, L"打开文件夹");
    AppendMenuW(m, MF_STRING, IDC_REMOVE, L"从列表移除");
    int cmd = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, g_wnd, nullptr);
    DestroyMenu(m);
    if (cmd == IDM_BLOCK) startJob(JobType::Block, folder);
    if (cmd == IDM_UNBLOCK) startJob(JobType::Unblock, folder);
    if (cmd == IDM_OPEN) ShellExecuteW(g_wnd, L"explore", folder.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    if (cmd == IDC_REMOVE) removeSelected();
}

RECT buttonRect(int row) {
    RECT rc{};
    ListView_GetSubItemRect(g_list, row, COL_ACTION, LVIR_BOUNDS, &rc);
    InflateRect(&rc, -px(6), -px(4));
    return rc;
}

LRESULT drawList(NMLVCUSTOMDRAW* cd) {
    switch (cd->nmcd.dwDrawStage) {
    case CDDS_PREPAINT: return CDRF_NOTIFYITEMDRAW;
    case CDDS_ITEMPREPAINT: return CDRF_NOTIFYSUBITEMDRAW;
    case CDDS_ITEMPREPAINT | CDDS_SUBITEM: break;
    default: return CDRF_DODEFAULT;
    }
    int row = static_cast<int>(cd->nmcd.dwItemSpec);
    if (row < 0 || row >= static_cast<int>(g_rows.size())) return CDRF_DODEFAULT;
    cd->clrText = cd->iSubItem == COL_STATE ? stateColor(g_rows[row]) : GetSysColor(COLOR_WINDOWTEXT);
    if (cd->iSubItem != COL_ACTION) return CDRF_DODEFAULT;

    JobType t;
    const wchar_t* text = actionText(g_rows[row], t);
    if (!text) return CDRF_SKIPDEFAULT;
    RECT rc = buttonRect(row);
    HDC dc = cd->nmcd.hdc;
    if (HTHEME th = OpenThemeData(g_wnd, L"BUTTON")) {
        DrawThemeBackground(th, dc, BP_PUSHBUTTON, blocked() ? PBS_DISABLED : PBS_NORMAL, &rc, nullptr);
        CloseThemeData(th);
    } else {
        DrawFrameControl(dc, &rc, DFC_BUTTON, DFCS_BUTTONPUSH);
    }
    HGDIOBJ old = SelectObject(dc, g_font);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, GetSysColor(blocked() ? COLOR_GRAYTEXT : COLOR_BTNTEXT));
    DrawTextW(dc, text, -1, &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    SelectObject(dc, old);
    return CDRF_SKIPDEFAULT;
}

void layout() {
    RECT rc;
    GetClientRect(g_wnd, &rc);
    int m = px(12), bh = px(32), y = rc.bottom - m - bh, w = rc.right - 2 * m;
    MoveWindow(g_list, m, m, w, y - 2 * m, TRUE);
    MoveWindow(g_add, m, y, px(120), bh, TRUE);
    MoveWindow(g_remove, m + px(128), y, px(110), bh, TRUE);
    int sx = m + px(250);
    MoveWindow(g_status, sx, y, std::max(0, static_cast<int>(rc.right) - m - sx), bh, TRUE);
    RECT lc;
    GetClientRect(g_list, &lc);
    int state = px(210), action = px(112);
    ListView_SetColumnWidth(g_list, COL_STATE, state);
    ListView_SetColumnWidth(g_list, COL_ACTION, action);
    ListView_SetColumnWidth(g_list, COL_FOLDER, std::max(px(120), static_cast<int>(lc.right) - state - action));
}

void applyDpi() {
    NONCLIENTMETRICSW ncm{};
    ncm.cbSize = sizeof ncm;
    SystemParametersInfoForDpi(SPI_GETNONCLIENTMETRICS, sizeof ncm, &ncm, 0, g_dpi);
    HFONT old = g_font;
    g_font = CreateFontIndirectW(&ncm.lfMessageFont);
    for (HWND h : {g_list, g_add, g_remove, g_status}) SendMessageW(h, WM_SETFONT, reinterpret_cast<WPARAM>(g_font), TRUE);
    if (old) DeleteObject(old);
    HIMAGELIST img = ImageList_Create(1, px(36), ILC_COLOR32, 1, 1);  // 用空图标撑出行高
    ListView_SetImageList(g_list, img, LVSIL_SMALL);
    if (g_rowHeight) ImageList_Destroy(g_rowHeight);
    g_rowHeight = img;
}

void createControls(HINSTANCE inst) {
    auto make = [&](DWORD ex, const wchar_t* cls, const wchar_t* text, DWORD style, int id) {
        return CreateWindowExW(ex, cls, text, WS_CHILD | WS_VISIBLE | style, 0, 0, 0, 0, g_wnd,
                               reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), inst, nullptr);
    };
    g_list = make(WS_EX_CLIENTEDGE, WC_LISTVIEWW, L"文件夹列表",
                  WS_TABSTOP | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS | LVS_NOSORTHEADER, IDC_LIST);
    ListView_SetExtendedListViewStyle(g_list, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_LABELTIP);
    SetWindowTheme(g_list, L"Explorer", nullptr);
    const wchar_t* cols[] = {L"文件夹", L"状态", L"操作"};
    for (int i = 0; i < 3; ++i) {
        LVCOLUMNW c{};
        c.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_SUBITEM;
        c.cx = 100;
        c.pszText = const_cast<wchar_t*>(cols[i]);
        c.iSubItem = i;
        ListView_InsertColumn(g_list, i, &c);
    }
    g_add = make(0, L"BUTTON", L"添加文件夹…", WS_TABSTOP | BS_PUSHBUTTON, IDC_ADD);
    g_remove = make(0, L"BUTTON", L"从列表移除", WS_TABSTOP | BS_PUSHBUTTON, IDC_REMOVE);
    g_status = make(0, L"STATIC", L"", SS_LEFT | SS_CENTERIMAGE | SS_ENDELLIPSIS, 0);
    // 本程序以管理员身份运行，默认收不到资源管理器拖来的文件，要单独放行
    DragAcceptFiles(g_wnd, TRUE);
    for (UINT m : {static_cast<UINT>(WM_DROPFILES), static_cast<UINT>(WM_COPYDATA), 0x0049u})
        ChangeWindowMessageFilterEx(g_wnd, m, MSGFLT_ALLOW, nullptr);
}

LRESULT CALLBACK wndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_CREATE:
        g_wnd = h;
        g_dpi = GetDpiForWindow(h);
        createControls(reinterpret_cast<CREATESTRUCTW*>(lp)->hInstance);
        applyDpi();
        g_folders = loadFolders();
        startJob(JobType::Refresh);
        return 0;
    case WM_SIZE: layout(); return 0;
    case WM_DPICHANGED: {
        g_dpi = HIWORD(wp);
        applyDpi();
        RECT* r = reinterpret_cast<RECT*>(lp);
        SetWindowPos(h, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE);
        layout();
        return 0;
    }
    case WM_GETMINMAXINFO:
        reinterpret_cast<MINMAXINFO*>(lp)->ptMinTrackSize = {px(620), px(320)};
        return 0;
    case WM_ACTIVATE:
        // 切回窗口时重新检查一次：软件刚更新完，这里就会显示有新程序
        if (LOWORD(wp) != WA_INACTIVE && IsWindowEnabled(h) && !g_busy && GetTickCount64() - g_lastRefresh > 2000)
            startJob(JobType::Refresh);
        break;
    case WM_SETFOCUS: SetFocus(g_list); return 0;
    case WM_COMMAND:
        if (LOWORD(wp) == IDC_ADD) pickFolder();
        if (LOWORD(wp) == IDC_REMOVE) removeSelected();
        return 0;
    case WM_DROPFILES: {
        HDROP d = reinterpret_cast<HDROP>(wp);
        std::vector<std::wstring> paths;
        for (UINT i = 0, n = DragQueryFileW(d, 0xFFFFFFFF, nullptr, 0); i < n; ++i) {
            std::wstring s(DragQueryFileW(d, i, nullptr, 0) + 1, L'\0');
            s.resize(DragQueryFileW(d, i, &s[0], static_cast<UINT>(s.size())));
            paths.push_back(s);
        }
        DragFinish(d);
        addFolders(paths);
        return 0;
    }
    case WM_NOTIFY: {
        auto* n = reinterpret_cast<NMHDR*>(lp);
        if (n->hwndFrom != g_list) break;
        if (n->code == NM_CUSTOMDRAW) return drawList(reinterpret_cast<NMLVCUSTOMDRAW*>(lp));
        if (n->code == LVN_ITEMCHANGED) updateControls();
        if (n->code == NM_CLICK) {
            auto* a = reinterpret_cast<NMITEMACTIVATE*>(lp);
            LVHITTESTINFO ht{};
            ht.pt = a->ptAction;
            int row = ListView_SubItemHitTest(g_list, &ht);
            if (row >= 0) {
                RECT rc = buttonRect(row);
                if (PtInRect(&rc, ht.pt)) runRowAction(row);
            }
        }
        if (n->code == LVN_KEYDOWN) {
            WORD k = reinterpret_cast<NMLVKEYDOWN*>(lp)->wVKey;
            if (k == VK_SPACE) runRowAction(ListView_GetNextItem(g_list, -1, LVNI_SELECTED));
            if (k == VK_DELETE) removeSelected();
        }
        return 0;
    }
    case WM_CONTEXTMENU:
        if (reinterpret_cast<HWND>(wp) == g_list) contextMenu({GET_X_LPARAM(lp), GET_Y_LPARAM(lp)});
        return 0;
    case WM_CTLCOLORSTATIC:
        SetTextColor(reinterpret_cast<HDC>(wp), g_statusColor);
        SetBkMode(reinterpret_cast<HDC>(wp), TRANSPARENT);
        return reinterpret_cast<LRESULT>(GetSysColorBrush(COLOR_BTNFACE));
    case WM_JOB_PROGRESS:
        if (blocked()) setStatus(L"正在处理 " + std::to_wstring(wp) + L" / " + std::to_wstring(static_cast<size_t>(lp)));
        return 0;
    case WM_JOB_DONE:
        finishJob(std::unique_ptr<JobResult>(reinterpret_cast<JobResult*>(lp)));
        return 0;
    case WM_CLOSE:
        if (g_busy) { g_closeWhenDone = true; setStatus(L"处理完就关闭…"); return 0; }
        DestroyWindow(h);
        return 0;
    case WM_DESTROY: PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

// 卸载时调用：删掉本工具建的所有规则和设置
int cleanup() {
    HRESULT hr = S_OK;
    auto fw = openFirewall(hr);
    if (!fw || removeAllRules(*fw).failed) return 1;
    deleteSettings();
    return 0;
}

}  // namespace

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR cmd, int show) {
    HRESULT co = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (cmd && !_wcsicmp(cmd, L"/cleanup")) {
        int r = cleanup();
        if (SUCCEEDED(co)) CoUninitialize();
        return r;
    }
    HANDLE once = CreateMutexW(nullptr, FALSE, L"Global\\FolderOffline.SingleInstance");
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        if (HWND w = FindWindowW(kClass, nullptr)) { ShowWindow(w, SW_RESTORE); SetForegroundWindow(w); }
        return 0;
    }
    INITCOMMONCONTROLSEX ic{sizeof ic, ICC_LISTVIEW_CLASSES | ICC_STANDARD_CLASSES};
    InitCommonControlsEx(&ic);

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof wc;
    wc.lpfnWndProc = wndProc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = GetSysColorBrush(COLOR_BTNFACE);
    wc.lpszClassName = kClass;
    wc.hIcon = LoadIconW(inst, MAKEINTRESOURCEW(IDI_APP));
    RegisterClassExW(&wc);
    HWND w = CreateWindowExW(0, kClass, kTitle, WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, CW_USEDEFAULT, CW_USEDEFAULT, 0, 0,
                             nullptr, nullptr, inst, nullptr);
    if (!w) return 1;
    SetWindowPos(w, nullptr, 0, 0, px(780), px(440), SWP_NOMOVE | SWP_NOZORDER);
    ShowWindow(w, show);
    MSG m;
    while (GetMessageW(&m, nullptr, 0, 0) > 0) {
        if (IsDialogMessageW(w, &m)) continue;
        TranslateMessage(&m);
        DispatchMessageW(&m);
    }
    if (once) CloseHandle(once);
    if (SUCCEEDED(co)) CoUninitialize();
    return 0;
}
