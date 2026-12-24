// Test builds only: is the right part of different kinds of window treated as its title bar?
static LRESULT CALLBACK plainProc(HWND h, UINT m, WPARAM w, LPARAM l) { return DefWindowProcW(h, m, w, l); }
static LRESULT CALLBACK ownFrameProc(HWND h, UINT m, WPARAM w, LPARAM l) {      // draws its own title bar, like Chrome
    if (m == WM_NCCALCSIZE) return 0;
    if (m == WM_NCHITTEST) return HTCLIENT;
    return DefWindowProcW(h, m, w, l);
}
static LRESULT CALLBACK terminalProc(HWND h, UINT m, WPARAM w, LPARAM l) {      // like Windows Terminal: "title bar" everywhere
    if (m == WM_NCCALCSIZE) return 0;
    if (m == WM_NCHITTEST) return HTCAPTION;
    return DefWindowProcW(h, m, w, l);
}
static void startTitlebarRun() {
    FILE* o = fopen("Z:\\tmp\\titlebar.log", "w"); int bad = 0;
    auto make = [](const wchar_t* n, WNDPROC f) {
        WNDCLASSW wc{}; wc.lpfnWndProc = f; wc.hInstance = GetModuleHandleW(nullptr); wc.lpszClassName = n; RegisterClassW(&wc);
        return CreateWindowW(n, n, WS_OVERLAPPEDWINDOW | WS_VISIBLE, 200, 150, 700, 450, nullptr, nullptr, wc.hInstance, nullptr);
    };
    auto check = [&](const char* what, HWND h, int y, bool want) {
        for (MSG m; PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE);) DispatchMessageW(&m);
        const RECT f = visibleFrame(h); const bool got = titlebarAt({f.left + 250, f.top + y}) == h; bad += got != want;
        fprintf(o, "%s %-42s title bar: %s\n", got == want ? "ok  " : "FAIL", what, got ? "yes" : "no");
    };
    HWND h = make(L"Plain", plainProc);
    check("ordinary window, title", h, 12, true); check("ordinary window, first line of text", h, 34, false); check("ordinary window, middle", h, 200, false); DestroyWindow(h);
    h = make(L"OwnFrame", ownFrameProc);
    check("own title bar (Chrome), tab strip", h, 20, true); check("own title bar (Chrome), page", h, 90, false); DestroyWindow(h);
    h = make(L"Terminal", terminalProc); WNDCLASSW wc{}; wc.lpfnWndProc = plainProc; wc.hInstance = GetModuleHandleW(nullptr); wc.lpszClassName = L"Text"; RegisterClassW(&wc);
    CreateWindowW(L"Text", L"", WS_CHILD | WS_VISIBLE, 0, 40, 700, 410, h, nullptr, wc.hInstance, nullptr);
    check("Windows Terminal, title", h, 20, true); check("Windows Terminal, first line of text", h, 46, false);
    check("Windows Terminal, middle of text", h, 200, false); check("Windows Terminal, bottom", h, 420, false); DestroyWindow(h);
    fprintf(o, bad ? "FAILED\n" : "all passed\n"); fclose(o);
}
