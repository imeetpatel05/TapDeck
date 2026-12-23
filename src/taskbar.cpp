#include "taskbar.h"
#include <initguid.h>
#include <dwmapi.h>
#include <ole2.h>
#include <shellapi.h>
#include <shobjidl.h>
#include <uiautomationclient.h>
#include <appmodel.h>

DEFINE_GUID(kClsidAutomation, 0xff48dba4, 0x60ef, 0x4201, 0xaa, 0x87, 0x54, 0x10, 0x3e, 0xef, 0x59, 0x4e);
DEFINE_GUID(kIidAutomation, 0x30cbe57d, 0xd9d0, 0x452a, 0xab, 0x13, 0x7a, 0xc5, 0xac, 0x48, 0x25, 0xee);
DEFINE_GUID(kIidStore, 0x886d8eeb, 0x8cf2, 0x4446, 0x8d, 0x02, 0xcd, 0xba, 0x1d, 0xbd, 0xcf, 0x99);
DEFINE_GUID(kIidItem2, 0x7e9fb0d3, 0x919f, 0x4307, 0xab, 0x2e, 0x9b, 0x18, 0x60, 0x31, 0x0c, 0x93);
static const PROPERTYKEY kAppId = {{0x9f4c2855, 0x9f79, 0x4b39, {0xa8, 0xd0, 0xe1, 0xd4, 0x2d, 0xe1, 0xd5, 0xf3}}, 5};
static const PROPERTYKEY kLinkTarget = {{0xb9b4b3fc, 0x2b51, 0x4a42, {0xb5, 0xd8, 0x32, 0x41, 0x46, 0xaf, 0xcf, 0x25}}, 2};

using std::wstring;
static bool same(const wstring& a, const wstring& b) { return !lstrcmpiW(a.c_str(), b.c_str()); }
static bool starts(const wstring& s, const wchar_t* p) { return !s.compare(0, wcslen(p), p); }
static bool ends(const wstring& s, const wstring& t) { return !t.empty() && s.size() >= t.size() && same(s.substr(s.size() - t.size()), t); }
static wstring leaf(const wstring& p) { const size_t i = p.find_last_of(L"\\/"); return i == wstring::npos ? p : p.substr(i + 1); }
static wstring className(HWND h) { wchar_t c[96] = L""; GetClassNameW(h, c, 96); return c; }
static wstring title(HWND h) { wchar_t c[256] = L""; GetWindowTextW(h, c, 256); return c; }

HWND taskbarAt(POINT p) {
#ifdef TAPDECK_TEST_WINDOW    // the simulator lets windows cover its taskbar, so go by position
    HWND t = FindWindowW(L"Shell_TrayWnd", nullptr); RECT b{}; GetWindowRect(t, &b);
    if (t && PtInRect(&b, p)) return t;
#endif
    HWND h = WindowFromPoint(p); h = h ? GetAncestor(h, GA_ROOT) : nullptr;
    if (!h) return nullptr;
    const wstring c = className(h);
    return c == L"Shell_TrayWnd" || c == L"Shell_SecondaryTrayWnd" ? h : nullptr;
}

bool isAppWindow(HWND h) {
    if (!IsWindowVisible(h)) return false;
    const LONG_PTR ex = GetWindowLongPtrW(h, GWL_EXSTYLE);
    if (!(ex & WS_EX_APPWINDOW) && ((ex & (WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE)) || GetWindow(h, GW_OWNER))) return false;
    if (!GetWindowTextLengthW(h)) return false;
    DWORD cloaked = 0;      // suspended store apps, and windows on other virtual desktops
    if (SUCCEEDED(DwmGetWindowAttribute(h, DWMWA_CLOAKED, &cloaked, sizeof cloaked)) && cloaked) return false;
    const wstring c = className(h);
    for (const wchar_t* s : {L"Progman", L"WorkerW", L"Shell_TrayWnd", L"Shell_SecondaryTrayWnd", L"Windows.UI.Core.CoreWindow", L"TapDeckOverlay"})
        if (c == s) return false;
    return true;
}
std::vector<HWND> appWindows() {
    std::vector<HWND> v;
    EnumWindows([](HWND h, LPARAM l) -> BOOL { if (isAppWindow(h)) ((std::vector<HWND>*)l)->push_back(h); return TRUE; }, (LPARAM)&v);
    return v;
}

static wstring windowAppId(HWND h) {
    IPropertyStore* s = nullptr; wstring r;
    if (SUCCEEDED(SHGetPropertyStoreForWindow(h, kIidStore, (void**)&s))) {
        PROPVARIANT v; PropVariantInit(&v);
        if (SUCCEEDED(s->GetValue(kAppId, &v)) && v.vt == VT_LPWSTR && v.pwszVal) r = v.pwszVal;
        PropVariantClear(&v); s->Release();
    }
    return r;
}
static void processOf(HWND h, wstring& exe, wstring& packageId) {
    DWORD pid = 0; GetWindowThreadProcessId(h, &pid);
    HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!p) return;
    wchar_t b[1024]; DWORD n = 1024;
    if (QueryFullProcessImageNameW(p, 0, b, &n)) exe.assign(b, n);
#ifndef TAPDECK_TEST_WINDOW    // the simulator used for tests lacks this call
    UINT32 m = 1024;
    if (GetApplicationUserModelId(p, &m, b) == ERROR_SUCCESS) packageId = b;
#else
    (void)packageId;
#endif
    CloseHandle(p);
}

// The taskbar groups windows by app id. Try the exact id first, then the program behind it.
static std::vector<HWND> windowsOf(const wstring& id, wstring& name) {
    wstring target;
    IShellItem2* item = nullptr;
    if (!id.empty() && SUCCEEDED(SHCreateItemFromParsingName((L"shell:AppsFolder\\" + id).c_str(), nullptr, kIidItem2, (void**)&item))) {
        LPWSTR s = nullptr;
        if (SUCCEEDED(item->GetString(kLinkTarget, &s)) && s) { target = s; CoTaskMemFree(s); s = nullptr; }
        if (SUCCEEDED(item->GetDisplayName(SIGDN_NORMALDISPLAY, &s)) && s) { if (*s) name = s; CoTaskMemFree(s); }
        item->Release();
    }
    if (target.empty() && ends(id, L".exe")) target = id;           // ids that simply are the program's path
    const bool wholePath = target.size() > 2 && target[1] == L':';  // else it starts with a {known-folder} code
    const bool files = same(id, L"Microsoft.Windows.Explorer");
    if (same(leaf(target), L"explorer.exe")) target.clear();        // Explorer hosts much more than folders
    std::vector<HWND> exact, byName;
    for (HWND h : appWindows()) {
        const wstring own = windowAppId(h);
        if (!own.empty() && same(own, id)) { exact.push_back(h); continue; }
        if (files) { const wstring c = className(h); if (c == L"CabinetWClass" || c == L"ExploreWClass") exact.push_back(h); continue; }
        if (!own.empty()) continue;                                 // clearly belongs to another icon
        wstring exe, package; processOf(h, exe, package);
        if (!package.empty() ? same(package, id)
            : !target.empty() && (wholePath ? same(exe, target) : same(leaf(exe), leaf(target)))) exact.push_back(h);
        else if (name.size() > 2 && ends(title(h), name)) byName.push_back(h);
    }
    return exact.empty() ? byName : exact;
}

struct Element {
    IUIAutomationElement* e = nullptr;
    wstring cls, id, name; int type = 0; RECT box{};
    static wstring text(BSTR b) { wstring s = b ? wstring(b, SysStringLen(b)) : L""; SysFreeString(b); return s; }
    void read() {
        BSTR b = nullptr;
        if (SUCCEEDED(e->get_CurrentClassName(&b))) cls = text(b);
        b = nullptr; if (SUCCEEDED(e->get_CurrentAutomationId(&b))) id = text(b);
        b = nullptr; if (SUCCEEDED(e->get_CurrentName(&b))) name = text(b);
        CONTROLTYPEID t = 0; e->get_CurrentControlType(&t); type = t;
        e->get_CurrentBoundingRectangle(&box);
    }
    bool appButton() const { return starts(id, L"Appid:") || cls.find(L"TaskListButton") != wstring::npos; }
    bool offLimits() const {        // Start, search, clock, volume, tray icons, widgets...
        for (const wchar_t* s : {L"SystemTray", L"TrayNotify", L"TrayClock", L"Start", L"Notif", L"SearchBox", L"Widgets", L"TrayButton"})
            if (cls.find(s) != wstring::npos) return true;
        return type == UIA_ButtonControlTypeId || type == UIA_EditControlTypeId || type == UIA_ListItemControlTypeId || type == UIA_SplitButtonControlTypeId;
    }
};

static wstring tidyName(wstring n) {    // "Notepad - 2 running windows" -> "Notepad"
    const size_t i = n.rfind(L" - ");
    if (i != wstring::npos && n.find_first_of(L"0123456789", i) != wstring::npos) n.resize(i);
    return n;
}

static void describe(IUIAutomation* ui, HWND bar, POINT p, TaskbarHit& hit) {
    IUIAutomationElement* e = nullptr;
    IUIAutomationTreeWalker* walk = nullptr;
    if (FAILED(ui->ElementFromPoint(p, &e)) || !e) return;          // unsure: leave it alone
    ui->get_ControlViewWalker(&walk);
    Element app; bool found = false, no = false, list10 = false;
    for (int depth = 0; e && depth < 10; depth++) {
        Element x; x.e = e; x.read();
        if (x.appButton()) { app = x; found = true; }
        else if (!found && x.offLimits()) { no = true; if (app.id.empty()) app = x; }
        if (x.cls == L"MSTaskListWClass") list10 = true;            // Windows 10 keeps app buttons in here
        UIA_HWND own = nullptr; e->get_CurrentNativeWindowHandle(&own);
        IUIAutomationElement* up = nullptr;
        if (!found && (HWND)own != bar && walk) walk->GetParentElement(e, &up);
        e->Release(); e = up;
    }
    if (e) e->Release();
    if (walk) walk->Release();
    if (!found && list10 && !app.id.empty()) found = true;
    if (found) {
        wstring id = app.id;
        if (starts(id, L"Appid:")) id.erase(0, 6);
        while (!id.empty() && id[0] == L' ') id.erase(0, 1);
        const wstring label = tidyName(app.name);
        hit.kind = TaskbarHit::App; hit.icon = app.box; hit.name = label;
        hit.windows = windowsOf(id, hit.name);
        // With "never combine" each window has its own button, labelled with its title.
        std::vector<HWND> one;
        for (HWND h : hit.windows) if (same(title(h), label)) one.push_back(h);
        if (one.size() == 1 && hit.windows.size() > 1 && !same(label, hit.name)) hit.windows = one;
        return;
    }
    if (no) return;
    // Looks empty. Double-check that no button covers this spot before saying so.
    IUIAutomationElement* root = nullptr; IUIAutomationCondition* any = nullptr; IUIAutomationElementArray* all = nullptr;
    bool clear = false;
    if (SUCCEEDED(ui->ElementFromHandle((UIA_HWND)bar, &root)) && root && SUCCEEDED(ui->CreateTrueCondition(&any)) &&
        SUCCEEDED(root->FindAll(TreeScope_Descendants, any, &all)) && all) {
        int n = 0; all->get_Length(&n); clear = n > 0;
        for (int i = 0; i < n && clear; i++) {
            Element x; if (FAILED(all->GetElement(i, &x.e)) || !x.e) continue;
            x.read();
            if ((x.offLimits() || x.appButton()) && PtInRect(&x.box, p)) clear = false;
            x.e->Release();
        }
    }
    release(all); release(any); release(root);
    if (clear) { hit.kind = TaskbarHit::Empty; hit.icon = {p.x - 20, p.y - 12, p.x + 20, p.y + 12}; }
}

#ifdef TAPDECK_TEST_WINDOW    // the test desktop has a simple taskbar made of plain buttons
static void describeTest(HWND bar, POINT p, TaskbarHit& hit) {
    RECT b; GetWindowRect(bar, &b);
    if (p.x > 600) { hit.kind = TaskbarHit::Empty; hit.icon = {p.x - 20, p.y - 12, p.x + 20, p.y + 12}; return; }
    hit.icon = {p.x - 24, b.top, p.x + 24, b.bottom}; hit.kind = TaskbarHit::App;
    hit.windows = windowsOf(L"C:\\none\\test.exe", hit.name = L"TapDeck demo");
}
#endif

void TaskbarScout::run() {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    IUIAutomation* ui = nullptr;
    while (!quit_) {
        WaitForSingleObject(wake_, INFINITE);
        POINT p; TaskbarHit hit;
        { std::lock_guard<std::mutex> l(lock_); if (!pending_) continue; pending_ = false; p = point_; hit.gesture = gesture_; }
        if (HWND bar = taskbarAt(p)) {
#ifdef TAPDECK_TEST_WINDOW
            describeTest(bar, p, hit);
#else
            if (!ui) CoCreateInstance(kClsidAutomation, nullptr, CLSCTX_INPROC_SERVER, kIidAutomation, (void**)&ui);
            if (ui) describe(ui, bar, p, hit);
#endif
        }
        { std::lock_guard<std::mutex> l(lock_); answer_ = hit; }
        PostMessageW(notify_, message_, 0, 0);
    }
    release(ui);
    CoUninitialize();
}
bool TaskbarScout::start(HWND n, UINT m) {
    notify_ = n; message_ = m;
    wake_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    thread_ = CreateThread(nullptr, 0, entry, this, 0, nullptr);
    return thread_ != nullptr;
}
void TaskbarScout::stop() { quit_ = true; SetEvent(wake_); WaitForSingleObject(thread_, 1000); }
void TaskbarScout::ask(POINT p, unsigned g) { { std::lock_guard<std::mutex> l(lock_); point_ = p; gesture_ = g; pending_ = true; } SetEvent(wake_); }
