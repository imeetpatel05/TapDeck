// Glides real windows to their new place, on its own thread so a slow app
// can never stall the touchpad or the preview.
#pragma once
#include "common.h"
#include "spring.h"
#include <atomic>
#include <mutex>
#include <vector>

struct Move {
    HWND hwnd = nullptr;
    RECT target{};          // visible bounds to end on
    bool maximize = false;
    RECT restore{};         // size to remember for "restore" when maximizing
};

class Mover {
public:
    bool start();
    void stop();
    void glide(const Move& m);
    bool busy(HWND h);
    std::atomic<bool> denied{false};    // set when Windows refuses to move an administrator window
private:
    struct Item {
        Move m; SpringRect s; RECT margin{};
        bool first = true, moveOnly = false, sizable = true;
        double slowest = 0; int frames = 0;
    };
    static DWORD WINAPI entry(void* p) { ((Mover*)p)->run(); return 0; }
    void run();
    bool begin(Item& it);
    bool advance(Item& it, double dt);
    void finish(Item& it);
    HANDLE thread_ = nullptr, wake_ = nullptr;
    volatile bool quit_ = false;
    std::mutex lock_;
    std::vector<Move> inbox_;
    std::vector<HWND> live_;
};
