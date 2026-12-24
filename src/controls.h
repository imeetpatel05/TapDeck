// Volume and screen brightness. Runs on its own thread, because some screens
// take a moment to answer and that must never hold up the touchpad.
#pragma once
#include "common.h"
#include <mutex>

class Controls {
public:
    bool start(HWND notify, UINT message);      // posts `message` (w = 0 volume, 1 brightness; l = 0..1000, or -1 if unavailable)
    void stop();
    void read(int which);
    void set(int which, double level);          // only the latest value matters
    void toggleMute();
private:
    static DWORD WINAPI entry(void* p) { ((Controls*)p)->run(); return 0; }
    void run();
    HANDLE thread_ = nullptr, wake_ = nullptr;
    HWND notify_ = nullptr; UINT message_ = 0;
    volatile bool quit_ = false;
    std::mutex lock_;
    bool read_[2] = {false, false}, set_[2] = {false, false}, mute_ = false;
    double level_[2] = {0, 0};
    POINT at_{};                                // which screen, for external monitors
};
