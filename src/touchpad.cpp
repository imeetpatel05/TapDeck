#include "touchpad.h"
extern "C" {
#include <hidusage.h>
#include <hidpi.h>
}

static const USAGE kDigitizer = 0x0D, kTouchpad = 0x05, kTip = 0x42, kConfidence = 0x47, kId = 0x51, kCount = 0x54;

bool Touchpad::present() {
    UINT n = 0;
    GetRawInputDeviceList(nullptr, &n, sizeof(RAWINPUTDEVICELIST));
    std::vector<RAWINPUTDEVICELIST> list(n);
    if (!n || GetRawInputDeviceList(list.data(), &n, sizeof(RAWINPUTDEVICELIST)) == (UINT)-1) return false;
    for (auto& d : list) {
        RID_DEVICE_INFO info{}; info.cbSize = sizeof info; UINT size = sizeof info;
        if (d.dwType == RIM_TYPEHID && GetRawInputDeviceInfoW(d.hDevice, RIDI_DEVICEINFO, &info, &size) != (UINT)-1 &&
            info.hid.usUsagePage == kDigitizer && info.hid.usUsage == kTouchpad) return true;
    }
    return false;
}

bool Touchpad::listen(HWND hwnd) {
    RAWINPUTDEVICE d{kDigitizer, kTouchpad, RIDEV_INPUTSINK, hwnd};
    return RegisterRawInputDevices(&d, 1, sizeof d);
}

static double millimetres(const HIDP_VALUE_CAPS& c, double fallback) {
    const double logical = (double)c.LogicalMax - c.LogicalMin;
    if (logical <= 0) return 0;
    int e = c.UnitsExp & 0xF; if (e > 7) e -= 16;
    const double unit = (c.Units & 0xF) == 1 ? 10 : (c.Units & 0xF) == 3 ? 25.4 : 0;
    double mm = ((double)c.PhysicalMax - c.PhysicalMin) * std::pow(10.0, e) * unit;
    if (mm < 25 || mm > 300) mm = fallback;         // missing or nonsense size
    return mm / logical;
}

Touchpad::Pad* Touchpad::pad(HANDLE device) {
    auto found = pads_.find(device);
    if (found != pads_.end()) return found->second.fingers.empty() ? nullptr : &found->second;
    Pad& p = pads_[device];
    UINT size = 0;
    GetRawInputDeviceInfoW(device, RIDI_PREPARSEDDATA, nullptr, &size);
    if (!size) return nullptr;
    p.data.resize(size);
    if (GetRawInputDeviceInfoW(device, RIDI_PREPARSEDDATA, p.data.data(), &size) == (UINT)-1) return nullptr;
    auto pre = (PHIDP_PREPARSED_DATA)p.data.data();
    HIDP_CAPS caps{};
    if (HidP_GetCaps(pre, &caps) != HIDP_STATUS_SUCCESS) return nullptr;
    USHORT n = caps.NumberInputValueCaps;
    std::vector<HIDP_VALUE_CAPS> v(n);
    if (!n || HidP_GetValueCaps(HidP_Input, v.data(), &n, pre) != HIDP_STATUS_SUCCESS) return nullptr;
    for (USHORT i = 0; i < n; i++) {
        const USAGE u = v[i].IsRange ? v[i].Range.UsageMin : v[i].NotRange.Usage;
        if (v[i].UsagePage == kDigitizer && u == kId) p.fingers.push_back(v[i].LinkCollection);
        if (v[i].UsagePage == 1 && u == 0x30 && !p.mmX) { p.mmX = millimetres(v[i], 105); p.x0 = v[i].LogicalMin; p.w = p.mmX * ((double)v[i].LogicalMax - v[i].LogicalMin); }
        if (v[i].UsagePage == 1 && u == 0x31 && !p.mmY) { p.mmY = millimetres(v[i], 65); p.y0 = v[i].LogicalMin; p.h = p.mmY * ((double)v[i].LogicalMax - v[i].LogicalMin); }
    }
    if (!p.mmX || !p.mmY) p.fingers.clear();
    return p.fingers.empty() ? nullptr : &p;
}

bool Touchpad::input(HRAWINPUT raw, std::vector<Contact>& out) {
    UINT size = 0;
    GetRawInputData(raw, RID_INPUT, nullptr, &size, sizeof(RAWINPUTHEADER));
    if (!size) return false;
    buf_.resize(size);
    if (GetRawInputData(raw, RID_INPUT, buf_.data(), &size, sizeof(RAWINPUTHEADER)) == (UINT)-1) return false;
    auto* ri = (RAWINPUT*)buf_.data();
    if (ri->header.dwType != RIM_TYPEHID) return false;
    Pad* p = pad(ri->header.hDevice);
    if (!p) return false;
    auto pre = (PHIDP_PREPARSED_DATA)p->data.data();
    const ULONG len = ri->data.hid.dwSizeHid;
    bool ready = false;
    width = p->w; height = p->h;
    for (DWORD i = 0; i < ri->data.hid.dwCount; i++) {
        PCHAR rep = (PCHAR)ri->data.hid.bRawData + i * len;
        ULONG count = 0;
        if (HidP_GetUsageValue(HidP_Input, kDigitizer, 0, kCount, &count, pre, rep, len) != HIDP_STATUS_SUCCESS) continue;
        // Many touchpads split one frame over several reports; only the first carries the count.
        if (count) { p->expected = (int)count; p->got = 0; p->pending.clear(); }
        else if (p->got >= p->expected) { p->expected = 0; p->pending.clear(); out.clear(); ready = true; continue; }
        for (USHORT link : p->fingers) {
            if (p->got >= p->expected) break;
            p->got++;
            USAGE on[16]; ULONG n = 16;
            bool tip = false, sure = false;
            if (HidP_GetUsages(HidP_Input, kDigitizer, link, on, &n, pre, rep, len) == HIDP_STATUS_SUCCESS)
                for (ULONG k = 0; k < n; k++) { tip |= on[k] == kTip; sure |= on[k] == kConfidence; }
            ULONG id = 0, x = 0, y = 0;
            if (!tip || !sure ||    // lifted, or a resting palm
                HidP_GetUsageValue(HidP_Input, kDigitizer, link, kId, &id, pre, rep, len) != HIDP_STATUS_SUCCESS ||
                HidP_GetUsageValue(HidP_Input, 1, link, 0x30, &x, pre, rep, len) != HIDP_STATUS_SUCCESS ||
                HidP_GetUsageValue(HidP_Input, 1, link, 0x31, &y, pre, rep, len) != HIDP_STATUS_SUCCESS) continue;
            p->pending.push_back({(int)id, (x - p->x0) * p->mmX, (y - p->y0) * p->mmY});
        }
        if (p->got >= p->expected) { out = p->pending; ready = true; }
    }
    return ready;
}
