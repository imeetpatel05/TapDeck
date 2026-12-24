// TapDeck: trackpad window management for Windows.
#include "controls.h"
#include "mover.h"
#include "overlay.h"
#include "padlogic.h"
#include "taskbar.h"
#include "touchpad.h"
#include <dwmapi.h>
#include <shellapi.h>
#include <windowsx.h>
#include <map>
#include <string>

enum { WM_TRAY = WM_APP + 1, WM_SHOWHELP, WM_SCOUT, WM_LEVEL, HK_ESC = 1, T_SCROLL = 1, T_DEMO, T_DENIED, T_FRONT, T_SETTLE, T_ORDER, T_PADHIDE, T_PADHOOK,
       ID_ON = 100, ID_GAP0, ID_GAP1, ID_GAP2, ID_KEY0, ID_KEY1, ID_KEY2, ID_KEY3, ID_BOOT, ID_HELP, ID_PADHELP, ID_DEMO, ID_QUIT };
static const wchar_t *kName = L"TapDeck", *kKey = L"Software\\TapDeck", *kRun = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";

struct Remembered { RECT original{}, placed{}; Action action = Action::None; };

static HWND g_msg, g_target, g_demo;
static HHOOK g_wheelHook;
static HICON g_icon;
static Overlay g_overlay;
static Mover g_mover;
static Touchpad g_pad;
static Controls g_controls;
static TaskbarScout g_scout;
static Recognizer g_rec;
static OverlayState g_state;
static std::map<HWND, Remembered> g_memory;
static bool g_enabled = true, g_warned = false;
static int g_gap = 1;                   // 0 none, 1 small, 2 large
static int g_demoTick = -1; static POINT g_demoPoint;
static UINT g_taskbarCreated;

// ---------- settings ----------
static DWORD readSetting(const wchar_t* n, DWORD d) {
    DWORD v = d, s = sizeof v;
    RegGetValueW(HKEY_CURRENT_USER, kKey, n, RRF_RT_REG_DWORD, nullptr, &v, &s);
    return v;
}
static void writeSetting(const wchar_t* n, DWORD v) { RegSetKeyValueW(HKEY_CURRENT_USER, kKey, n, REG_DWORD, &v, sizeof v); }
static bool startsWithWindows() { return RegGetValueW(HKEY_CURRENT_USER, kRun, kName, RRF_RT_REG_SZ, nullptr, nullptr, nullptr) == ERROR_SUCCESS; }
static void setStartWithWindows(bool on) {
    if (!on) { RegDeleteKeyValueW(HKEY_CURRENT_USER, kRun, kName); return; }
    wchar_t p[MAX_PATH]; GetModuleFileNameW(nullptr, p, MAX_PATH);
    std::wstring q = L"\"" + std::wstring(p) + L"\"";
    RegSetKeyValueW(HKEY_CURRENT_USER, kRun, kName, REG_SZ, q.c_str(), (DWORD)((q.size() + 1) * sizeof(wchar_t)));
}
static COLORREF accentColour() {
    DWORD v = 0, s = sizeof v;
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\DWM", L"AccentColor", RRF_RT_REG_DWORD, nullptr, &v, &s) == ERROR_SUCCESS) return v & 0xFFFFFF;
    return RGB(0, 120, 215);
}

// ---------- geometry ----------
RECT snapRect(Action a, const RECT& w, int gap) {
    if (a == Action::Max) return w;
    const long mx = (w.left + w.right) / 2, my = (w.top + w.bottom) / 2, h1 = gap / 2, h2 = gap - h1;
    RECT r = {w.left + gap, w.top + gap, w.right - gap, w.bottom - gap};
    if (a == Action::Left || a == Action::TopLeft || a == Action::BottomLeft) r.right = mx - h1;
    if (a == Action::Right || a == Action::TopRight || a == Action::BottomRight) r.left = mx + h2;
    if (a == Action::TopLeft || a == Action::TopRight) r.bottom = my - h1;
    if (a == Action::BottomLeft || a == Action::BottomRight) r.top = my + h2;
    return r;
}
static bool near4(const RECT& a, const RECT& b) {
    return std::abs(a.left - b.left) < 8 && std::abs(a.top - b.top) < 8 && std::abs(a.right - b.right) < 8 && std::abs(a.bottom - b.bottom) < 8;
}

// ---------- which window is under the cursor? ----------
static double scaleOf(HWND h) { const UINT d = GetDpiForWindow(h); return d ? d / 96.0 : 1; }

static HWND titlebarAt(POINT p) {
    HWND hit = WindowFromPoint(p), root = hit ? GetAncestor(hit, GA_ROOT) : nullptr;
    if (!root || !IsWindowVisible(root) || IsHungAppWindow(root)) return nullptr;
    wchar_t c[64] = L""; GetClassNameW(root, c, 64);
    for (const wchar_t* s : {L"Progman", L"WorkerW", L"Shell_TrayWnd", L"Shell_SecondaryTrayWnd", L"TapDeckOverlay", L"XamlExplorerHostIslandWindow", L"Windows.UI.Core.CoreWindow"})
        if (!lstrcmpW(c, s)) return nullptr;
    const LONG_PTR st = GetWindowLongPtrW(root, GWL_STYLE);
    if (!(st & (WS_THICKFRAME | WS_SYSMENU | WS_MINIMIZEBOX))) return nullptr;     // menus, popups
    const RECT f = visibleFrame(root);
    MONITORINFO mi{}; mi.cbSize = sizeof mi; GetMonitorInfoW(MonitorFromWindow(root, MONITOR_DEFAULTTONEAREST), &mi);
    if (!IsZoomed(root) && EqualRect(&f, &mi.rcMonitor)) return nullptr;            // full-screen video or game
    const double k = scaleOf(root);
    if (p.y < f.top || p.y >= f.top + (long)(72 * k)) return nullptr;               // never a title bar, whatever the app says
    // Ask the window that is really under the cursor. Windows Terminal's outer window answers "title bar"
    // for every point, even over its text, so its answer only counts where nothing else covers it.
    DWORD_PTR ht = 0;
    if (SendMessageTimeoutW(hit, WM_NCHITTEST, 0, MAKELPARAM(p.x, p.y), SMTO_ABORTIFHUNG | SMTO_BLOCK, 40, &ht))
        if (ht == HTCAPTION || ht == HTSYSMENU || ht == HTMINBUTTON || ht == HTMAXBUTTON || ht == HTCLOSE || ht == HTTOP) return root;
    // An ordinary title bar sits above the app's content, so anything inside the content is not it.
    POINT content{0, 0}; ClientToScreen(root, &content);
    if (content.y - f.top > (long)(20 * k)) return nullptr;
    // Browsers, VS Code and others draw their own title bar: accept the top strip.
    return p.y < f.top + (long)(40 * k) ? root : nullptr;
}

// ---------- keep the page from scrolling during a gesture ----------
static LRESULT CALLBACK wheelProc(int code, WPARAM w, LPARAM l) {
    if (code == HC_ACTION && (w == WM_MOUSEWHEEL || w == WM_MOUSEHWHEEL)) return 1;
    return CallNextHookEx(nullptr, code, w, l);
}
static void blockScroll() {
    KillTimer(g_msg, T_SCROLL);
    if (!g_wheelHook) g_wheelHook = SetWindowsHookExW(WH_MOUSE_LL, wheelProc, GetModuleHandleW(nullptr), 0);
}
static void unblockScroll() {
    KillTimer(g_msg, T_SCROLL);
    if (g_wheelHook) { UnhookWindowsHookEx(g_wheelHook); g_wheelHook = nullptr; }
}


// ---------- taskbar gestures ----------
struct Plan {
    enum What { Nothing, Open, OpenSide, Maximize, Minimize, Close, ShowDesktop, BringBack, Desktop } what = Nothing;
    HWND h = nullptr; Action side = Action::None; RECT target{}; int step = 0;
};
static Plan g_plan;
static TaskbarHit g_hit;
static bool g_known = false;                    // has the scout answered for this gesture?
static Action g_late = Action::None;            // a flick that finished before the answer came
static ULONGLONG g_lateAt = 0;
static std::vector<HWND> g_tucked;              // windows we minimized with "show desktop", front to back
static HWND g_front, g_settle; static RECT g_settleTo; static int g_frontTries;

// Where a window is, or will be once it is no longer minimized (visible bounds).
static RECT normalRect(HWND h) {
    WINDOWPLACEMENT p{}; p.length = sizeof p; GetWindowPlacement(h, &p);
    RECT r = p.rcNormalPosition;
    MONITORINFO mi{}; mi.cbSize = sizeof mi; GetMonitorInfoW(MonitorFromRect(&r, MONITOR_DEFAULTTONEAREST), &mi);
    if (!(GetWindowLongPtrW(h, GWL_EXSTYLE) & WS_EX_TOOLWINDOW)) OffsetRect(&r, mi.rcWork.left - mi.rcMonitor.left, mi.rcWork.top - mi.rcMonitor.top);
    if (GetWindowLongPtrW(h, GWL_STYLE) & WS_THICKFRAME) { const int e = (int)(7 * scaleOf(h)); r.left += e; r.right -= e; r.bottom -= e; }
    return r;
}
static RECT openRect(HWND h) {
    if (!IsIconic(h)) return visibleFrame(h);
    WINDOWPLACEMENT p{}; p.length = sizeof p; GetWindowPlacement(h, &p);
    const RECT r = normalRect(h);
    if (!(p.flags & WPF_RESTORETOMAXIMIZED)) return r;
    MONITORINFO mi{}; mi.cbSize = sizeof mi; GetMonitorInfoW(MonitorFromRect(&r, MONITOR_DEFAULTTONEAREST), &mi);
    return mi.rcWork;
}

static void bring(HWND h) {
    // Windows only lets the app that got the latest input change the active window.
    INPUT i{}; i.type = INPUT_MOUSE; SendInput(1, &i, sizeof i);
    SetForegroundWindow(h);
    if (GetForegroundWindow() != h) SwitchToThisWindow(h, TRUE);
}
static void bringSoon(HWND h) { g_front = h; g_frontTries = 25; SetTimer(g_msg, T_FRONT, 20, nullptr); }
static bool show(HWND h, int how) {
    if (ShowWindowAsync(h, how) || GetLastError() != ERROR_ACCESS_DENIED) return true;
    g_mover.denied = true; SetTimer(g_msg, T_DENIED, 50, nullptr);
    return false;
}

static int desktopCount(int& current) {         // virtual desktops, or 0 if Windows doesn't say
    static const wchar_t* key = L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\VirtualDesktops";
    BYTE ids[16 * 64], now[16]; DWORD a = sizeof ids, b = sizeof now;
    if (RegGetValueW(HKEY_CURRENT_USER, key, L"VirtualDesktopIDs", RRF_RT_REG_BINARY, nullptr, ids, &a) != ERROR_SUCCESS ||
        RegGetValueW(HKEY_CURRENT_USER, key, L"CurrentVirtualDesktop", RRF_RT_REG_BINARY, nullptr, now, &b) != ERROR_SUCCESS || b != 16) return 0;
    for (DWORD i = 0; i + 16 <= a; i += 16) if (!memcmp(ids + i, now, 16)) { current = i / 16; return a / 16; }
    return 0;
}

static void planFor(Action a) {     // decide what lifting the fingers now would do, and how to preview it
    g_plan = {}; OverlayState& s = g_state;
    s.preview = false; s.dim = false; s.glyph = Glyph::FromAction; s.label[0] = 0;
    auto say = [&](std::wstring t) { if (t.size() > 44) t = t.substr(0, 43) + L"\u2026"; lstrcpynW(s.label, t.c_str(), 80); };
    auto glide = [&](const RECT& from, const RECT& to) {
        const POINT c = {(from.left + from.right) / 2, (from.top + from.bottom) / 2}, d = {(to.left + to.right) / 2, (to.top + to.bottom) / 2};
        s.window = from; s.target = to; s.preview = PtInRect(&s.monitor, c) && PtInRect(&s.monitor, d);
    };
    MONITORINFO mi{}; mi.cbSize = sizeof mi; GetMonitorInfoW(MonitorFromPoint(s.cursor, MONITOR_DEFAULTTONEAREST), &mi);
    if (a == Action::BottomLeft || a == Action::BottomRight) a = Action::Min;

    if (g_hit.kind == TaskbarHit::Empty) {
        g_tucked.erase(std::remove_if(g_tucked.begin(), g_tucked.end(), [](HWND h) { return !IsWindow(h) || !IsIconic(h); }), g_tucked.end());
        if (a == Action::Min) {
            g_plan.what = Plan::ShowDesktop; say(L"Show desktop"); s.glyph = Glyph::Fold; glide(mi.rcWork, s.anchor);
        } else if (a == Action::Max) {
            s.glyph = Glyph::Open;
            if (g_tucked.empty()) { s.dim = true; say(L"No windows to bring back"); return; }
            g_plan.what = Plan::BringBack; say(L"Bring windows back"); glide(s.anchor, mi.rcWork);
        } else if (a == Action::Left || a == Action::Right) {   // same direction as Windows' own desktop swipe
            const int step = a == Action::Left ? 1 : -1; int cur = 0; const int n = desktopCount(cur);
            s.glyph = step > 0 ? Glyph::SlideRight : Glyph::SlideLeft;
            if (n == 1) { s.dim = true; say(L"Only one desktop"); return; }
            if (n && (cur + step < 0 || cur + step >= n)) { s.dim = true; say(step > 0 ? L"This is the last desktop" : L"This is the first desktop"); return; }
            g_plan.what = Plan::Desktop; g_plan.step = step;
            say(n ? L"Desktop " + std::to_wstring(cur + step + 1) + L" of " + std::to_wstring(n) : step > 0 ? L"Next desktop" : L"Previous desktop");
        } else if (a == Action::None) say(L"Desktop");
        else { s.dim = true; say(L"Desktop"); s.view.action = Action::None; }
        return;
    }

    auto& w = g_hit.windows; const std::wstring& name = g_hit.name;
    w.erase(std::remove_if(w.begin(), w.end(), [](HWND h) { return !IsWindow(h); }), w.end());
    if (a == Action::None) { say(name); return; }
    if (w.empty()) { s.dim = true; s.view.action = Action::None; say(name + L" isn't open"); return; }
    HWND tucked = nullptr, seen = nullptr, active = GetForegroundWindow();
    int open = 0;
    for (HWND h : w) { if (IsIconic(h)) { if (!tucked) tucked = h; } else { if (!seen) seen = h; open++; } }
    HWND current = std::find(w.begin(), w.end(), active) != w.end() && !IsIconic(active) ? active : seen ? seen : w[0];
    HWND opening = tucked ? tucked : current;

    switch (a) {
        case Action::Max:
            g_plan.what = Plan::Open; g_plan.h = opening; s.glyph = Glyph::Open; say(L"Open " + name); glide(s.anchor, openRect(opening)); break;
        case Action::TopLeft: case Action::TopRight: {
            static const int gaps[3] = {0, 8, 16};
            g_plan.what = Plan::OpenSide; g_plan.h = opening; g_plan.side = a == Action::TopLeft ? Action::Left : Action::Right;
            g_plan.target = snapRect(g_plan.side, mi.rcWork, (int)(gaps[g_gap] * s.scale));
            s.view.action = g_plan.side; say(L"Open " + name + (a == Action::TopLeft ? L" on the left" : L" on the right"));
            glide(IsIconic(opening) ? s.anchor : visibleFrame(opening), g_plan.target); break;
        }
        case Action::Min:
            s.glyph = Glyph::Fold;
            if (!open) { s.dim = true; say(name + L" is already minimized"); return; }
            g_plan.what = Plan::Minimize; say(L"Minimize " + name + (open > 1 ? L" (" + std::to_wstring(open) + L" windows)" : L""));
            glide(visibleFrame(seen), s.anchor); break;
        case Action::Left: case Action::Right: {
            s.glyph = a == Action::Right ? Glyph::SlideRight : Glyph::SlideLeft;
            if (w.size() < 2) { s.dim = true; say(L"Only one " + name + L" window"); return; }
            std::vector<HWND> o = w; std::sort(o.begin(), o.end());         // fixed order, so flipping goes round
            const size_t n = o.size(), i = std::find(o.begin(), o.end(), current) - o.begin();
            g_plan.what = Plan::Open; g_plan.h = o[(i + (a == Action::Right ? 1 : n - 1)) % n];
            wchar_t t[128] = L""; GetWindowTextW(g_plan.h, t, 128); say(t);
            glide(s.anchor, openRect(g_plan.h)); break;
        }
        case Action::Close: {
            g_plan.what = Plan::Close; g_plan.h = current; say(L"Close " + name);
            if (!IsIconic(current)) { RECT f = visibleFrame(current), t = f; InflateRect(&t, -(f.right - f.left) / 5, -(f.bottom - f.top) / 5); glide(f, t); }
            break;
        }
        default: break;
    }
}
// Pinch out arrives as Max too, so it is told apart by the finger spread.
static void planTaskbar() {
    g_state.view = g_rec.view;
    const Action a = g_state.view.action;
    planFor(a);
    if (a == Action::Max && g_state.view.pinch > 1.1 && g_hit.kind == TaskbarHit::App && g_plan.h) {
        g_plan.what = Plan::Maximize; g_state.glyph = Glyph::FromAction;
        const std::wstring t = L"Maximize " + g_hit.name.substr(0, 40); lstrcpynW(g_state.label, t.c_str(), 80);
        MONITORINFO mi{}; mi.cbSize = sizeof mi; const RECT r = openRect(g_plan.h);
        GetMonitorInfoW(MonitorFromRect(&r, MONITOR_DEFAULTTONEAREST), &mi); g_state.target = mi.rcWork;
    } else if ((a == Action::Max || a == Action::Close) && g_state.view.pinch != 1 && g_hit.kind == TaskbarHit::Empty) {
        g_plan = {}; g_state.preview = false; g_state.dim = true; g_state.view.action = Action::None;     // pinching empty space does nothing
        lstrcpynW(g_state.label, L"Desktop", 80); g_state.glyph = Glyph::FromAction;
    }
}

static bool refreshMemory(HWND h, Remembered*& out);
static void rememberSize(HWND h) {
    Remembered* r;
    if (!IsIconic(h)) { refreshMemory(h, r); return; }
    if (g_memory[h].action == Action::None) g_memory[h].original = normalRect(h);
}

static void runPlan() {
    const Plan p = g_plan; g_plan = {};
    HWND h = p.h;
    if (h && (!IsWindow(h) || IsHungAppWindow(h))) return;
    switch (p.what) {
        case Plan::Open: if (!IsIconic(h) || show(h, SW_RESTORE)) bringSoon(h); break;
        case Plan::Maximize:
            if (!IsZoomed(h) || IsIconic(h)) {
                rememberSize(h); Remembered& r = g_memory[h];
                if (IsIconic(h)) { if (!show(h, SW_SHOWMAXIMIZED)) break; }
                else { Move m; m.hwnd = h; m.target = g_state.target; m.maximize = true; m.restore = r.original; g_mover.glide(m); }
                r.action = Action::Max; r.placed = g_state.target;
            }
            bringSoon(h); break;
        case Plan::OpenSide: {
            rememberSize(h); Remembered& r = g_memory[h];
            r.action = p.side; r.placed = p.target;
            if (IsIconic(h)) {      // let Windows open it straight into place, then settle the last pixels
                RECT o = p.target;
                if (GetWindowLongPtrW(h, GWL_STYLE) & WS_THICKFRAME) { const int e = (int)(7 * scaleOf(h)); o.left -= e; o.right += e; o.bottom += e; }
                MONITORINFO mi{}; mi.cbSize = sizeof mi; GetMonitorInfoW(MonitorFromRect(&o, MONITOR_DEFAULTTONEAREST), &mi);
                OffsetRect(&o, mi.rcMonitor.left - mi.rcWork.left, mi.rcMonitor.top - mi.rcWork.top);
                WINDOWPLACEMENT w{}; w.length = sizeof w; GetWindowPlacement(h, &w);
                w.flags = WPF_ASYNCWINDOWPLACEMENT; w.showCmd = SW_SHOWNORMAL; w.rcNormalPosition = o;
                if (!SetWindowPlacement(h, &w)) { show(h, SW_RESTORE); break; }
                g_settle = h; g_settleTo = p.target; SetTimer(g_msg, T_SETTLE, 380, nullptr);
            } else { Move m; m.hwnd = h; m.target = p.target; m.restore = r.original; g_mover.glide(m); SetTimer(g_msg, T_DENIED, 700, nullptr); }
            bringSoon(h); break;
        }
        case Plan::Minimize: for (HWND w : g_hit.windows) if (IsWindow(w) && !IsIconic(w)) show(w, SW_MINIMIZE); break;
        case Plan::Close: PostMessageW(h, WM_SYSCOMMAND, SC_CLOSE, 0); break;
        case Plan::ShowDesktop: {
            std::vector<HWND> now;
            for (HWND w : appWindows()) if (!IsIconic(w) && (GetWindowLongPtrW(w, GWL_STYLE) & WS_MINIMIZEBOX)) now.push_back(w);
            for (HWND w : now) ShowWindowAsync(w, SW_SHOWMINNOACTIVE);
            for (HWND w : g_tucked) if (std::find(now.begin(), now.end(), w) == now.end()) now.push_back(w);
            g_tucked = now;
            if (HWND d = GetShellWindow()) SetForegroundWindow(d);
            break;
        }
        case Plan::BringBack:
            for (size_t i = g_tucked.size(); i-- > 0;) {
                WINDOWPLACEMENT w{}; w.length = sizeof w;
                if (!GetWindowPlacement(g_tucked[i], &w)) continue;
                ShowWindowAsync(g_tucked[i], w.flags & WPF_RESTORETOMAXIMIZED ? SW_SHOWMAXIMIZED : SW_SHOWNOACTIVATE);
            }
            SetTimer(g_msg, T_ORDER, 260, nullptr); break;
        case Plan::Desktop: {
            for (int k : {VK_SHIFT, VK_MENU, VK_CONTROL, VK_LWIN, VK_RWIN}) if (GetAsyncKeyState(k) < 0) return;    // don't mix with held keys
            const WORD arrow = p.step > 0 ? VK_RIGHT : VK_LEFT, keys[3] = {VK_LCONTROL, VK_LWIN, arrow};
            INPUT in[6]{};
            for (int i = 0; i < 6; i++) {
                const WORD k = keys[i < 3 ? i : 5 - i];
                in[i].type = INPUT_KEYBOARD; in[i].ki.wVk = k;
                in[i].ki.dwFlags = (i < 3 ? 0 : KEYEVENTF_KEYUP) | (k == VK_LCONTROL ? 0 : KEYEVENTF_EXTENDEDKEY);
            }
            SendInput(6, in, sizeof *in); break;
        }
        default: break;
    }
}

static void onTaskbarTimer(WPARAM t) {
    if (t == T_FRONT) {
        if (--g_frontTries <= 0 || !IsWindow(g_front)) { KillTimer(g_msg, T_FRONT); return; }
        if (!IsIconic(g_front)) { KillTimer(g_msg, T_FRONT); bring(g_front); }
    } else if (t == T_SETTLE) {
        KillTimer(g_msg, T_SETTLE);
        if (!IsWindow(g_settle) || IsIconic(g_settle) || IsZoomed(g_settle)) return;
        const RECT f = visibleFrame(g_settle), &g = g_settleTo;
        const long off = std::max({std::abs(f.left - g.left), std::abs(f.top - g.top), std::abs(f.right - g.right), std::abs(f.bottom - g.bottom)});
        if (off > 1) { Move m; m.hwnd = g_settle; m.target = g; g_mover.glide(m); }
    } else if (t == T_ORDER) {      // put the stack back the way it was
        KillTimer(g_msg, T_ORDER);
        for (size_t i = g_tucked.size(); i-- > 0;)
            if (IsWindow(g_tucked[i]) && !IsIconic(g_tucked[i])) SetWindowPos(g_tucked[i], HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_ASYNCWINDOWPOS);
        if (!g_tucked.empty() && IsWindow(g_tucked[0])) bringSoon(g_tucked[0]);
        g_tucked.clear();
    }
}

static bool beginTaskbar(POINT p) {
    MONITORINFO mi{}; mi.cbSize = sizeof mi; GetMonitorInfoW(MonitorFromPoint(p, MONITOR_DEFAULTTONEAREST), &mi);
    HWND bar = taskbarAt(p);
    const unsigned next = g_state.gesture + 1;
    g_state = {}; g_state.gesture = next; g_state.active = true; g_state.taskbar = true;
    g_state.monitor = mi.rcMonitor; g_state.cursor = p; g_state.scale = scaleOf(bar); g_state.accent = accentColour();
    g_state.anchor = {p.x - 20, p.y - 12, p.x + 20, p.y + 12};
    g_rec.closeAt = 0.48;           // icons are small, so closing needs a bigger pinch
    g_known = false; g_late = Action::None; g_hit = {}; g_plan = {};
    unblockScroll();                // the volume icon keeps working
    g_scout.ask(p, next);
    RegisterHotKey(g_msg, HK_ESC, MOD_NOREPEAT, VK_ESCAPE);
    return true;
}
static void endTaskbar(bool commit) {
    UnregisterHotKey(g_msg, HK_ESC);
    const Action a = commit ? g_rec.view.action : Action::None;
    g_state.active = false; g_state.committed = commit && g_plan.what != Plan::Nothing;
    g_overlay.set(g_state);
    if (a == Action::None) return;
    if (!g_known) { g_late = a; g_lateAt = GetTickCount64(); return; }
    runPlan();
}
static void onScout() {
    TaskbarHit hit = g_scout.take();
    if (hit.gesture != g_state.gesture || !g_state.taskbar || g_known) return;
    g_hit = hit; g_known = true;
    if (hit.kind == TaskbarHit::Other) { g_late = Action::None; if (g_rec.active()) { g_rec.abort(); endTaskbar(false); } return; }
    g_state.anchor = hit.icon;
    if (g_state.active) { planTaskbar(); g_overlay.set(g_state); }
    else if (g_late != Action::None) {
        if (GetTickCount64() - g_lateAt < 700) { planTaskbar(); runPlan(); }
        g_late = Action::None;
    }
}

// ---------- title bar gestures ----------
static bool refreshMemory(HWND h, Remembered*& out) {   // true if the window still sits where we put it
    for (auto i = g_memory.begin(); i != g_memory.end();) i = IsWindow(i->first) ? std::next(i) : g_memory.erase(i);
    Remembered& r = g_memory[h]; out = &r;
    const RECT now = visibleFrame(h);
    if (r.action != Action::None && (g_mover.busy(h) || near4(now, r.placed) || (r.action == Action::Max && IsZoomed(h)))) return true;
    r.action = Action::None; r.original = now;
    if (IsZoomed(h)) {
        WINDOWPLACEMENT p{}; p.length = sizeof p;
        if (GetWindowPlacement(h, &p)) r.original = p.rcNormalPosition;
        r.action = Action::Max; r.placed = now;
    }
    return r.action != Action::None;
}

static void retarget() {        // work out where the current direction leads
    const Action a = g_state.view.action;
    MONITORINFO mi{}; mi.cbSize = sizeof mi;
    GetMonitorInfoW(MonitorFromPoint(g_state.cursor, MONITOR_DEFAULTTONEAREST), &mi);
    static const int gaps[3] = {0, 8, 16};
    g_state.target = snapRect(a, mi.rcWork, (int)(gaps[g_gap] * g_state.scale));
    auto m = g_memory.find(g_target);       // same swipe again = back to the original size
    if (m != g_memory.end() && m->second.action == a && a != Action::None) g_state.target = m->second.original;
}

static bool beginGesture(POINT p) {
    if (!g_enabled) return false;
    if (taskbarAt(p)) return beginTaskbar(p);
    HWND h = titlebarAt(p);
    if (!h) return false;
    g_target = h;
    Remembered* r; refreshMemory(h, r);
    MONITORINFO mi{}; mi.cbSize = sizeof mi; GetMonitorInfoW(MonitorFromPoint(p, MONITOR_DEFAULTTONEAREST), &mi);
    const unsigned next = g_state.gesture + 1;
    g_state = {}; g_state.gesture = next; g_state.active = true;
    g_state.monitor = mi.rcMonitor; g_state.window = visibleFrame(h); g_state.cursor = p;
    g_state.scale = scaleOf(g_msg); if (UINT d = GetDpiForWindow(h)) g_state.scale = d / 96.0;
    g_state.accent = accentColour();
    g_rec.closeAt = 0.62;
    blockScroll();
    RegisterHotKey(g_msg, HK_ESC, MOD_NOREPEAT, VK_ESCAPE);     // Esc is only taken while fingers are down
    return true;
}

static void endGesture(bool commit) {
    if (g_state.taskbar) { endTaskbar(commit); return; }
    UnregisterHotKey(g_msg, HK_ESC);
    SetTimer(g_msg, T_SCROLL, 900, nullptr);                    // swallow leftover scroll momentum
    const Action a = commit ? g_state.view.action : Action::None;
    g_state.active = false; g_state.committed = commit;
    g_overlay.set(g_state);
    HWND h = g_target;
    if (a == Action::None || !IsWindow(h)) return;
    if (a == Action::Close) { PostMessageW(h, WM_SYSCOMMAND, SC_CLOSE, 0); return; }   // apps can still ask to save
    if (a == Action::Min) { PostMessageW(h, WM_SYSCOMMAND, SC_MINIMIZE, 0); return; }
    Remembered& r = g_memory[h];
    Move m; m.hwnd = h; m.target = g_state.target; m.restore = r.original;
    if (r.action == a) r.action = Action::None;                 // undone
    else { r.action = a; r.placed = g_state.target; m.maximize = a == Action::Max; }
    g_mover.glide(m);
    SetTimer(g_msg, T_DENIED, 700, nullptr);
}

static void onFrame(const std::vector<Contact>& c, POINT* where = nullptr) {
    POINT p; if (where) p = *where; else GetCursorPos(&p);
    switch (g_rec.frame(c, [&] { return beginGesture(p); })) {
        case Recognizer::Event::Begin: g_overlay.set(g_state); break;
        case Recognizer::Event::Update: {
            if (g_state.taskbar) {
                if (!g_known) break;            // nothing to show until we know what is under the cursor
                static unsigned who; static Action last;
                if (who != g_state.gesture || last != g_rec.view.action || g_rec.view.pinch != 1) planTaskbar();
                else { const Action keep = g_state.view.action; g_state.view = g_rec.view; g_state.view.action = keep; }
                who = g_state.gesture; last = g_rec.view.action;
                g_overlay.set(g_state);
                break;
            }
            const Action before = g_state.view.action;
            g_state.view = g_rec.view;
            if (g_state.view.action != before) retarget();
            g_overlay.set(g_state);
            break;
        }
        case Recognizer::Event::Commit: endGesture(true); break;
        case Recognizer::Event::Cancel: endGesture(false); break;
        default:
            if (c.size() == 1 && g_wheelHook && !g_rec.active()) unblockScroll();
    }
}

#include "controlpad.h"

// ---------- demo: the real animation, driven by pretend fingers ----------
struct DemoMove { double dx, dy, spread; };
static const DemoMove kDemo[] = {{-13, 0, 20}, {13, 0, 20}, {10, -10, 20}, {-10, 10, 20}, {0, -13, 20}, {0, -13, 20}, {0, 0, 9}};
static LRESULT CALLBACK demoProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_PAINT) {
        PAINTSTRUCT ps; HDC dc = BeginPaint(h, &ps); RECT r; GetClientRect(h, &r);
        FillRect(dc, &r, (HBRUSH)(COLOR_WINDOW + 1)); SetBkMode(dc, TRANSPARENT);
        SelectObject(dc, GetStockObject(DEFAULT_GUI_FONT));
        DrawTextW(dc, L"TapDeck demo window", -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        EndPaint(h, &ps); return 0;
    }
    if (m == WM_SIZE) InvalidateRect(h, nullptr, FALSE);
    if (m == WM_DESTROY) { g_demo = nullptr; g_demoTick = -1; KillTimer(g_msg, T_DEMO); if (g_rec.active()) { g_rec.abort(); endGesture(false); } onFrame({}); }
    return DefWindowProcW(h, m, w, l);
}
static void startDemo() {
    if (g_demo) return;
    WNDCLASSW wc{}; wc.lpfnWndProc = demoProc; wc.hInstance = GetModuleHandleW(nullptr); wc.lpszClassName = L"TapDeckDemo";
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW); wc.hIcon = g_icon; RegisterClassW(&wc);
    RECT a; SystemParametersInfoW(SPI_GETWORKAREA, 0, &a, 0);
    const int w = (a.right - a.left) * 2 / 5, h = (a.bottom - a.top) * 9 / 20;
    g_demo = CreateWindowW(wc.lpszClassName, L"TapDeck demo", WS_OVERLAPPEDWINDOW | WS_VISIBLE,
                           (a.left + a.right - w) / 2, (a.top + a.bottom - h) / 2, w, h, nullptr, nullptr, wc.hInstance, nullptr);
    SetForegroundWindow(g_demo);
    g_demoTick = -60; SetTimer(g_msg, T_DEMO, 10, nullptr);
}
static void demoStep() {
    static ULONGLONG t0; const ULONGLONG t = GetTickCount64();
    if (g_demoTick < 0) { t0 = t + 700; g_demoTick = 0; }
    if (t < t0 || !g_demo) return;
    const int period = 1700, i = (int)((t - t0) / period), n = sizeof kDemo / sizeof *kDemo;
    if (i >= n) { DestroyWindow(g_demo); return; }
    const double u = ((t - t0) % period) / 1000.0, s = std::min(1.0, u / .45), e = s * s * (3 - 2 * s);
    if (u > .85) { onFrame({}); return; }
    if (!g_rec.active()) {
        if (u > .5) return;
        const RECT f = visibleFrame(g_demo);
        g_demoPoint = {(f.left + f.right) / 2, f.top + (long)(14 * scaleOf(g_demo))};
    }
    const double sp = 20 + (kDemo[i].spread - 20) * e, x = 50 + kDemo[i].dx * e, y = 30 + kDemo[i].dy * e;
    onFrame({{1, x - sp / 2, y}, {2, x + sp / 2, y}}, &g_demoPoint);
}

#ifdef TAPDECK_TEST_WINDOW
#include "../tests/taskbar_run.inc"
#include "../tests/pad_run.inc"
#include "../tests/titlebar_run.inc"
#endif

// ---------- tray ----------
static NOTIFYICONDATAW tray() { NOTIFYICONDATAW n{}; n.cbSize = sizeof n; n.hWnd = g_msg; n.uID = 1; return n; }
static void addTray() {
    auto n = tray(); n.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP; n.uCallbackMessage = WM_TRAY; n.hIcon = g_icon;
    lstrcpynW(n.szTip, kName, 128); Shell_NotifyIconW(NIM_ADD, &n);
}
static void balloon(const wchar_t* text) {
    auto n = tray(); n.uFlags = NIF_INFO; n.dwInfoFlags = NIIF_INFO;
    lstrcpynW(n.szInfoTitle, kName, 64); lstrcpynW(n.szInfo, text, 256); Shell_NotifyIconW(NIM_MODIFY, &n);
}
static void showHelp() {
    std::wstring t = L"Use two fingers on the touchpad. What happens depends on where the cursor is.\n\n"
        L"ON A WINDOW'S TITLE BAR\nSwipe left or right: half of the screen\nSwipe diagonally: quarter of the screen\nSwipe up, or pinch out: maximize\n"
        L"Swipe down: minimize\nPinch in: close\nSame swipe again: back to its original size\n\n"
        L"ON AN APP'S TASKBAR ICON\nSwipe up: open it\nSwipe down: minimize it\nSwipe left or right: flip through its windows\n"
        L"Swipe up and sideways: open on that half of the screen\nPinch out: open maximized\nPinch in (a big pinch): close\n\n"
        L"ON EMPTY TASKBAR SPACE\nSwipe down: show the desktop\nSwipe up: bring the windows back\nSwipe left or right: switch virtual desktop\n\n"
        L"Lift your fingers to apply. To cancel, slide back to where you started or press Esc.\n\n"
        L"There is also a control pad: hold Ctrl and use one finger. See the icon near the clock.";
    if (!Touchpad::present()) t += L"\n\nNo Precision Touchpad was found on this computer, so gestures won't work here. You can still play the demo from the icon near the clock.";
    MessageBoxW(nullptr, t.c_str(), kName, MB_OK | MB_ICONINFORMATION | MB_SETFOREGROUND);
}
static void trayMenu() {
    HMENU m = CreatePopupMenu(), g = CreatePopupMenu(), y = CreatePopupMenu();
    auto tick = [](bool b) { return (UINT)(b ? MF_CHECKED : MF_UNCHECKED); };
    AppendMenuW(g, tick(g_gap == 0), ID_GAP0, L"None"); AppendMenuW(g, tick(g_gap == 1), ID_GAP1, L"Small"); AppendMenuW(g, tick(g_gap == 2), ID_GAP2, L"Large");
    AppendMenuW(y, tick(g_padKey == 3), ID_KEY3, L"Left or Right Ctrl"); AppendMenuW(y, tick(g_padKey == 1), ID_KEY1, L"Right Ctrl only"); AppendMenuW(y, tick(g_padKey == 2), ID_KEY2, L"Right Alt"); AppendMenuW(y, tick(g_padKey == 0), ID_KEY0, L"Off");
    AppendMenuW(m, tick(g_enabled), ID_ON, L"Gestures on");
    AppendMenuW(m, MF_POPUP, (UINT_PTR)g, L"Space between windows");
    AppendMenuW(m, MF_POPUP, (UINT_PTR)y, L"Control pad key");
    AppendMenuW(m, tick(startsWithWindows()), ID_BOOT, L"Start with Windows");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, 0, ID_DEMO, L"Play demo"); AppendMenuW(m, 0, ID_HELP, L"Show window gestures"); AppendMenuW(m, 0, ID_PADHELP, L"Show control pad gestures");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr); AppendMenuW(m, 0, ID_QUIT, L"Quit");
    POINT p; GetCursorPos(&p); SetForegroundWindow(g_msg);
    const int c = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, p.x, p.y, 0, g_msg, nullptr);
    DestroyMenu(m);
    if (c == ID_ON) g_enabled = !g_enabled;
    else if (c >= ID_GAP0 && c <= ID_GAP2) writeSetting(L"Gap", g_gap = c - ID_GAP0);
    else if (c >= ID_KEY0 && c <= ID_KEY3) writeSetting(L"PadKey", g_padKey = c - ID_KEY0);
    else if (c == ID_PADHELP) MessageBoxW(nullptr, kPadHelp, kName, MB_OK | MB_ICONINFORMATION | MB_SETFOREGROUND);
    else if (c == ID_BOOT) setStartWithWindows(!startsWithWindows());
    else if (c == ID_DEMO) startDemo();
    else if (c == ID_HELP) showHelp();
    else if (c == ID_QUIT) DestroyWindow(g_msg);
}

static LRESULT CALLBACK proc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == g_taskbarCreated && m) { addTray(); return 0; }
    switch (m) {
        case WM_INPUT: { static std::vector<Contact> c; if (!g_demo && g_pad.input((HRAWINPUT)l, c)) onTouch(c); break; }
        case WM_HOTKEY: if (w == HK_ESC && g_rec.active()) { g_rec.abort(); endGesture(false); } return 0;
        case WM_TIMER:
            if (w == T_SCROLL) unblockScroll();
            if (w == T_PADHIDE || w == T_PADHOOK) onPadTimer(w);
            if (w == T_DEMO) demoStep();
            if (w == T_FRONT || w == T_SETTLE || w == T_ORDER) onTaskbarTimer(w);
            if (w == T_DENIED) {
                KillTimer(h, T_DENIED);
                if (g_mover.denied.exchange(false) && !g_warned) { g_warned = true; balloon(L"Windows doesn't let normal apps move a window that runs as administrator. To allow it, run TapDeck as administrator too."); }
            }
            return 0;
        case WM_TRAY: if (LOWORD(l) == WM_RBUTTONUP || LOWORD(l) == WM_LBUTTONUP) trayMenu(); return 0;
        case WM_SHOWHELP: showHelp(); return 0;
        case WM_SCOUT: onScout(); return 0;
        case WM_LEVEL: onLevel((int)w, (int)l); return 0;
        case WM_DESTROY: { unblockScroll(); auto n = tray(); Shell_NotifyIconW(NIM_DELETE, &n); PostQuitMessage(0); return 0; }
    }
    return DefWindowProcW(h, m, w, l);
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, LPWSTR args, int) {
    CreateMutexW(nullptr, FALSE, L"TapDeck.SingleInstance");
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        if (HWND o = FindWindowW(L"TapDeckMain", nullptr)) { AllowSetForegroundWindow(ASFW_ANY); PostMessageW(o, WM_SHOWHELP, 0, 0); }
        return 0;
    }
    g_gap = std::min<DWORD>(readSetting(L"Gap", 1), 2);
    g_padKey = std::min<DWORD>(readSetting(L"PadKey", 3), 3);
    g_icon = (HICON)LoadImageW(inst, MAKEINTRESOURCEW(1), IMAGE_ICON, 0, 0, LR_DEFAULTSIZE);
    g_taskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
    WNDCLASSW wc{}; wc.lpfnWndProc = proc; wc.hInstance = inst; wc.lpszClassName = L"TapDeckMain"; wc.hIcon = g_icon;
    RegisterClassW(&wc);
    g_msg = CreateWindowW(wc.lpszClassName, kName, WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, inst, nullptr);
    if (!g_msg || !g_overlay.start() || !g_mover.start() || !g_scout.start(g_msg, WM_SCOUT) || !g_controls.start(g_msg, WM_LEVEL)) { MessageBoxW(nullptr, L"TapDeck couldn't start.", kName, MB_ICONERROR); return 1; }
    Touchpad::listen(g_msg);
    addTray();
#ifdef TAPDECK_TEST_WINDOW
    if (wcsstr(args, L"--titlebar")) { startTitlebarRun(); return 0; }
    if (wcsstr(args, L"--pad")) startPadRun(); else
    if (wcsstr(args, L"--taskbar")) startTaskbarRun(); else
#endif
    if (wcsstr(args, L"--demo")) startDemo();
    else if (!readSetting(L"Welcomed", 0)) { writeSetting(L"Welcomed", 1); PostMessageW(g_msg, WM_SHOWHELP, 0, 0); }
    MSG m;
    while (GetMessageW(&m, nullptr, 0, 0) > 0) { TranslateMessage(&m); DispatchMessageW(&m); }
    g_controls.stop(); g_scout.stop(); g_mover.stop(); g_overlay.stop();
    return 0;
}
