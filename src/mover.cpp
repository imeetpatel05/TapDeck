#include "mover.h"
#include <dwmapi.h>

RECT visibleFrame(HWND h) {
    RECT r{};
    if (FAILED(DwmGetWindowAttribute(h, DWMWA_EXTENDED_FRAME_BOUNDS, &r, sizeof r)) || r.right <= r.left) GetWindowRect(h, &r);
    return r;
}

static void transitions(HWND h, bool enabled) {     // stop Windows' own animation playing over ours
    BOOL off = !enabled;
    DwmSetWindowAttribute(h, DWMWA_TRANSITIONS_FORCEDISABLED, &off, sizeof off);
}

// Window placements are stored relative to the work area, not the screen.
static RECT toPlacement(HWND h, RECT r) {
    if (GetWindowLongPtrW(h, GWL_EXSTYLE) & WS_EX_TOOLWINDOW) return r;
    MONITORINFO mi{}; mi.cbSize = sizeof mi;
    GetMonitorInfoW(MonitorFromRect(&r, MONITOR_DEFAULTTONEAREST), &mi);
    OffsetRect(&r, mi.rcMonitor.left - mi.rcWork.left, mi.rcMonitor.top - mi.rcWork.top);
    return r;
}

bool Mover::begin(Item& it) {
    HWND h = it.m.hwnd;
    if (!IsWindow(h) || IsHungAppWindow(h)) return false;
    const RECT seen = visibleFrame(h);
    transitions(h, false);
    if (IsZoomed(h)) {      // un-maximize in place, so the glide starts from what you see
        WINDOWPLACEMENT p{}; p.length = sizeof p;
        GetWindowPlacement(h, &p);
        p.showCmd = SW_SHOWNOACTIVATE; p.flags = 0; p.rcNormalPosition = toPlacement(h, seen);
        SetWindowPlacement(h, &p);
        DwmFlush();
    }
    RECT outer{}; GetWindowRect(h, &outer);
    const RECT inner = visibleFrame(h);
    it.margin = {inner.left - outer.left, inner.top - outer.top, outer.right - inner.right, outer.bottom - inner.bottom};
    it.sizable = GetWindowLongPtrW(h, GWL_STYLE) & WS_THICKFRAME;
    if (!it.sizable) {      // fixed-size dialog: centre it in the area instead of stretching it
        RECT& t = it.m.target; const int w = inner.right - inner.left, hh = inner.bottom - inner.top;
        t.left += (t.right - t.left - w) / 2; t.top += (t.bottom - t.top - hh) / 2; t.right = t.left + w; t.bottom = t.top + hh;
        it.m.maximize = false;
    }
    it.s.tune(.32, .88);
    it.s.snap(inner.left, inner.top, inner.right, inner.bottom);
    it.s.aim(it.m.target.left, it.m.target.top, it.m.target.right, it.m.target.bottom);
    return true;
}

bool Mover::advance(Item& it, double dt) {
    HWND h = it.m.hwnd;
    if (!IsWindow(h) || IsIconic(h)) return false;
    it.s.step(dt);
    const bool done = it.s.settled(.6);
    if (done) it.s.snap(it.m.target.left, it.m.target.top, it.m.target.right, it.m.target.bottom);
    long l = std::lround(it.s.l.x), t = std::lround(it.s.t.x), r = std::lround(it.s.r.x), b = std::lround(it.s.b.x);
    UINT f = SWP_NOACTIVATE | SWP_NOOWNERZORDER | (it.first ? 0 : SWP_NOZORDER);
    if (it.moveOnly) { r = l + it.m.target.right - it.m.target.left; b = t + it.m.target.bottom - it.m.target.top; }
    const RECT& g = it.margin;
    const double t0 = nowSeconds();
    if (!SetWindowPos(h, HWND_TOP, l - g.left, t - g.top, r - l + g.left + g.right, b - t + g.top + g.bottom, f)) {
        if (GetLastError() == ERROR_ACCESS_DENIED) denied = true;
        return false;
    }
    // Some apps redraw slowly while being resized. For those, take the final size at once and
    // glide only the position, which Windows does on the GPU and always keeps smooth.
    if (!it.moveOnly && ++it.frames <= 3) {
        it.slowest = std::max(it.slowest, nowSeconds() - t0);
        if (it.frames == 3 && it.slowest > .020) it.moveOnly = true;
    }
    it.first = false;
    return !done;
}

void Mover::finish(Item& it) {
    HWND h = it.m.hwnd;
    if (!IsWindow(h)) return;
    if (!IsIconic(h) && it.m.maximize) {
        ShowWindow(h, SW_SHOWMAXIMIZED);
        WINDOWPLACEMENT p{}; p.length = sizeof p;
        if (GetWindowPlacement(h, &p)) { p.rcNormalPosition = toPlacement(h, it.m.restore); p.showCmd = SW_SHOWMAXIMIZED; SetWindowPlacement(h, &p); }
    } else if (!IsIconic(h)) {      // app refused to get that small: keep it on screen
        RECT v = visibleFrame(h), o{}; GetWindowRect(h, &o);
        MONITORINFO mi{}; mi.cbSize = sizeof mi;
        GetMonitorInfoW(MonitorFromRect(&it.m.target, MONITOR_DEFAULTTONEAREST), &mi);
        const long dx = std::min(0L, (long)(mi.rcWork.right - v.right)), dy = std::min(0L, (long)(mi.rcWork.bottom - v.bottom));
        const bool grew = v.right > it.m.target.right + 2 || v.bottom > it.m.target.bottom + 2;
        if (grew && (dx || dy)) SetWindowPos(h, nullptr, o.left + dx, o.top + dy, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    }
    transitions(h, true);
}

void Mover::run() {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL);
    std::vector<Item> items;
    double last = nowSeconds();
    while (!quit_) {
        std::vector<Move> fresh;
        { std::lock_guard<std::mutex> l(lock_); fresh.swap(inbox_); }
        for (auto& m : fresh) {
            Item* old = nullptr;
            for (auto& i : items) if (i.m.hwnd == m.hwnd) old = &i;
            if (old && old->sizable) {              // redirect mid-flight and keep the momentum
                old->m = m; old->moveOnly = false; old->frames = 0;
                old->s.aim(m.target.left, m.target.top, m.target.right, m.target.bottom);
            } else if (!old) { Item it; it.m = m; if (begin(it)) items.push_back(it); }
        }
        { std::lock_guard<std::mutex> l(lock_); live_.clear(); for (auto& i : items) live_.push_back(i.m.hwnd); for (auto& i : inbox_) live_.push_back(i.hwnd); }
        if (items.empty()) { WaitForSingleObject(wake_, INFINITE); last = nowSeconds(); continue; }
        const double flush = nowSeconds();
        if (FAILED(DwmFlush()) || nowSeconds() - flush < .0005) Sleep(4);   // wait for the next screen refresh
        const double now = nowSeconds(), dt = std::min(std::max(now - last, .001), .05);
        last = now;
        for (size_t i = 0; i < items.size();)
            if (advance(items[i], dt)) i++;
            else { finish(items[i]); items.erase(items.begin() + i); }
    }
    for (auto& i : items) finish(i);
}

bool Mover::start() {
    wake_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    thread_ = CreateThread(nullptr, 0, entry, this, 0, nullptr);
    return thread_ != nullptr;
}
void Mover::stop() { quit_ = true; SetEvent(wake_); WaitForSingleObject(thread_, 1500); }
void Mover::glide(const Move& m) { { std::lock_guard<std::mutex> l(lock_); inbox_.push_back(m); live_.push_back(m.hwnd); } SetEvent(wake_); }
bool Mover::busy(HWND h) { std::lock_guard<std::mutex> l(lock_); return std::find(live_.begin(), live_.end(), h) != live_.end(); }
