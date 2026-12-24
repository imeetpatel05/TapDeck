// The control pad: hold one key and the touchpad gets sliders, buttons and shapes.
// Part of main.cpp (it shares its state); the finger logic itself is in padlogic.h.
#pragma once

static PadTracker g_track;
static int g_padKey = 3;                        // 0 off, 1 Right Ctrl, 2 Right Alt, 3 either Ctrl
static bool g_padLeft = false;                  // held with Left Ctrl, which has everyday uses we must not break
static HHOOK g_padHook;
static bool g_padDown = false, g_padEmpty = true, g_padBrowser = false;
static double g_padBase = -1;                   // slider value where the finger started, once known
static int g_padSteps = 0;
#ifdef TAPDECK_TEST_WINDOW
static bool g_testBrowser = false;
#endif

static bool padKeyHeld() {                      // looked at only when a finger lands; TapDeck never listens to typing
    auto down = [](int k) { return GetAsyncKeyState(k) < 0; };
    g_padLeft = false;
    if (g_padKey == 2) return down(VK_RMENU);
    if (!g_padKey || down(VK_RMENU)) return false;              // AltGr also reports Left Ctrl
    if (down(VK_RCONTROL)) return true;
    return g_padKey == 3 && !down(VK_LSHIFT) && !down(VK_LMENU) && down(VK_LCONTROL) && !down(VK_LBUTTON) && (g_padLeft = true);
}

// Presses a shortcut as if nothing else were held, then puts the held keys back.
static void press(std::initializer_list<int> keys, int times = 1) {
    auto wide = [](int k) { return k == VK_RCONTROL || k == VK_RMENU || k == VK_LWIN || k == VK_RWIN || (k >= VK_PRIOR && k <= VK_DOWN); };
    std::vector<INPUT> in; std::vector<int> held;
    auto add = [&](int k, bool up) {
        INPUT i{}; i.type = INPUT_KEYBOARD; i.ki.wVk = (WORD)k; i.ki.wScan = (WORD)MapVirtualKeyW(k, MAPVK_VK_TO_VSC);
        i.ki.dwFlags = (up ? KEYEVENTF_KEYUP : 0) | (wide(k) ? KEYEVENTF_EXTENDEDKEY : 0); in.push_back(i);
    };
    for (int k : {VK_LCONTROL, VK_RCONTROL, VK_LMENU, VK_RMENU, VK_LSHIFT, VK_RSHIFT, VK_LWIN, VK_RWIN}) if (GetAsyncKeyState(k) < 0) held.push_back(k);
    for (int k : {VK_LCONTROL, VK_RCONTROL}) if (std::find(held.begin(), held.end(), k) == held.end()) add(k, true);   // harmless if it wasn't down
    for (int k : held) add(k, true);
    for (int n = 0; n < times; n++) {
        for (int k : keys) add(k, false);
        for (auto k = keys.end(); k != keys.begin();) add(*--k, true);
    }
    for (int k : held) add(k, false);
    SendInput((UINT)in.size(), in.data(), sizeof(INPUT));       // sent as one block, so nothing can get in between
}

static bool browserInFront() {
#ifdef TAPDECK_TEST_WINDOW
    return g_testBrowser;
#else
    DWORD pid = 0; GetWindowThreadProcessId(GetForegroundWindow(), &pid);
    HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!p) return false;
    wchar_t b[1024]; DWORD n = 1024; const bool ok = QueryFullProcessImageNameW(p, 0, b, &n); CloseHandle(p);
    const wchar_t* f = ok ? wcsrchr(b, L'\\') : nullptr;
    for (const wchar_t* e : {L"chrome.exe", L"msedge.exe", L"brave.exe"}) if (f && !lstrcmpiW(f + 1, e)) return true;
    return false;
#endif
}

static bool g_padSketch = false;                // Left Ctrl, cursor free: the line is on screen because it curves
static bool g_padTap = false, g_padZooming = false;     // how the last Left Ctrl touch ended
// Left Ctrl in the middle, outside a browser: the cursor stays free, and only a circle does anything.
static bool padFree() { return g_padLeft && !g_padBrowser && (g_track.mode == PadMode::Middle || g_track.mode == PadMode::Pinch); }

// While the pad is in use the cursor stays put and touches don't click or scroll.
static LRESULT CALLBACK padHookProc(int code, WPARAM w, LPARAM l) {
    static bool eaten[3] = {};
    if (code != HC_ACTION || (((MSLLHOOKSTRUCT*)l)->flags & LLMHF_INJECTED)) return CallNextHookEx(nullptr, code, w, l);
    // Left Ctrl: selecting files with Ctrl+click, opening links with Ctrl+click and zooming with Ctrl+scroll keep working.
    if (g_padLeft) {
        if (w == WM_MOUSEMOVE && (!g_padDown || padFree())) return CallNextHookEx(nullptr, code, w, l);
        const bool wheel = w == WM_MOUSEWHEEL || w == WM_MOUSEHWHEEL;
        if (wheel && g_track.mode == PadMode::Pinch && g_track.ratio > .92 && g_track.ratio < 1.08) return CallNextHookEx(nullptr, code, w, l);
        if (wheel && !g_padDown && g_padZooming) return CallNextHookEx(nullptr, code, w, l);
        if (!wheel && w != WM_MOUSEMOVE && (padFree() || g_padTap)) return CallNextHookEx(nullptr, code, w, l);
    }
    int b = -1; bool up = false;
    switch (w) {
        case WM_MOUSEMOVE: if (g_padDown) return 1; break;
        case WM_MOUSEWHEEL: case WM_MOUSEHWHEEL: return 1;
        case WM_LBUTTONDOWN: b = 0; break;
        case WM_RBUTTONDOWN: b = 1; break;
        case WM_MBUTTONDOWN: b = 2; break;
        case WM_LBUTTONUP: b = 0; up = true; break;
        case WM_RBUTTONUP: b = 1; up = true; break;
        case WM_MBUTTONUP: b = 2; up = true; break;
    }
    if (b >= 0 && !up) { eaten[b] = true; return 1; }
    if (b >= 0 && eaten[b]) { eaten[b] = false; return 1; }     // a release whose press got through is let through too
    return CallNextHookEx(nullptr, code, w, l);
}

struct PadAction { int icon; const wchar_t* label; };
static PadAction padAction(Shape s) {
    if (!g_padBrowser) return s == Shape::Circle ? PadAction{0xE7C4, L"Task View"} : PadAction{0, nullptr};
    switch (s) {
        case Shape::Left: return {0xE76B, L"Previous tab"};
        case Shape::Right: return {0xE76C, L"Next tab"};
        case Shape::Up: return {0xE710, L"New tab"};
        case Shape::UpLeft: return {0xE7A7, L"Reopen closed tab"};
        case Shape::UpRight: return {0xE721, L"Search tabs"};
        case Shape::Circle: return {0xE72C, L"Reload page"};
        case Shape::PinchIn: return {0xE711, L"Close tab"};
        default: return {0, nullptr};
    }
}
static void padRun(Shape s) {
    if (!g_padBrowser) { if (s == Shape::Circle) press({VK_LWIN, VK_TAB}); return; }
    switch (s) {
        case Shape::Left: press({VK_LCONTROL, VK_PRIOR}); break;
        case Shape::Right: press({VK_LCONTROL, VK_NEXT}); break;
        case Shape::Up: press({VK_LCONTROL, 'T'}); break;
        case Shape::UpLeft: press({VK_LCONTROL, VK_LSHIFT, 'T'}); break;
        case Shape::UpRight: press({VK_LCONTROL, VK_LSHIFT, 'A'}); break;
        case Shape::Circle: press({VK_F5}); break;
        case Shape::PinchIn: press({VK_LCONTROL, 'W'}); break;
        default: break;
    }
}
static void padButton(int i) {
    switch (i) {
        case 0:
#ifndef TAPDECK_TEST_WINDOW
            ShellExecuteW(nullptr, L"open", L"notepad.exe", nullptr, nullptr, SW_SHOWNORMAL);
#endif
            break;
        case 1: press({VK_LWIN, VK_LSHIFT, 'S'}); break;
        case 2: press({VK_LWIN, 'D'}); break;
        case 3: press({VK_MEDIA_PLAY_PAUSE}); break;
        case 4: g_controls.toggleMute(); break;
    }
}

static void padToast(int icon, const wchar_t* label) {
    PadView& v = g_state.pad; v.kind = PadView::Toast; v.icon = (wchar_t)icon; v.dim = false; lstrcpynW(v.label, label, 48);
}

static void padShow() {     // bring what's on screen in line with the finger
    PadView& v = g_state.pad;
    if (padFree()) {        // moving the cursor to pick files shows nothing; starting a circle does
        if (g_track.mode != PadMode::Middle) return;
        if (!g_padSketch && !(g_track.bend > 75 && g_track.travel > 5 && GetAsyncKeyState(VK_LBUTTON) >= 0)) return;
        g_padSketch = true;
    }
    if (g_padLeft && (g_track.mode != PadMode::Pinch && g_track.travel < 2.5)) return;   // a brush during Ctrl+C shows and does nothing
    if (g_padLeft && g_track.mode == PadMode::Pinch && g_track.ratio > .92) return;
    switch (g_track.mode) {
        case PadMode::Volume: case PadMode::Brightness: {
            const int which = g_track.mode == PadMode::Brightness;
            if (g_padBase < 0) break;                           // still asking for the current value
            v.kind = PadView::Level; v.icon = which ? 0xE706 : 0xE767; v.active = true;
            double x = g_padBase + g_track.slide;
            if (x > 1) { g_padBase -= x - 1; x = 1; }           // turning round at the end responds at once
            if (x < 0) { g_padBase -= x; x = 0; }
            if (which && x < .02) x = .02;                      // never a completely black screen
            x = std::lround(x * 100) / 100.0;
            if (x != v.level && g_track.slide != 0) g_controls.set(which, x);
            v.level = x;
            break;
        }
        case PadMode::Seek:
            v.active = true;
            if (const int d = g_track.steps - g_padSteps) {
                g_padSteps = g_track.steps;
                press({d > 0 ? VK_RIGHT : VK_LEFT}, std::abs(d));
                padToast(d > 0 ? 0xEB9D : 0xEB9E, d > 0 ? L"Forward" : L"Back");
            } else if (!v.label[0]) padToast(0xEB9D, L"Slide to skip");
            break;
        case PadMode::Buttons: v.active = true; v.kind = PadView::Strip; v.selected = g_track.button; break;
        case PadMode::Middle: case PadMode::Pinch: {
            const bool pinch = g_track.mode == PadMode::Pinch;
            const PadAction a = padAction(g_track.shape);
            const auto& p = g_track.path; const int n = std::min((int)p.size(), 96);
            for (int i = 0; i < n; i++) {
                const Contact& c = p[n < 2 ? 0 : i * (p.size() - 1) / (n - 1)];
                v.x[i] = (float)std::min(std::max(c.x / g_pad.width, 0.), 1.); v.y[i] = (float)std::min(std::max(c.y / g_pad.height, 0.), 1.);
            }
            v.points = !pinch && p.size() > 4 ? n : 0;
            if (a.label) padToast(a.icon, a.label);
            else { padToast(0, pinch ? L"Pinch in to close the tab" : g_padBrowser ? L"Swipe or draw a circle" : L"Draw a circle"); v.dim = true; }
            v.active = a.label || v.points || (pinch && g_padBrowser);
            break;
        }
        default: break;
    }
    g_overlay.set(g_state);
}

static void padBegin(const std::vector<Contact>& c) {
    KillTimer(g_msg, T_PADHIDE); KillTimer(g_msg, T_PADHOOK);
    unblockScroll();
    g_padDown = true; g_padTap = g_padZooming = g_padSketch = false; g_padBrowser = browserInFront(); g_padBase = -1; g_padSteps = 0;
    if (!g_padHook) g_padHook = SetWindowsHookExW(WH_MOUSE_LL, padHookProc, GetModuleHandleW(nullptr), 0);
    if (g_padKey == 2) {        // so letting go of Alt doesn't open the app's menu
        INPUT i[2]{}; i[0].type = i[1].type = INPUT_KEYBOARD; i[0].ki.wVk = i[1].ki.wVk = 0xE8; i[1].ki.dwFlags = KEYEVENTF_KEYUP;
        SendInput(2, i, sizeof *i);
    }
    POINT p; GetCursorPos(&p);
    HMONITOR mon = MonitorFromPoint(p, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{}; mi.cbSize = sizeof mi; GetMonitorInfoW(mon, &mi);
    const unsigned next = g_state.gesture + 1;
    g_state = {}; g_state.gesture = next; g_state.monitor = mi.rcMonitor; g_state.cursor = p; g_state.accent = accentColour();
    HWND on = nullptr;          // a window on this monitor that tells us its scale: the taskbar if it has one
    for (const wchar_t* n : {L"Shell_TrayWnd", L"Shell_SecondaryTrayWnd"})
        if (HWND t = FindWindowW(n, nullptr); !on && t && MonitorFromWindow(t, MONITOR_DEFAULTTONULL) == mon) on = t;
    if (!on) on = WindowFromPoint(p);
    g_state.scale = on ? scaleOf(on) : 1;
    g_track.begin(c, g_pad.width, g_pad.height);
    if (g_track.mode == PadMode::Volume) g_controls.read(0);
    if (g_track.mode == PadMode::Brightness) g_controls.read(1);
    padShow();
}

static void padEnd() {
    const PadMode m = g_track.mode; const Shape shape = g_track.shape; const int button = g_track.button;
    const bool free = padFree(), brush = g_padLeft && m != PadMode::Pinch && g_track.travel < 2.5;
    g_padTap = g_padLeft && m == PadMode::Middle && g_track.travel < 2.5; g_padZooming = g_padLeft && m == PadMode::Pinch && g_track.ratio > .92;
    g_track.end(); g_padDown = false;
    SetTimer(g_msg, T_PADHOOK, 350, nullptr);                   // a tap turns into a click slightly late: swallow that too
    PadView& v = g_state.pad; v.points = 0;
    UINT stay = 600;
    if (brush) { v.active = false; g_overlay.set(g_state); return; }        // resting or brushing during Ctrl+C
    if (free) {
        v.active = false;
        if (shape == Shape::Circle && GetAsyncKeyState(VK_LBUTTON) >= 0) { const PadAction a = padAction(shape); padToast(a.icon, a.label); v.active = true; padRun(shape); SetTimer(g_msg, T_PADHIDE, stay, nullptr); }
        g_overlay.set(g_state);
        return;
    }
    if (m == PadMode::Buttons) { padButton(button); padToast(kPadButtons[button].icon, button == 2 ? L"Show desktop" : kPadButtons[button].label); stay = 750; }
    else if (m == PadMode::Middle || m == PadMode::Pinch) { if (padAction(shape).label) padRun(shape); else v.active = false; }
    SetTimer(g_msg, T_PADHIDE, stay, nullptr);
    g_overlay.set(g_state);
}

static void onLevel(int which, int value) {
#ifdef TAPDECK_TEST_WINDOW
    if (value < 0) value = 400;     // the simulator has no speakers or brightness
#endif
    if (g_track.mode != (which ? PadMode::Brightness : PadMode::Volume) || g_padBase >= 0) return;
    if (value < 0) {
        padToast(which ? 0xE706 : 0xE767, which ? L"This screen's brightness can't be changed" : L"No sound device");
        g_state.pad.active = true; g_overlay.set(g_state);
        return;
    }
    g_padBase = value / 1000.0; g_state.pad.level = std::lround(g_padBase * 100) / 100.0;
    padShow();
}

static void onPadTimer(WPARAM t) {
    KillTimer(g_msg, t);
    if (t == T_PADHIDE) { g_state.pad.active = false; g_overlay.set(g_state); }
    if (t == T_PADHOOK && g_padHook) { UnhookWindowsHookEx(g_padHook); g_padHook = nullptr; }
}

// Every touchpad frame arrives here first.
static void onTouch(const std::vector<Contact>& c) {
    const bool landed = g_padEmpty && !c.empty(); g_padEmpty = c.empty();
    if (g_track.active()) { if (c.empty()) padEnd(); else { g_track.update(c); padShow(); } }
    else if (landed && g_enabled && padKeyHeld()) padBegin(c);
    else onFrame(c);
}

static const wchar_t* kPadHelp =
    L"Hold Ctrl (left or right), then use one finger on the touchpad. (You can choose another key from the icon near the clock.)\n\n"
    L"EDGES\nRight edge, slide up or down: volume\nLeft edge, slide up or down: screen brightness\nBottom edge, slide left or right: skip through a video\n"
    L"Top edge, slide and lift: Notes, Screenshot, Show desktop, Play/Pause, Mute\n\n"
    L"MIDDLE\nDraw a circle: Task View\n\n"
    L"MIDDLE, IN CHROME, EDGE OR BRAVE\nSwipe left or right: previous or next tab\nSwipe up: new tab\nPinch in with two fingers: close the tab\n"
    L"Swipe up-left: reopen the last closed tab\nSwipe up-right: search open tabs\nDraw a circle: reload the page\n\n"
    L"Let go of the key and it's a normal touchpad again.";
