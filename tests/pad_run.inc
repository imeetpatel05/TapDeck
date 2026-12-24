// Test builds only: pretend touches on the control pad, and a window that records the shortcuts it receives.
static FILE* g_pl; static HWND g_pw; static std::string g_got;
static LRESULT CALLBACK padWndProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_KEYDOWN || m == WM_SYSKEYDOWN) {
        if (w != VK_CONTROL && w != VK_SHIFT && w != VK_MENU && w != VK_LWIN) {
            char b[64]; sprintf(b, " %s%s%s%s0x%02X", GetKeyState(VK_CONTROL) < 0 ? "Ctrl+" : "", GetKeyState(VK_SHIFT) < 0 ? "Shift+" : "",
                                GetKeyState(VK_MENU) < 0 ? "Alt+" : "", GetKeyState(VK_LWIN) < 0 ? "Win+" : "", (unsigned)w);
            g_got += b;
        }
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}
struct PStep { const char* what; bool browser; int kind; double x0, y0, x1, y1; };   // kind 0 line, 1 circle, 2 pinch
static const PStep kP[] = {
    {"volume up", 0, 0, 102, 45, 102, 25}, {"brightness down", 0, 0, 3, 25, 3, 40}, {"seek forward 3", 0, 0, 40, 62, 62, 62}, {"seek back 2", 0, 0, 60, 62, 45, 62},
    {"button: screenshot", 0, 0, 95, 3, 31, 3}, {"button: play", 0, 0, 10, 3, 73, 3}, {"circle", 0, 1, 52, 33, 13, 0}, {"swipe, no browser", 0, 0, 40, 33, 62, 33},
    {"next tab", 1, 0, 40, 33, 62, 33}, {"previous tab", 1, 0, 62, 33, 40, 33}, {"new tab", 1, 0, 52, 44, 52, 22}, {"swipe down", 1, 0, 52, 22, 52, 44},
    {"reopen", 1, 0, 60, 44, 44, 28}, {"search tabs", 1, 0, 44, 44, 60, 28}, {"reload", 1, 1, 52, 33, 13, 0}, {"pinch: close tab", 1, 2, 52, 33, 34, 12},
    {"small pinch", 1, 2, 52, 33, 34, 27}, {"tap", 1, 0, 52, 33, 52, 33}, {"key not held", 1, 0, 40, 33, 62, 33},
    {"L volume up", 0, 0, 102, 45, 102, 25}, {"L next tab", 1, 0, 40, 33, 62, 33}, {"L close tab", 1, 2, 52, 33, 34, 12}, {"L circle", 0, 1, 52, 33, 13, 0},
    {"L tap (Ctrl+click)", 1, 0, 52, 33, 52.5, 33}, {"L scroll (zoom)", 1, 2, 52, 33, 34, 33}, {"L move, no browser", 0, 0, 40, 33, 62, 33}, {"L brush top edge", 0, 0, 40, 3, 40.8, 3}, {"L slide top edge", 0, 0, 95, 3, 31, 3}};
static void holdKey(bool down, bool left = false) {
    INPUT i{}; i.type = INPUT_KEYBOARD; i.ki.wVk = left ? VK_LCONTROL : VK_RCONTROL; i.ki.wScan = 0x1D; i.ki.dwFlags = (left ? 0 : KEYEVENTF_EXTENDEDKEY) | (down ? 0 : KEYEVENTF_KEYUP);
    SendInput(1, &i, sizeof i);
}
static int g_padPassed; static bool g_padDrawn;
static int probe(WPARAM w) { MSLLHOOKSTRUCT m{}; return padHookProc(HC_ACTION, w, (LPARAM)&m) == 0; }     // would Windows see this mouse event?
static void CALLBACK padTick(HWND, UINT, UINT_PTR, DWORD) {
    static ULONGLONG t0 = GetTickCount64() + 1200; const ULONGLONG t = GetTickCount64(); if (t < t0) return;
    const int period = 1500, n = sizeof kP / sizeof *kP, i = (int)((t - t0) / period), ms = (int)((t - t0) % period);
    static int cur = -1, lifted = -1;
    if (i != cur) {
        if (cur >= 0) {
            fprintf(g_pl, "%-20s keys:%-34s level %.2f  normal mouse allowed %d  hook left on %d  \"%ls\"\n", kP[cur].what, g_got.empty() ? " -" : g_got.c_str(),
                    g_state.pad.level, g_padPassed, g_padHook != nullptr, g_state.pad.label);
            if (kP[cur].what[0] == 'L') fprintf(g_pl, "      line shown while drawing: %s\n", g_padDrawn ? "yes" : "no");
            g_padDrawn = false; fflush(g_pl);
        }
        cur = i; g_got.clear();
        if (i >= n) { holdKey(false); holdKey(false, true); PostQuitMessage(0); return; }
        SetForegroundWindow(g_pw); SetFocus(g_pw); g_testBrowser = kP[i].browser; { const bool left = kP[i].what[0] == 'L'; holdKey(!left && strcmp(kP[i].what, "key not held"), false); holdKey(left, true); } g_padPassed = 0; g_state.pad.label[0] = 0;
    }
    const PStep& k = kP[i]; const double u = std::min(1.0, ms / 550.0), e = u * u * (3 - 2 * u);
    if (ms < 750) {
        if (k.kind == 1) { const double a = -1.57 + 6.28 * e; onTouch({{1, k.x0 + k.x1 * std::cos(a), k.y0 + k.x1 * std::sin(a)}}); }
        else if (k.kind == 2) { const double s = k.x1 + (k.y1 - k.x1) * e; onTouch({{1, k.x0 - s / 2, k.y0}, {2, k.x0 + s / 2, k.y0}}); }
        else onTouch({{1, k.x0 + (k.x1 - k.x0) * e, k.y0 + (k.y1 - k.y0) * e}});
        g_padDrawn |= g_state.pad.active && g_state.pad.points > 2;
        if (ms > 300 && !g_padPassed) g_padPassed = probe(k.kind == 2 ? WM_MOUSEWHEEL : WM_MOUSEMOVE);
    } else if (lifted != i) { lifted = i; onTouch({}); if (!g_padPassed && !strncmp(k.what, "L tap", 5)) g_padPassed = probe(WM_LBUTTONDOWN); }
}
static void startPadRun() {
    g_pl = fopen("Z:\\tmp\\pad.log", "w");
    WNDCLASSW wc{}; wc.lpfnWndProc = padWndProc; wc.hInstance = GetModuleHandleW(nullptr); wc.lpszClassName = L"PW"; wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1); RegisterClassW(&wc);
    g_pw = CreateWindowW(L"PW", L"Pad test", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 300, 100, 500, 300, nullptr, nullptr, wc.hInstance, nullptr);
    SetTimer(nullptr, 0, 10, padTick);
}
