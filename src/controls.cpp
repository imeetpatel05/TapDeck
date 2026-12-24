#include "controls.h"
#include <initguid.h>
#include <endpointvolume.h>
#include <mmdeviceapi.h>
#include <wbemidl.h>
extern "C" {
#include <physicalmonitorenumerationapi.h>
#include <highlevelmonitorconfigurationapi.h>
}

DEFINE_GUID(kEnumerator, 0xbcde0395, 0xe52f, 0x467c, 0x8e, 0x3d, 0xc4, 0x57, 0x92, 0x91, 0x69, 0x2e);
DEFINE_GUID(kIidEnumerator, 0xa95664d2, 0x9614, 0x4f35, 0xa7, 0x46, 0xde, 0x8d, 0xb6, 0x36, 0x17, 0xe6);
DEFINE_GUID(kIidVolume, 0x5cdf2c82, 0x841e, 0x4546, 0x97, 0x22, 0x0c, 0xf7, 0x40, 0x78, 0x22, 0x9a);
DEFINE_GUID(kLocator, 0x4590f811, 0x1d3a, 0x11d0, 0x89, 0x1f, 0x00, 0xaa, 0x00, 0x4b, 0x2e, 0x24);
DEFINE_GUID(kIidLocator, 0xdc12a687, 0x737f, 0x11cf, 0x88, 0x4d, 0x00, 0xaa, 0x00, 0x4b, 0x2e, 0x24);

struct Bstr { BSTR b; Bstr(const wchar_t* s) : b(SysAllocString(s)) {} ~Bstr() { SysFreeString(b); } operator BSTR() const { return b; } };

static IAudioEndpointVolume* speaker() {        // asked for each time, so headphones and docks just work
    IMMDeviceEnumerator* e = nullptr; IMMDevice* d = nullptr; IAudioEndpointVolume* v = nullptr;
    if (SUCCEEDED(CoCreateInstance(kEnumerator, nullptr, CLSCTX_ALL, kIidEnumerator, (void**)&e)) &&
        SUCCEEDED(e->GetDefaultAudioEndpoint(eRender, eMultimedia, &d))) d->Activate(kIidVolume, CLSCTX_ALL, nullptr, (void**)&v);
    release(d); release(e);
    return v;
}

// The laptop's own screen.
class LaptopScreen {
    IWbemServices* wmi_ = nullptr;
    IWbemClassObject* first(const wchar_t* query) {
        IEnumWbemClassObject* e = nullptr; IWbemClassObject* o = nullptr; ULONG n = 0;
        if (SUCCEEDED(wmi_->ExecQuery(Bstr(L"WQL"), Bstr(query), WBEM_FLAG_FORWARD_ONLY | WBEM_FLAG_RETURN_IMMEDIATELY, nullptr, &e)) && e) e->Next(1500, 1, &o, &n);
        release(e);
        return n ? o : nullptr;
    }
public:
    void open() {
        IWbemLocator* l = nullptr;
        if (FAILED(CoCreateInstance(kLocator, nullptr, CLSCTX_INPROC_SERVER, kIidLocator, (void**)&l))) return;
        if (SUCCEEDED(l->ConnectServer(Bstr(L"ROOT\\WMI"), nullptr, nullptr, nullptr, WBEM_FLAG_CONNECT_USE_MAX_WAIT, nullptr, nullptr, &wmi_)) && wmi_)
            CoSetProxyBlanket((IUnknown*)wmi_, RPC_C_AUTHN_WINNT, RPC_C_AUTHZ_NONE, nullptr, RPC_C_AUTHN_LEVEL_CALL, RPC_C_IMP_LEVEL_IMPERSONATE, nullptr, EOAC_NONE);
        release(l);
    }
    void close() { release(wmi_); }
    double get() {
        if (!wmi_) return -1;
        IWbemClassObject* o = first(L"SELECT CurrentBrightness FROM WmiMonitorBrightness WHERE Active=TRUE");
        if (!o) return -1;
        VARIANT v; VariantInit(&v); double r = -1;
        if (SUCCEEDED(o->Get(L"CurrentBrightness", 0, &v, nullptr, nullptr)) && v.vt == VT_UI1) r = v.bVal / 100.0;
        VariantClear(&v); o->Release();
        return r;
    }
    bool set(double level) {
        if (!wmi_) return false;
        IWbemClassObject *o = first(L"SELECT * FROM WmiMonitorBrightnessMethods WHERE Active=TRUE"), *cls = nullptr, *sig = nullptr, *in = nullptr;
        bool ok = false; VARIANT path, v; VariantInit(&path);
        if (o && SUCCEEDED(o->Get(L"__PATH", 0, &path, nullptr, nullptr)) && path.vt == VT_BSTR &&
            SUCCEEDED(wmi_->GetObject(Bstr(L"WmiMonitorBrightnessMethods"), 0, nullptr, &cls, nullptr)) &&
            SUCCEEDED(cls->GetMethod(L"WmiSetBrightness", 0, &sig, nullptr)) && sig && SUCCEEDED(sig->SpawnInstance(0, &in))) {
            v.vt = VT_I4; v.lVal = 0; in->Put(L"Timeout", 0, &v, 0);
            v.vt = VT_UI1; v.bVal = (BYTE)std::lround(level * 100); in->Put(L"Brightness", 0, &v, 0);
            ok = SUCCEEDED(wmi_->ExecMethod(path.bstrVal, Bstr(L"WmiSetBrightness"), 0, nullptr, in, nullptr, nullptr));
        }
        VariantClear(&path); release(in); release(sig); release(cls); release(o);
        return ok;
    }
};

// External monitors that accept commands over their cable (DDC/CI).
static double externalScreen(POINT at, double set) {
    HMONITOR m = MonitorFromPoint(at, MONITOR_DEFAULTTOPRIMARY); DWORD n = 0; double r = -1;
    if (!GetNumberOfPhysicalMonitorsFromHMONITOR(m, &n) || !n || n > 8) return -1;
    PHYSICAL_MONITOR p[8];
    if (!GetPhysicalMonitorsFromHMONITOR(m, n, p)) return -1;
    DWORD lo = 0, now = 0, hi = 0;
    if (GetMonitorBrightness(p[0].hPhysicalMonitor, &lo, &now, &hi) && hi > lo) {
        r = (double)(now - lo) / (hi - lo);
        if (set >= 0) SetMonitorBrightness(p[0].hPhysicalMonitor, lo + (DWORD)std::lround(set * (hi - lo)));
    }
    DestroyPhysicalMonitors(n, p);
    return r;
}

void Controls::run() {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    LaptopScreen screen; screen.open();
    bool external = false;
    while (!quit_) {
        WaitForSingleObject(wake_, INFINITE);
        bool rd[2], st[2], mute; double lv[2]; POINT at;
        { std::lock_guard<std::mutex> l(lock_);
          for (int i = 0; i < 2; i++) { rd[i] = read_[i]; st[i] = set_[i]; lv[i] = level_[i]; read_[i] = set_[i] = false; }
          mute = mute_; mute_ = false; at = at_; }
        if (rd[0] || st[0] || mute) {
            IAudioEndpointVolume* v = speaker(); float f = 0; BOOL m = FALSE;
            if (v && rd[0]) { v->GetMute(&m); v->GetMasterVolumeLevelScalar(&f); }
            if (v && st[0]) { v->SetMasterVolumeLevelScalar((float)lv[0], nullptr); v->GetMute(&m); if (m && lv[0] > 0) v->SetMute(FALSE, nullptr); }
            if (v && mute) { v->GetMute(&m); v->SetMute(!m, nullptr); }
            if (rd[0]) PostMessageW(notify_, message_, 0, v ? std::lround(f * 1000) : -1);
            release(v);
        }
        if (rd[1]) {
            // The built-in screen if the cursor is on it (or it is the only one), else the monitor under the cursor.
            const bool primary = MonitorFromPoint(at, MONITOR_DEFAULTTOPRIMARY) == MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY);
            double b = primary ? screen.get() : externalScreen(at, -1); external = !primary;
            if (b < 0) { external = primary; b = primary ? externalScreen(at, -1) : screen.get(); }
            PostMessageW(notify_, message_, 1, b < 0 ? -1 : std::lround(b * 1000));
        }
        if (st[1]) { if (external) externalScreen(at, lv[1]); else screen.set(lv[1]); }
    }
    screen.close();
    CoUninitialize();
}
bool Controls::start(HWND n, UINT m) {
    notify_ = n; message_ = m;
    wake_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    thread_ = CreateThread(nullptr, 0, entry, this, 0, nullptr);
    return thread_ != nullptr;
}
void Controls::stop() { quit_ = true; SetEvent(wake_); WaitForSingleObject(thread_, 1000); }
void Controls::read(int i) { { std::lock_guard<std::mutex> l(lock_); read_[i] = true; GetCursorPos(&at_); } SetEvent(wake_); }
void Controls::set(int i, double v) { { std::lock_guard<std::mutex> l(lock_); set_[i] = true; level_[i] = v; } SetEvent(wake_); }
void Controls::toggleMute() { { std::lock_guard<std::mutex> l(lock_); mute_ = true; } SetEvent(wake_); }
