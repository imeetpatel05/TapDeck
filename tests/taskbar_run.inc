#include <cstdio>
// Test builds only: two windows, then pretend swipes on the test desktop's taskbar.
static HWND g_tw[2]; static ULONGLONG g_tt; static int g_ti = -1;
struct TStep { bool empty; double dx, dy, spread; int frames; const char* what; };
static const TStep kT[] = {{0,0,13,20,20,"down: minimize both"},{0,0,-13,20,20,"up: open one"},{0,0,-13,20,20,"up: open other"},{0,13,0,20,20,"right: flip"},
    {0,-10,-10,20,20,"up-left: left half"},{0,0,13,20,20,"down"},{0,10,-10,20,20,"up-right from minimized"},{0,0,0,32,20,"pinch out: maximize"},{1,0,13,20,20,"empty down: desktop"},
    {1,0,-13,20,20,"empty up: back"},{1,0,-13,20,20,"empty up again: nothing"},{1,0,0,8,20,"empty pinch: nothing"},{0,0,13,20,2,"flick down"},{0,0,-13,20,2,"flick up"},{0,0,0,11,20,"small pinch: nothing"},{0,0,0,8,20,"big pinch: close one"}};
static void report(const char* w) {
    static FILE* log = fopen("Z:\\tmp\\steps.log", "w");
    fprintf(log, "%-26s", w);
    for (HWND h : g_tw) {
        if (!IsWindow(h)) { fprintf(log, " [closed]"); continue; }
        RECT r = visibleFrame(h); fprintf(log, IsIconic(h) ? " [min]" : " [%s%ld,%ld %ldx%ld%s]", IsZoomed(h) ? "MAX " : "", r.left, r.top, r.right - r.left, r.bottom - r.top, GetForegroundWindow() == h ? " front" : "");
    }
    fprintf(log, "  \"%ls\"\n", g_state.label); fflush(log);
}
static void CALLBACK taskbarTick(HWND, UINT, UINT_PTR, DWORD) {
    const int period = 1500, n = sizeof kT / sizeof *kT;
    const ULONGLONG t = GetTickCount64(); if (t < g_tt) return;
    const int i = (int)((t - g_tt) / period), ms = (int)((t - g_tt) % period);
    static int f, done = -1; static POINT p;
    if (i != g_ti) { g_ti = i; f = 0; if (i >= n) { PostQuitMessage(0); return; } }
    HWND bar = FindWindowW(L"Shell_TrayWnd", nullptr); RECT r;
    if (!f) {
        if (kT[i].empty) { GetWindowRect(bar, &r); p = {r.right - 300, (r.top + r.bottom) / 2}; }
        else { GetWindowRect(bar, &r); p = {r.left + 110, (r.top + r.bottom) / 2}; }
    }
    const TStep& k = kT[i];
    if (f <= k.frames) {
        const double e = (double)f / k.frames, s = 20 + (k.spread - 20) * e, x = 50 + k.dx * e, y = 30 + k.dy * e; f++;
        onFrame({{1, x - s / 2, y}, {2, x + s / 2, y}}, &p);
    } else if (ms > (k.frames < 5 ? 0 : 700) && done != i) { done = i; onFrame({}); }
    static int told = -1; if (ms > 1350 && told != i) { told = i; report(k.what); }
}
static void startTaskbarRun() {
    WNDCLASSW wc{}; wc.lpfnWndProc = DefWindowProcW; wc.hInstance = GetModuleHandleW(nullptr); wc.lpszClassName = L"TW"; wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1); RegisterClassW(&wc);
    for (int i = 0; i < 2; i++) g_tw[i] = CreateWindowW(L"TW", i ? L"Two - TapDeck demo" : L"One - TapDeck demo", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 150 + 420 * i, 120 + 90 * i, 500, 340, nullptr, nullptr, wc.hInstance, nullptr);
    g_tt = GetTickCount64() + 500; report("start");
    SetTimer(nullptr, 0, 10, taskbarTick);
}
