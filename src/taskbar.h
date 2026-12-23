// Works out what is under the cursor on the taskbar (an app icon, empty space,
// or something to leave alone) and which windows belong to an app icon.
// Runs on its own thread: asking Explorer can take a moment and must never
// hold up the touchpad.
#pragma once
#include "common.h"
#include <mutex>
#include <string>
#include <vector>

struct TaskbarHit {
    enum Kind { Other, App, Empty } kind = Other;
    unsigned gesture = 0;           // which gesture asked
    RECT icon{};
    std::wstring name;              // e.g. "Notepad"
    std::vector<HWND> windows;      // front to back
};

class TaskbarScout {
public:
    bool start(HWND notify, UINT message);          // posts `message` when an answer is ready
    void stop();
    void ask(POINT p, unsigned gesture);
    TaskbarHit take() { std::lock_guard<std::mutex> l(lock_); return answer_; }
private:
    static DWORD WINAPI entry(void* p) { ((TaskbarScout*)p)->run(); return 0; }
    void run();
    HANDLE thread_ = nullptr, wake_ = nullptr;
    HWND notify_ = nullptr; UINT message_ = 0;
    volatile bool quit_ = false;
    std::mutex lock_;
    POINT point_{}; unsigned gesture_ = 0; bool pending_ = false;
    TaskbarHit answer_;
};

HWND taskbarAt(POINT p);                            // the taskbar under p, or null
bool isAppWindow(HWND h);                           // would this window show on the taskbar?
std::vector<HWND> appWindows();                     // all of them, front to back
