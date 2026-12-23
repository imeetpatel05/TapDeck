#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include "recognizer.h"

inline double nowSeconds() {
    static const double f = [] { LARGE_INTEGER q; QueryPerformanceFrequency(&q); return 1.0 / q.QuadPart; }();
    LARGE_INTEGER t; QueryPerformanceCounter(&t); return t.QuadPart * f;
}
template <class T> void release(T*& p) { if (p) { p->Release(); p = nullptr; } }

RECT visibleFrame(HWND h);                               // window bounds without the invisible border
RECT snapRect(Action a, const RECT& work, int gap);      // where an action puts the window
