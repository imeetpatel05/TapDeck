// The animated preview and tooltip. Drawn with Direct2D on the GPU and shown
// through DirectComposition, one frame per monitor refresh.
#pragma once
#include "common.h"
#include "spring.h"
#include <mutex>

// What the little picture in the tooltip shows.
enum class Glyph { FromAction, Open, Fold, SlideLeft, SlideRight };

// What the control pad shows near the bottom of the screen.
struct PadView {
    enum Kind { Level, Strip, Toast } kind = Toast;
    bool active = false, dim = false;
    double level = 0;                       // Level: 0..1
    int selected = 0;                       // Strip: the highlighted button
    wchar_t icon = 0, label[48] = L"";
    int points = 0; float x[96], y[96];     // the line being drawn, 0..1 across the touchpad
};
struct PadButton { wchar_t icon; const wchar_t* label; };
static const PadButton kPadButtons[5] = {{0xE70B, L"Notes"}, {0xE722, L"Screenshot"}, {0xE7F4, L"Desktop"}, {0xE768, L"Play/Pause"}, {0xE74F, L"Mute"}};

struct OverlayState {
    PadView pad;
    bool active = false, committed = false;
    unsigned gesture = 0;           // changes each time a new gesture starts
    GestureView view;
    RECT monitor{}, window{}, target{};
    POINT cursor{};
    double scale = 1;               // monitor DPI / 96
    COLORREF accent = RGB(0, 120, 215);
    // Taskbar gestures only:
    bool taskbar = false;           // the tooltip sits beside the taskbar and carries text
    bool preview = false;           // show a preview gliding from `window` to `target`
    bool dim = false;               // nothing to do here
    Glyph glyph = Glyph::FromAction;
    RECT anchor{};                  // the taskbar icon
    wchar_t label[80] = L"";
};

class Overlay {
public:
    bool start();
    void stop();
    void set(const OverlayState& s);
private:
    struct Gpu;
    static DWORD WINAPI entry(void* p) { ((Overlay*)p)->run(); return 0; }
    void run();
    bool step(double dt);           // false once everything has faded out
    HANDLE thread_ = nullptr, wake_ = nullptr;
    volatile bool quit_ = false;
    std::mutex lock_;
    OverlayState in_, s_;
    unsigned seen_ = 0;
    SpringRect preview_, glyph_;
    Spring previewAlpha_, tipAlpha_, tipScale_, glyphAlpha_, danger_, leanX_, leanY_, tipWidth_;
    RECT from_{};
    PadView pad_;                   // what was last shown, kept while fading out
    Spring padAlpha_, padScale_, padW_, padH_, padLevel_, padPick_, padKind_[3], trace_;
    bool stepPad(double dt);
    void drawPad(Gpu& g);
};
