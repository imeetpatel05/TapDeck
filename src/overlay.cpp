#include "overlay.h"
#include <d2d1_1.h>
#include <d3d11.h>
#include <dcomp.h>
#include <dwrite.h>
#include <dxgi1_3.h>

static D2D1_COLOR_F rgba(double r, double g, double b, double a) { return {(float)r, (float)g, (float)b, (float)a}; }
static double mix(double a, double b, double t) { return a + (b - a) * t; }
static double clamp01(double v) { return v < 0 ? 0 : v > 1 ? 1 : v; }

struct Overlay::Gpu {
    HWND hwnd = nullptr;
    int w = 0, h = 0;
    IDWriteFactory* write = nullptr;
    IDWriteTextFormat* font = nullptr;
    double fontScale = 0;
    IDWriteTextFormat* padFont[4] = {};     // icon, label, small label, number
    double padScale = 0;
    ID3D11Device* d3d = nullptr;
    IDXGIDevice1* dxgi = nullptr;
    IDXGIFactory2* factory = nullptr;
    IDXGISwapChain1* swap = nullptr;
    ID2D1Factory1* d2f = nullptr;
    ID2D1Device* d2d = nullptr;
    ID2D1DeviceContext* dc = nullptr;
    ID2D1Bitmap1* target = nullptr;
    ID2D1SolidColorBrush* brush = nullptr;
    IDCompositionDevice* comp = nullptr;
    IDCompositionTarget* compTarget = nullptr;
    IDCompositionVisual* visual = nullptr;

    void destroy() {
        if (dc) dc->SetTarget(nullptr);
        release(brush); release(target); release(dc); release(d2d); release(d2f);
        release(visual); release(compTarget); release(comp);
        release(swap); release(factory); release(dxgi); release(d3d);
        w = h = 0;
    }
    // Text centred (or, for labels, left-aligned) in a box. Returns nothing; measures with padWidth.
    bool padFonts(double k) {
        if (!write) DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory), (IUnknown**)&write);
        if (!write) return false;
        if (padScale == k && padFont[0]) return true;
        padScale = k;
        const struct { const wchar_t* name; double size; DWRITE_FONT_WEIGHT weight; } f[4] = {
            {L"Segoe MDL2 Assets", 17, DWRITE_FONT_WEIGHT_NORMAL}, {L"Segoe UI", 14, DWRITE_FONT_WEIGHT_SEMI_BOLD},
            {L"Segoe UI", 11.5, DWRITE_FONT_WEIGHT_NORMAL}, {L"Segoe UI", 14, DWRITE_FONT_WEIGHT_SEMI_BOLD}};
        for (int i = 0; i < 4; i++) {
            release(padFont[i]);
            if (FAILED(write->CreateTextFormat(f[i].name, nullptr, f[i].weight, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, (float)(f[i].size * k), L"", &padFont[i]))) return false;
            padFont[i]->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
            padFont[i]->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            padFont[i]->SetTextAlignment(i == 1 ? DWRITE_TEXT_ALIGNMENT_LEADING : DWRITE_TEXT_ALIGNMENT_CENTER);
        }
        return true;
    }
    double padWidth(const wchar_t* t, int font) {
        IDWriteTextLayout* l = nullptr; DWRITE_TEXT_METRICS m{};
        if (padFont[font] && SUCCEEDED(write->CreateTextLayout(t, (UINT32)wcslen(t), padFont[font], 2000, 100, &l))) { l->GetMetrics(&m); l->Release(); }
        return m.widthIncludingTrailingWhitespace;
    }
    void padText(const wchar_t* t, int font, double l, double tp, double r, double b, double alpha) {
        IDWriteTextLayout* x = nullptr;
        if (alpha <= .004 || !padFont[font] || FAILED(write->CreateTextLayout(t, (UINT32)wcslen(t), padFont[font], (float)std::max(1., r - l), (float)(b - tp), &x))) return;
        D2D1_COLOR_F c = rgba(1, 1, 1, alpha); brush->SetColor(&c);
        dc->DrawTextLayout(D2D1_POINT_2F{(float)l, (float)tp}, x, (ID2D1Brush*)brush, D2D1_DRAW_TEXT_OPTIONS_NONE);
        x->Release();
    }
    // Lays out one line of text; the caller releases it.
    IDWriteTextLayout* layout(const wchar_t* t, double k, double maxWidth, double& width) {
        if (!write) DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory), (IUnknown**)&write);
        if (!write) return nullptr;
        if (!font || fontScale != k) {
            release(font); fontScale = k;
            write->CreateTextFormat(L"Segoe UI", nullptr, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, (float)(13 * k), L"", &font);
            if (!font) return nullptr;
            font->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
            font->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        }
        IDWriteTextLayout* l = nullptr;
        if (FAILED(write->CreateTextLayout(t, (UINT32)wcslen(t), font, (float)maxWidth, (float)(40 * k), &l))) return nullptr;
        DWRITE_TEXT_METRICS m{}; l->GetMetrics(&m); width = m.widthIncludingTrailingWhitespace;
        return l;
    }
    bool bindTarget() {
        IDXGISurface* surface = nullptr;
        if (FAILED(swap->GetBuffer(0, __uuidof(IDXGISurface), (void**)&surface))) return false;
        D2D1_BITMAP_PROPERTIES1 p{};
        p.pixelFormat = {DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED};
        p.dpiX = p.dpiY = 96;
        p.bitmapOptions = D2D1_BITMAP_OPTIONS_TARGET | D2D1_BITMAP_OPTIONS_CANNOT_DRAW;
        HRESULT hr = dc->CreateBitmapFromDxgiSurface(surface, &p, &target);
        surface->Release();
        if (FAILED(hr)) return false;
        dc->SetTarget(target);
        return true;
    }
    bool create(int width, int height) {
        for (D3D_DRIVER_TYPE t : {D3D_DRIVER_TYPE_HARDWARE, D3D_DRIVER_TYPE_WARP})
            if (SUCCEEDED(D3D11CreateDevice(nullptr, t, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0,
                                            D3D11_SDK_VERSION, &d3d, nullptr, nullptr))) break;
        if (!d3d || FAILED(d3d->QueryInterface(__uuidof(IDXGIDevice1), (void**)&dxgi))) return false;
        dxgi->SetMaximumFrameLatency(1);
        IDXGIAdapter* adapter = nullptr;
        if (FAILED(dxgi->GetAdapter(&adapter))) return false;
        HRESULT hr = adapter->GetParent(__uuidof(IDXGIFactory2), (void**)&factory);
        adapter->Release();
        if (FAILED(hr)) return false;
        DXGI_SWAP_CHAIN_DESC1 d{};
        d.Width = width; d.Height = height;
        d.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        d.SampleDesc.Count = 1;
        d.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        d.BufferCount = 2;
        d.Scaling = DXGI_SCALING_STRETCH;
        d.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
#ifdef TAPDECK_TEST_WINDOW            // plain window instead of transparent layer (test builds only)
        hr = factory->CreateSwapChainForHwnd(d3d, hwnd, &d, nullptr, nullptr, &swap);
#else
        d.AlphaMode = DXGI_ALPHA_MODE_PREMULTIPLIED;
        hr = factory->CreateSwapChainForComposition(d3d, &d, nullptr, &swap);
#endif
        if (FAILED(hr)) return false;
        if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, __uuidof(ID2D1Factory1), nullptr, (void**)&d2f)) ||
            FAILED(d2f->CreateDevice(dxgi, &d2d)) ||
            FAILED(d2d->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, &dc)) || !bindTarget()) return false;
        D2D1_COLOR_F white = rgba(1, 1, 1, 1);
        if (FAILED(dc->CreateSolidColorBrush(&white, nullptr, &brush))) return false;
#ifndef TAPDECK_TEST_WINDOW
        if (FAILED(DCompositionCreateDevice(dxgi, __uuidof(IDCompositionDevice), (void**)&comp)) ||
            FAILED(comp->CreateTargetForHwnd(hwnd, TRUE, &compTarget)) || FAILED(comp->CreateVisual(&visual)) ||
            FAILED(visual->SetContent(swap)) || FAILED(compTarget->SetRoot(visual)) || FAILED(comp->Commit())) return false;
#endif
        w = width; h = height;
        return true;
    }
    bool prepare(int width, int height) {
        if (swap && w == width && h == height) return true;
        if (swap) {
            dc->SetTarget(nullptr); release(target);
            if (SUCCEEDED(swap->ResizeBuffers(0, width, height, DXGI_FORMAT_UNKNOWN, 0)) && bindTarget()) {
                w = width; h = height; return true;
            }
        }
        destroy();
        if (create(width, height)) return true;
        destroy();
        return false;
    }
    void fill(const D2D1_ROUNDED_RECT& r, D2D1_COLOR_F c) { brush->SetColor(&c); dc->FillRoundedRectangle(&r, (ID2D1Brush*)brush); }
    void stroke(const D2D1_ROUNDED_RECT& r, D2D1_COLOR_F c, double width) {
        brush->SetColor(&c); dc->DrawRoundedRectangle(&r, (ID2D1Brush*)brush, (float)width, nullptr);
    }
    void line(double x0, double y0, double x1, double y1, D2D1_COLOR_F c, double width) {
        brush->SetColor(&c);
        dc->DrawLine(D2D1_POINT_2F{(float)x0, (float)y0}, D2D1_POINT_2F{(float)x1, (float)y1}, (ID2D1Brush*)brush, (float)width, nullptr);
    }
};

static D2D1_ROUNDED_RECT rr(double l, double t, double r, double b, double rad) {
    if (r < l) r = l;
    if (b < t) b = t;
    rad = std::min(rad, std::min(r - l, b - t) / 2);
    return {{(float)l, (float)t, (float)r, (float)b}, (float)rad, (float)rad};
}

// Which part of the little screen in the tooltip is filled.
static void glyphFor(Action a, double& l, double& t, double& r, double& b) {
    l = 0; t = 0; r = 1; b = 1;
    switch (a) {
        case Action::Left: r = .5; break;
        case Action::Right: l = .5; break;
        case Action::TopLeft: r = .5; b = .5; break;
        case Action::TopRight: l = .5; b = .5; break;
        case Action::BottomLeft: r = .5; t = .5; break;
        case Action::BottomRight: l = .5; t = .5; break;
        case Action::Min: l = .28; r = .72; t = .84; break;
        case Action::None: l = .28; r = .72; t = .28; b = .72; break;
        default: break;
    }
}

bool Overlay::step(double dt) {
    const Action a = s_.view.action;
    const bool on = s_.active;
    const double k = s_.scale;
    const RECT &m = s_.monitor, &w = s_.window;
    double L = w.left - m.left, T = w.top - m.top, R = w.right - m.left, B = w.bottom - m.top;

    if (s_.gesture != seen_) {      // new gesture: start from the window itself
        const bool fresh = previewAlpha_.x < 0.02;
        seen_ = s_.gesture; from_ = {};
        if (fresh) preview_.snap(L, T, R, B);
        if (tipAlpha_.x < 0.02) { glyph_.snap(.28, .28, .72, .72); tipScale_.snap(.72); danger_.snap(0); leanX_.snap(0); leanY_.snap(0); }
    }
    if (s_.taskbar && s_.preview) {
        // Each action starts from its own place: the icon when opening, the window when folding away.
        if (previewAlpha_.x < .15 && !EqualRect(&from_, &w)) { from_ = w; preview_.snap(L, T, R, B); }
    }
    const bool snapping = s_.taskbar ? s_.preview : a != Action::None && a != Action::Min && a != Action::Close;
    if (snapping) {
        L = s_.target.left - m.left; T = s_.target.top - m.top; R = s_.target.right - m.left; B = s_.target.bottom - m.top;
    } else if (s_.taskbar) {        // nothing to preview: stay put and fade
        L = preview_.l.target; T = preview_.t.target; R = preview_.r.target; B = preview_.b.target;
    } else if (a == Action::Min) {  // fold down toward the taskbar
        const double cx = (m.right - m.left) / 2.0, bottom = m.bottom - m.top - 56 * k;
        L = cx - 110 * k; R = cx + 110 * k; T = bottom - 64 * k; B = bottom;
    } else if (a == Action::Close) { // shrink with the pinch
        const double q = std::max(.45, s_.view.pinch), cx = (L + R) / 2, cy = (T + B) / 2, hw = (R - L) / 2 * q, hh = (B - T) / 2 * q;
        L = cx - hw; R = cx + hw; T = cy - hh; B = cy + hh;
    }
    preview_.tune(.30, .84);
    preview_.aim(L, T, R, B);
    previewAlpha_.target = on && a != Action::None && (!s_.taskbar || s_.preview) ? 1 : 0;
    previewAlpha_.response = on ? .20 : .26; previewAlpha_.damping = 1;
    tipAlpha_.target = on && s_.view.moving ? 1 : 0; tipAlpha_.response = .18; tipAlpha_.damping = 1;
    tipScale_.target = on ? (s_.view.moving ? 1 : .72) : (s_.committed ? 1.06 : .86); tipScale_.response = .30; tipScale_.damping = .68;
    danger_.target = a == Action::Close && !s_.dim ? 1 : 0; danger_.response = .22; danger_.damping = 1;
    glyphAlpha_.target = a == Action::None || s_.dim ? .38 : 1; glyphAlpha_.response = .2; glyphAlpha_.damping = 1;
    double gl, gt, gr, gb; glyphFor(a, gl, gt, gr, gb);
    switch (s_.glyph) {
        case Glyph::Open: gl = .2; gr = .8; gt = .12; gb = .88; break;
        case Glyph::Fold: gl = .3; gr = .7; gt = .84; gb = 1; break;
        case Glyph::SlideLeft: gl = 0; gr = .3; gt = .2; gb = .8; break;
        case Glyph::SlideRight: gl = .7; gr = 1; gt = .2; gb = .8; break;
        default: break;
    }
    glyph_.tune(.28, .74); glyph_.aim(gl, gt, gr, gb);
    leanX_.target = on ? s_.view.leanX : 0; leanY_.target = on ? s_.view.leanY : 0;
    for (Spring* s : {&leanX_, &leanY_}) { s->response = .14; s->damping = 1; s->step(dt); }
    preview_.step(dt); glyph_.step(dt);
    for (Spring* s : {&previewAlpha_, &tipAlpha_, &tipScale_, &danger_, &glyphAlpha_}) s->step(dt);
    const bool pad = stepPad(dt);
    return on || pad || previewAlpha_.x > .004 || tipAlpha_.x > .004;
}

// ---------- control pad ----------
bool Overlay::stepPad(double dt) {
    const bool on = s_.pad.active, was = padAlpha_.x > .02;
    if (on) pad_ = s_.pad;
    const int kind = pad_.kind;
    padAlpha_.target = on ? 1 : 0; padAlpha_.response = on ? .16 : .24; padAlpha_.damping = 1;
    padScale_.target = on ? 1 : .92; padScale_.response = .30; padScale_.damping = .72;
    padLevel_.target = pad_.level; padLevel_.response = .13; padLevel_.damping = 1;
    padPick_.target = pad_.selected; padPick_.response = .24; padPick_.damping = .80;
    for (int i = 0; i < 3; i++) { padKind_[i].target = i == kind ? 1 : 0; padKind_[i].response = .16; padKind_[i].damping = 1; }
    trace_.target = on && pad_.points > 2 ? 1 : 0; trace_.response = .2; trace_.damping = 1;
    padW_.response = padH_.response = .28; padW_.damping = padH_.damping = .84;
    if (on && !was) {       // appearing: start in the right form instead of morphing into it
        padLevel_.snap(pad_.level); padPick_.snap(pad_.selected); padScale_.x = .86; padScale_.v = 0; padW_.x = 0;
        for (int i = 0; i < 3; i++) padKind_[i].snap(i == kind);
    }
    for (Spring* s : {&padAlpha_, &padScale_, &padLevel_, &padPick_, &padKind_[0], &padKind_[1], &padKind_[2], &trace_}) s->step(dt);
    if (padW_.x > 0) { padW_.step(dt); padH_.step(dt); }
    return on || padAlpha_.x > .004;
}

void Overlay::drawPad(Gpu& g) {
    const double a = clamp01(padAlpha_.x), k = s_.scale;
    if (a <= .004 || !g.padFonts(k)) return;
    const double cell = 92 * k;
    padW_.target = pad_.kind == PadView::Level ? 296 * k : pad_.kind == PadView::Strip ? 5 * cell + 12 * k : g.padWidth(pad_.label, 1) + (pad_.icon ? 70 : 40) * k;
    padH_.target = pad_.kind == PadView::Strip ? 74 * k : 46 * k;
    if (padW_.x <= 0) { padW_.snap(padW_.target); padH_.snap(padH_.target); }
    const double z = padScale_.x, w = padW_.x * z, h = padH_.x * z, cx = g.w / 2.0, bottom = g.h - 104 * k, cy = bottom - h / 2;
    const double l = cx - w / 2, t = cy - h / 2, r = cx + w / 2, b = cy + h / 2, rad = std::min(23 * k, h / 2);
    const double ar = GetRValue(s_.accent) / 255., ag = GetGValue(s_.accent) / 255., ab = GetBValue(s_.accent) / 255.;
    auto panel = [&](double pl, double pt, double pr, double pb, double q, double alpha) {
        for (int i = 6; i >= 1; i--) { const double e = i * 2.2 * k; g.stroke(rr(pl - e, pt - e + 3 * k, pr + e, pb + e + 3 * k, q + e), rgba(0, 0, 0, .040 * (7 - i) / 2 * alpha), 2.4 * k); }
        g.fill(rr(pl, pt, pr, pb, q), rgba(.11, .11, .125, .94 * alpha));
        g.stroke(rr(pl + .5 * k, pt + .5 * k, pr - .5 * k, pb - .5 * k, q), rgba(1, 1, 1, .13 * alpha), k);
    };
    panel(l, t, r, b, rad, a);
    D2D1_RECT_F clip = {(float)l, (float)t, (float)r, (float)b};
    g.dc->PushAxisAlignedClip(&clip, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    wchar_t icon[2] = {pad_.icon, 0};
    if (double q = a * clamp01(padKind_[PadView::Level].x); q > .004) {
        wchar_t n[8]; wsprintfW(n, L"%d", (int)std::lround(clamp01(pad_.level) * 100));
        const double x0 = cx - 148 * k + 54 * k, x1 = cx + 148 * k - 56 * k, at = x0 + (x1 - x0) * clamp01(padLevel_.x);
        g.padText(icon, 0, cx - 140 * k, t, cx - 100 * k, b, q * (pad_.dim ? .5 : 1));
        g.fill(rr(x0, cy - 3 * k, x1, cy + 3 * k, 3 * k), rgba(1, 1, 1, .20 * q));
        if (!pad_.dim && at - x0 > .5) g.fill(rr(x0, cy - 3 * k, std::max(at, x0 + 6 * k), cy + 3 * k, 3 * k), rgba(mix(ar, 1, .45), mix(ag, 1, .45), mix(ab, 1, .45), q));
        if (!pad_.dim) g.padText(n, 3, x1 + 6 * k, t, cx + 142 * k, b, q);
    }
    if (double q = a * clamp01(padKind_[PadView::Strip].x); q > .004) {
        const double x0 = cx - 2.5 * cell, px = x0 + padPick_.x * cell, in = 4 * k;
        g.fill(rr(px + in / 2, cy - 31 * k, px + cell - in / 2, cy + 31 * k, 16 * k), rgba(mix(ar, 1, .08), mix(ag, 1, .08), mix(ab, 1, .08), .95 * q));
        for (int i = 0; i < 5; i++) {
            const double lit = clamp01(1 - std::fabs(padPick_.x - i)), v = q * (.66 + .34 * lit); wchar_t c[2] = {kPadButtons[i].icon, 0};
            g.padText(c, 0, x0 + i * cell, cy - 25 * k, x0 + (i + 1) * cell, cy + 3 * k, v);
            g.padText(kPadButtons[i].label, 2, x0 + i * cell, cy + 4 * k, x0 + (i + 1) * cell, cy + 24 * k, v);
        }
    }
    if (double q = a * clamp01(padKind_[PadView::Toast].x) * (pad_.dim ? .6 : 1); q > .004) {
        const double half = padW_.target / 2;
        if (pad_.icon) g.padText(icon, 0, cx - half + 10 * k, t, cx - half + 46 * k, b, q);
        g.padText(pad_.label, 1, cx - half + (pad_.icon ? 50 : 20) * k, t, cx + half + 60 * k, b, q);
    }
    g.dc->PopAxisAlignedClip();
    if (double q = a * clamp01(trace_.x); q > .004 && pad_.points > 1) {     // the line you are drawing
        const double tw = 168 * k, th = 104 * k, tl = cx - tw / 2, tt = bottom - 46 * k - 14 * k - th, m = 10 * k;
        panel(tl, tt, tl + tw, tt + th, 16 * k, q);
        for (int i = 1; i < pad_.points; i++) {
            const double f = .35 + .65 * i / (pad_.points - 1);
            auto X = [&](int j) { return tl + m + pad_.x[j] * (tw - 2 * m); }; auto Y = [&](int j) { return tt + m + pad_.y[j] * (th - 2 * m); };
            const D2D1_COLOR_F c = rgba(mix(ar, 1, .45), mix(ag, 1, .45), mix(ab, 1, .45), f * q);
            g.line(X(i - 1), Y(i - 1), X(i), Y(i), c, 4 * k);
            g.fill(rr(X(i) - 2 * k, Y(i) - 2 * k, X(i) + 2 * k, Y(i) + 2 * k, 2 * k), c);       // round joints
        }
    }
}

static LRESULT CALLBACK overlayProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_NCHITTEST) return HTTRANSPARENT;
    if (m == WM_ERASEBKGND) return 1;
    return DefWindowProcW(h, m, w, l);
}

void Overlay::run() {
    WNDCLASSW wc{};
    wc.lpfnWndProc = overlayProc; wc.hInstance = GetModuleHandleW(nullptr); wc.lpszClassName = L"TapDeckOverlay";
    RegisterClassW(&wc);
#ifdef TAPDECK_TEST_WINDOW
    const DWORD ex = WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE;
#else
    const DWORD ex = WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TRANSPARENT | WS_EX_LAYERED | WS_EX_NOREDIRECTIONBITMAP;
#endif
    Gpu g;
    g.hwnd = CreateWindowExW(ex, wc.lpszClassName, L"", WS_POPUP, 0, 0, 1, 1, nullptr, nullptr, wc.hInstance, nullptr);
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL);
    bool shown = false; double last = 0; RECT placed{};

    while (!quit_) {
        MSG msg;
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&msg);
        { std::lock_guard<std::mutex> l(lock_); s_ = in_; }
        const double now = nowSeconds();
        const double dt = shown ? std::min(now - last, .034) : 0;
        last = now;
        const bool alive = (s_.active || s_.pad.active || shown) && step(dt);
        if (!alive) {
            if (shown) { ShowWindow(g.hwnd, SW_HIDE); shown = false; }
            MsgWaitForMultipleObjects(1, &wake_, FALSE, INFINITE, QS_ALLINPUT);
            continue;
        }
        const RECT& m = s_.monitor;
        if (!g.prepare(m.right - m.left, m.bottom - m.top)) {   // no GPU layer: gestures still work
            shown = false;
            MsgWaitForMultipleObjects(1, &wake_, FALSE, INFINITE, QS_ALLINPUT);
            continue;
        }
        const double k = s_.scale, dz = clamp01(danger_.x);
        const double ar = mix(GetRValue(s_.accent) / 255., .91, dz), ag = mix(GetGValue(s_.accent) / 255., .22, dz), ab = mix(GetBValue(s_.accent) / 255., .24, dz);
        g.dc->BeginDraw();
#ifdef TAPDECK_TEST_WINDOW
        D2D1_COLOR_F clear = rgba(.36, .42, .52, 1);
#else
        D2D1_COLOR_F clear = rgba(0, 0, 0, 0);
#endif
        g.dc->Clear(&clear);

        if (double pa = clamp01(previewAlpha_.x); pa > .004) {
            const double ox = leanX_.x * 5 * k, oy = leanY_.x * 5 * k;  // follows the fingers a little
            const double l = preview_.l.x + ox, t = preview_.t.x + oy, r = preview_.r.x + ox, b = preview_.b.x + oy, rad = 10 * k;
            for (int i = 6; i >= 1; i--) {                              // soft shadow
                const double e = i * 2.2 * k;
                g.stroke(rr(l - e, t - e + 3 * k, r + e, b + e + 3 * k, rad + e), rgba(0, 0, 0, .030 * (7 - i) / 3 * pa), 2.4 * k);
            }
            g.fill(rr(l, t, r, b, rad), rgba(mix(ar, 1, .30), mix(ag, 1, .30), mix(ab, 1, .30), .34 * pa));
            const double i = .75 * k;
            g.stroke(rr(l + i, t + i, r - i, b - i, rad - i), rgba(mix(ar, 1, .62), mix(ag, 1, .62), mix(ab, 1, .62), .85 * pa), 1.5 * k);
        }
        if (double ta = clamp01(tipAlpha_.x); ta > .004) {
            double textWidth = 0;
            IDWriteTextLayout* text = s_.taskbar && s_.label[0] ? g.layout(s_.label, k, 900 * k, textWidth) : nullptr;
            tipWidth_.response = .26; tipWidth_.damping = .86;
            tipWidth_.target = text ? textWidth + 90 * k : 76 * k;  // the pill stretches to fit its text
            if (ta < .06 || tipWidth_.x < 1) tipWidth_.snap(tipWidth_.target); else tipWidth_.step(dt);
            const double tw = tipWidth_.x, th = 56 * k, W = g.w, H = g.h;
            double cx = s_.cursor.x - m.left, cy = s_.cursor.y - m.top + 58 * k;
            if (s_.taskbar) {
                cx = (s_.anchor.left + s_.anchor.right) / 2.0 - m.left;
                cy = s_.anchor.top - m.top - 44 * k;
                if (cy - th / 2 < 12 * k) cy = s_.anchor.bottom - m.top + 44 * k;   // taskbar at the top
            }
            cx = std::min(std::max(cx, tw / 2 + 12 * k), W - tw / 2 - 12 * k);
            if (cy + th / 2 > H - 12 * k) cy -= 116 * k;
            cx += leanX_.x * 7 * k; cy += leanY_.x * 7 * k;
            const double z = tipScale_.x, x0 = cx - tw / 2 * z, y0 = cy - th / 2 * z, x1 = cx + tw / 2 * z, y1 = cy + th / 2 * z;
            for (int i = 5; i >= 1; i--) {
                const double e = i * 2 * k;
                g.stroke(rr(x0 - e, y0 - e + 2 * k, x1 + e, y1 + e + 2 * k, 14 * k + e), rgba(0, 0, 0, .045 * (6 - i) / 2 * ta), 2.2 * k);
            }
            g.fill(rr(x0, y0, x1, y1, 14 * k * z), rgba(.11, .11, .125, .93 * ta));
            g.stroke(rr(x0 + .5 * k, y0 + .5 * k, x1 - .5 * k, y1 - .5 * k, 13.5 * k * z), rgba(1, 1, 1, .13 * ta), k);
            // mini screen with the filled region gliding between positions
            const double gx = text ? cx - (tw / 2 - 38 * k) * z : cx;     // picture on the left when there is text
            const double sw = 44 * k * z, sh = 28 * k * z, sx = gx - sw / 2, sy = cy - sh / 2, p = 3 * k * z;
            const double screen = (1 - dz) * ta;
            g.stroke(rr(sx, sy, sx + sw, sy + sh, 5 * k * z), rgba(1, 1, 1, .55 * screen), 1.5 * k * z);
            const double iw = sw - 2 * p, ih = sh - 2 * p, gap = .5 * k;
            g.fill(rr(sx + p + glyph_.l.x * iw + gap, sy + p + glyph_.t.x * ih + gap, sx + p + glyph_.r.x * iw - gap, sy + p + glyph_.b.x * ih - gap, 2.5 * k * z),
                   rgba(1, 1, 1, .95 * clamp01(glyphAlpha_.x) * screen));
            if (dz > .01) {
                const double q = 9 * k * z * (.6 + .4 * dz);
                D2D1_COLOR_F c = rgba(1, .36, .36, dz * ta);
                g.line(gx - q, cy - q, gx + q, cy + q, c, 3 * k * z);
                g.line(gx - q, cy + q, gx + q, cy - q, c, 3 * k * z);
            }
            if (text) {
                D2D1_COLOR_F c = rgba(1, 1, 1, (s_.dim ? .6 : .96) * ta);
                g.brush->SetColor(&c);
                D2D1_RECT_F clip = {(float)(x0 + 6 * k), (float)y0, (float)(x1 - 6 * k), (float)y1};
                g.dc->PushAxisAlignedClip(&clip, D2D1_ANTIALIAS_MODE_ALIASED);
                g.dc->DrawTextLayout(D2D1_POINT_2F{(float)(x0 + 72 * k * z), (float)(cy - 20 * k)}, text, (ID2D1Brush*)g.brush, D2D1_DRAW_TEXT_OPTIONS_NONE);
                g.dc->PopAxisAlignedClip();
                text->Release();
            }
        }
        drawPad(g);
        const HRESULT drawn = g.dc->EndDraw(nullptr, nullptr);
        if (!shown || !EqualRect(&placed, &m)) {
            placed = m;
            // One pixel short, so Windows doesn't treat the layer as a full-screen game.
            SetWindowPos(g.hwnd, HWND_TOPMOST, m.left, m.top, m.right - m.left, m.bottom - m.top - 1, SWP_NOACTIVATE | SWP_SHOWWINDOW);
            shown = true;
        }
        const HRESULT presented = g.swap->Present(1, 0);
        if (FAILED(drawn) || FAILED(presented)) g.destroy();       // driver reset: rebuild next frame
        else if (presented != S_OK) Sleep(8);                      // covered or locked: Present didn't wait
    }
    for (auto*& f : g.padFont) release(f);
    release(g.font); release(g.write);
    g.destroy();
    DestroyWindow(g.hwnd);
}

bool Overlay::start() {
    wake_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    thread_ = CreateThread(nullptr, 0, entry, this, 0, nullptr);
    return thread_ != nullptr;
}
void Overlay::stop() { quit_ = true; SetEvent(wake_); WaitForSingleObject(thread_, 1500); }
void Overlay::set(const OverlayState& s) { { std::lock_guard<std::mutex> l(lock_); in_ = s; } SetEvent(wake_); }
