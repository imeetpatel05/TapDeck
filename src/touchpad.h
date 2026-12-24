// Reads finger positions straight from a Windows Precision Touchpad.
#pragma once
#include "common.h"
#include <map>
#include <vector>

class Touchpad {
public:
    static bool present();
    static bool listen(HWND hwnd);
    // Returns true when a complete frame of fingers is ready in `out`.
    bool input(HRAWINPUT raw, std::vector<Contact>& out);
    double width = 105, height = 65;    // of the touchpad that last reported, in millimetres
private:
    struct Pad {
        std::vector<BYTE> data;
        std::vector<USHORT> fingers;                // one link collection per finger slot
        double x0 = 0, y0 = 0, mmX = 0, mmY = 0, w = 105, h = 65;    // logical units -> millimetres
        int expected = 0, got = 0;
        std::vector<Contact> pending;
    };
    Pad* pad(HANDLE device);
    std::map<HANDLE, Pad> pads_;
    std::vector<BYTE> buf_;
};
