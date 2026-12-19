// The game's sound engine: FMOD Ex 4.28 (fmodex.dll, with fmod_event.dll on top).
//
// The game starts it once, at 0x5c9e40: the first sound device (FMOD's device 0 is the one Windows has as its default
// right then), that device's speaker setup, its mixing rate, then EventSystem::init. It never looks at it again: it
// asks FMOD to tell it when the device is lost, notes that (0xd72894) and does nothing with it. So the game stayed
// silent for the whole run whenever its sound device went away or changed after it started: a monitor's or TV's
// HDMI/DisplayPort sound comes and goes when the screen changes mode, wakes or is switched, Windows moves its default
// to a headset or controller that was just plugged in (a DualSense adds its own), a remote desktop program switches
// it, or the sound settings in Windows change. And if the first start failed for any reason other than one ("this
// speaker setup is not supported", where it tries stereo), the game played no sound at all.
//
// The mod:
// - starts the engine another way when the game's way fails (stereo, then each Windows sound output in turn),
// - follows the Windows default sound device the way newer programs do: when it changes, or the device the game plays
//   on goes away or stops taking sound, the engine moves to the device Windows has now (FMOD's own setDriver, which
//   closes and reopens just the output: every sound keeps playing),
// - logs what the engine got.
#include "common.h"
#include <cstdio>
#include <cstring>
#include <mmsystem.h>
#include <mmreg.h>
#include <mmdeviceapi.h>
#include <audiopolicy.h>
#include <endpointvolume.h>
#include <functiondiscoverykeys_devpkey.h>
#include <cstdlib>

typedef int (__stdcall* SysInit_t)(void* sys, int maxCh, unsigned flags, void* extra);
typedef int (__stdcall* SysInt_t)(void* sys, int v);
typedef int (__stdcall* SysPInt_t)(void* sys, int* v);
typedef int (__stdcall* SysCaps_t)(void* sys, int id, unsigned* caps, int* minF, int* maxF, int* speakers);
typedef int (__stdcall* SysInfo_t)(void* sys, int id, char* name, int len, void* guid);
typedef int (__stdcall* SysGetFmt_t)(void* sys, int* rate, int* fmt, int* outCh, int* inCh, int* resampler, int* bits);
typedef int (__stdcall* SysSetFmt_t)(void* sys, int rate, int fmt, int outCh, int inCh, int resampler);
typedef int (__stdcall* SysClock_t)(void* sys, unsigned* hi, unsigned* lo);
typedef int (__stdcall* SysVoid_t)(void* sys);
typedef int (__stdcall* SysCb_t)(void* sys, int type, void* a, void* b);           // FMOD_SYSTEM_CALLBACK
typedef int (__stdcall* SysSetCb_t)(void* sys, SysCb_t cb);

static SysInit_t o_Init; static SysInt_t o_SetOutput, o_SetSpeakers, f_SetDriver; static SysCaps_t o_Caps; static SysSetFmt_t o_SetFmt;
static SysPInt_t f_GetOutput, f_GetDriver, f_GetSpeakers, f_Playing, f_NumDrivers; static SysInfo_t f_Info; static SysGetFmt_t f_GetFmt;
static SysClock_t f_Clock; static SysVoid_t o_Update; static SysSetCb_t o_SetCb; static SysCb_t s_gameCb;
static void* s_sys;                       // the engine (FMOD::System)
static volatile int s_state;              // 0 not started yet, 1 running, 2 failed (no sound this run)
static int s_initErr, s_askedSpeakers = -1;
static char s_device[256];                // the device the engine plays on now

static const char* OutputName(int o) {    // FMOD_OUTPUTTYPE in 4.28 (OpenAL still in the list)
    static const char* n[] = { "autodetect", "unknown", "no sound", "wav writer", "no sound", "wav writer", "DirectSound", "Windows Multimedia", "OpenAL", "WASAPI", "ASIO" };
    return o >= 0 && o < 11 ? n[o] : "other";
}
static const char* SpeakerName(int s) {
    static const char* n[] = { "raw", "mono", "stereo", "quad", "surround", "5.1", "7.1", "Pro Logic" };
    return s >= 0 && s < 8 ? n[s] : "?";
}

// ------------------------------------------------------------ Windows' sound devices
static bool DefaultDevice(char* name, int nameCap) {    // the default playback device's name, as FMOD gives it
    HRESULT ci = CoInitializeEx(nullptr, COINIT_MULTITHREADED); bool ok = false; name[0] = 0;
    IMMDeviceEnumerator* en = nullptr; IMMDevice* dev = nullptr; IPropertyStore* ps = nullptr;
    if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, __uuidof(IMMDeviceEnumerator), (void**)&en)) &&
        SUCCEEDED(en->GetDefaultAudioEndpoint(eRender, eConsole, &dev)) && SUCCEEDED(dev->OpenPropertyStore(STGM_READ, &ps))) {
        PROPVARIANT v; PropVariantInit(&v);
        if (SUCCEEDED(ps->GetValue(PKEY_Device_FriendlyName, &v)) && v.vt == VT_LPWSTR && v.pwszVal) ok = WideCharToMultiByte(CP_ACP, 0, v.pwszVal, -1, name, nameCap, nullptr, nullptr) > 0;
        PropVariantClear(&v);
    }
    if (ps) ps->Release(); if (dev) dev->Release(); if (en) en->Release();
    if (SUCCEEDED(ci)) CoUninitialize();
    return ok;
}

// Windows tells this when its default device changes or a device comes or goes (on a thread of its own).
// s_lost: the stream the game had is gone even if the device has the same name (it went away and came back, or was
// reset): move in any case. Otherwise only when Windows' default is another device than the one the game plays on.
static volatile LONG s_changed, s_lost; static volatile DWORD s_changedAt, s_movedAt;
static void Changed(bool lost = false) { s_changedAt = GetTickCount(); if (lost) InterlockedExchange(&s_lost, 1); InterlockedExchange(&s_changed, 1); }
struct DeviceWatch : IMMNotificationClient {
    ULONG STDMETHODCALLTYPE AddRef() override { return 1; }
    ULONG STDMETHODCALLTYPE Release() override { return 1; }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** p) override {
        if (iid == __uuidof(IUnknown) || iid == __uuidof(IMMNotificationClient)) { *p = this; return S_OK; } *p = nullptr; return E_NOINTERFACE; }
    HRESULT STDMETHODCALLTYPE OnDefaultDeviceChanged(EDataFlow flow, ERole role, LPCWSTR) override { if (flow == eRender && role == eConsole) Changed(); return S_OK; }
    HRESULT STDMETHODCALLTYPE OnDeviceStateChanged(LPCWSTR, DWORD) override { Changed(true); return S_OK; }
    HRESULT STDMETHODCALLTYPE OnDeviceAdded(LPCWSTR) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE OnDeviceRemoved(LPCWSTR) override { Changed(true); return S_OK; }
    HRESULT STDMETHODCALLTYPE OnPropertyValueChanged(LPCWSTR, const PROPERTYKEY k) override {    // the device's format (the Sound control panel, a driver)
        static const GUID kFormat = { 0xf19f064d, 0x082c, 0x4e27, { 0xbc, 0x73, 0x68, 0x82, 0xa1, 0xbb, 0x8e, 0x4c } };   // PKEY_AudioEngine_DeviceFormat
        if (k.fmtid == kFormat && k.pid == 0) Changed(true);
        return S_OK; }
};
// Whether this game has sound going to the default device right now (an active session of its own there), or -1.
static int SessionActive(IMMDeviceEnumerator* en) {
    IMMDevice* dev = nullptr; IAudioSessionManager2* sm = nullptr; IAudioSessionEnumerator* se = nullptr; int found = -1;
    if (SUCCEEDED(en->GetDefaultAudioEndpoint(eRender, eConsole, &dev)) && SUCCEEDED(dev->Activate(__uuidof(IAudioSessionManager2), CLSCTX_ALL, nullptr, (void**)&sm)) &&
        SUCCEEDED(sm->GetSessionEnumerator(&se))) {
        int n = 0; se->GetCount(&n); found = 0;
        for (int i = 0; i < n && found != 1; i++) {
            IAudioSessionControl* c = nullptr; if (FAILED(se->GetSession(i, &c))) continue;
            IAudioSessionControl2* c2 = nullptr; DWORD pid = 0; AudioSessionState st = AudioSessionStateInactive;
            if (SUCCEEDED(c->QueryInterface(__uuidof(IAudioSessionControl2), (void**)&c2))) { c2->GetProcessId(&pid); c2->Release(); }
            if (pid == GetCurrentProcessId() && SUCCEEDED(c->GetState(&st)) && st == AudioSessionStateActive) found = 1;
            c->Release();
        }
    }
    if (se) se->Release(); if (sm) sm->Release(); if (dev) dev->Release();
    return found;
}
static DeviceWatch s_watch; static IMMDeviceEnumerator* s_watchEn;
// A thread of its own, in COM's multithreaded apartment for the whole run: Windows' word on its devices comes to it, and
// every 2 s it looks whether the game's sound still reaches Windows. A device that was reset under it (its format
// changed, or it went away and came back) takes no more sound from the game, and FMOD never says so.
static DWORD WINAPI WatchStart(void*) {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, __uuidof(IMMDeviceEnumerator), (void**)&s_watchEn))) {
        Log("Sound: Windows will not say when its sound device changes"); return 0; }
    s_watchEn->RegisterEndpointNotificationCallback(&s_watch);
    for (int silent = 0;; Sleep(2000)) {
        if (s_state != 1) continue;
        if (GetTickCount() - s_movedAt < 5000) { silent = 0; continue; }   // (a stream just reopened takes a moment)
        int a = SessionActive(s_watchEn);
        if (a == 0 && ++silent == 2) { Log("Sound: the game's sound no longer reaches Windows"); Changed(true); }
        if (a != 0) silent = 0; else if (silent > 6) silent = 0;          // and again every 14 s while it stays that way
    }
}

// Windows keeps, for each program, a volume per channel (left, right, ...) as well as the one the Volume Mixer shows,
// and remembers both from run to run. With the channels at nothing the game's sound reaches its session and is then
// mixed in at zero: Windows' own meter for the game moves, the Volume Mixer says 100%, and nothing comes out. Any of
// this game's sessions with every channel at nothing gets its channels back to full (logged each time). Also logs the
// per-channel volume of the device itself.
static bool s_zeroChannels;               // test builds: put the bad state back ("sound zero")
void SoundChannels(bool restore, bool always) {
    HRESULT ci = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    IMMDeviceEnumerator* en = nullptr; IMMDevice* dev = nullptr; IAudioSessionManager2* sm = nullptr; IAudioSessionEnumerator* se = nullptr;
    if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, __uuidof(IMMDeviceEnumerator), (void**)&en)) &&
        SUCCEEDED(en->GetDefaultAudioEndpoint(eRender, eConsole, &dev))) {
        IAudioEndpointVolume* ev = nullptr;
        if (always && SUCCEEDED(dev->Activate(__uuidof(IAudioEndpointVolume), CLSCTX_ALL, nullptr, (void**)&ev))) {
            UINT n = 0; ev->GetChannelCount(&n); char line[200]; int k = 0;
            for (UINT i = 0; i < n && i < 8; i++) { float v = 0; ev->GetChannelVolumeLevelScalar(i, &v); k += snprintf(line + k, sizeof line - k, " %d%%", (int)(v * 100 + 0.5f)); }
            Log("Sound: the device's own channels:%s", n ? line : " none"); ev->Release();
        }
        if (SUCCEEDED(dev->Activate(__uuidof(IAudioSessionManager2), CLSCTX_ALL, nullptr, (void**)&sm)) && SUCCEEDED(sm->GetSessionEnumerator(&se))) {
            int n = 0; se->GetCount(&n);
            for (int i = 0; i < n; i++) {
                IAudioSessionControl* c = nullptr; if (FAILED(se->GetSession(i, &c))) continue;
                IAudioSessionControl2* c2 = nullptr; DWORD pid = 0; IChannelAudioVolume* cv = nullptr;
                if (SUCCEEDED(c->QueryInterface(__uuidof(IAudioSessionControl2), (void**)&c2))) { c2->GetProcessId(&pid); c2->Release(); }
                if (pid == GetCurrentProcessId() && SUCCEEDED(c->QueryInterface(__uuidof(IChannelAudioVolume), (void**)&cv))) {
                    UINT ch = 0; cv->GetChannelCount(&ch); float top = 0; char line[200]; int k = 0;
                    for (UINT j = 0; j < ch && j < 8; j++) { float v = 0; cv->GetChannelVolume(j, &v); if (v > top) top = v; k += snprintf(line + k, sizeof line - k, " %d%%", (int)(v * 100 + 0.5f)); }
                    if (s_zeroChannels) { for (UINT j = 0; j < ch; j++) cv->SetChannelVolume(j, 0.0f, nullptr); Log("test: the game's channels set to nothing"); }
                    else if (ch && top < 0.01f && restore) {
                        for (UINT j = 0; j < ch; j++) cv->SetChannelVolume(j, 1.0f, nullptr);
                        Log("Sound: Windows had the game's sound channels at nothing (%s) while the Volume Mixer shows the game's volume; turned back up", line + 1);
                    } else if (always) Log("Sound: the game's channels in Windows:%s", ch ? line : " none");
                    cv->Release();
                }
                c->Release();
            }
        }
    }
    if (se) se->Release(); if (sm) sm->Release(); if (dev) dev->Release(); if (en) en->Release();
    if (SUCCEEDED(ci)) CoUninitialize();
}

// ------------------------------------------------------------ the engine's start
static int __stdcall Hook_SetOutput(void* sys, int o) { s_sys = sys; return o_SetOutput(sys, o); }
// The game's first question: how many sound devices. With none it starts no sound engine at all for the whole run.
// A monitor's or TV's sound is gone for a second or two while the screen changes mode, which is just when the game
// starts its sound: so with none, wait up to 5 s for one to come back.
static SysPInt_t o_NumDrivers;
static int __stdcall Hook_NumDrivers(void* sys, int* n) {
    int r = o_NumDrivers(sys, n);
    if (r == 0 && n && *n == 0) {
        Log("Sound: no sound device yet; waiting for one");
        for (int i = 0; i < 20 && r == 0 && *n == 0; i++) { Sleep(250); r = o_NumDrivers(sys, n); }
        if (r == 0 && *n > 0) Log("Sound: a sound device is there now"); else Log("Sound: still no sound device: no sound this run (start the game again once there is one)");
    }
    return r;
}
static int __stdcall Hook_SetSpeakers(void* sys, int s) { s_sys = sys; s_askedSpeakers = s; return o_SetSpeakers(sys, s); }
static int __stdcall Hook_Caps(void* sys, int id, unsigned* caps, int* minF, int* maxF, int* speakers) {
    int r = o_Caps(sys, id, caps, minF, maxF, speakers);
    char name[256] = "?"; if (f_Info) f_Info(sys, id, name, sizeof name, nullptr);
    Log("Sound: device %d \"%s\", %s speakers in Windows (result %d)", id, name, speakers ? SpeakerName(*speakers) : "?", r);
    return r;
}
static int __stdcall Hook_SetFmt(void* sys, int rate, int fmt, int outCh, int inCh, int resampler) {
    int r = o_SetFmt(sys, rate, fmt, outCh, inCh, resampler);
    if (r) Log("Sound: mixing rate %d Hz refused (result %d)", rate, r);
    return r;
}
static void NoteDevice() {                // the device the engine has now
    int drv = 0; s_device[0] = 0; if (f_GetDriver) f_GetDriver(s_sys, &drv); if (f_Info) f_Info(s_sys, drv < 0 ? 0 : drv, s_device, sizeof s_device, nullptr);
}
// The engine itself (fmod_event.dll calls this from EventSystem::init).
static int __stdcall Hook_Init(void* sys, int maxCh, unsigned flags, void* extra) {
    s_sys = sys;
    int r = o_Init(sys, maxCh, flags, extra);
    if (r == 0) { s_state = 1; NoteDevice(); SoundChannels(true, false); return r; }
    Log("Sound: the sound engine did not start (FMOD error %d, %s speakers)", r, SpeakerName(s_askedSpeakers));
    // Other ways, the game's own first: stereo on the same output, then each Windows output in stereo.
    struct Way { int output, speakers; } ways[] = { { -1, 2 }, { 9, 2 }, { 6, 2 }, { 7, 2 } };
    for (auto& w : ways) {
        if (w.output >= 0 && (!o_SetOutput || o_SetOutput(sys, w.output) != 0)) continue;
        if (o_SetSpeakers) o_SetSpeakers(sys, w.speakers);
        int r2 = o_Init(sys, maxCh, flags, extra);
        Log("Sound: starting it with %s, %s: %s (%d)", w.output >= 0 ? OutputName(w.output) : "the same output", SpeakerName(w.speakers), r2 == 0 ? "started" : "failed", r2);
        if (r2 == 0) { s_state = 1; NoteDevice(); SoundChannels(true, false); return 0; }
    }
    s_initErr = r; s_state = 2; return r;
}

// FMOD's own word that its device is lost (1) or that the list of devices changed (0), from inside System::update.
static int __stdcall SystemEvent(void* sys, int type, void* a, void* b) {
    if (type == 0 || type == 1) { Log(type ? "Sound: FMOD lost its sound device" : "Sound: FMOD sees the sound devices change"); Changed(type == 1); }
    return s_gameCb ? s_gameCb(sys, type, a, b) : 0;
}
#ifdef DIAG
void SoundHideAtStart();
#endif
static int __stdcall Hook_SetCb(void* sys, SysCb_t cb) {
#ifdef DIAG
    SoundHideAtStart();
#endif
    s_gameCb = cb; return o_SetCb(sys, SystemEvent); }

// ------------------------------------------------------------ following the device (on the engine's own thread)
static int s_retries, s_still;            // tries left to reopen the device; seconds the mixer's clock has stood still
// Move the engine to the device Windows has as its default now. FMOD's device list is read again first.
static bool MoveToDefault(const char* why) {
    char want[256]; DefaultDevice(want, sizeof want);
    int n = 0; if (f_NumDrivers(s_sys, &n) != 0 || n <= 0) { Log("Sound: %s, but there is no sound device to play on yet", why); return false; }
    int pick = 0; char name[256];
    for (int i = 0; i < n && want[0]; i++) { name[0] = 0; f_Info(s_sys, i, name, sizeof name, nullptr); if (!strcmp(name, want)) { pick = i; break; } }
    int r = f_SetDriver(s_sys, pick); s_movedAt = GetTickCount(); s_still = 0;
    char was[256]; strcpy(was, s_device); NoteDevice();
    if (r == 0) SoundChannels(true, false);
    if (r == 0 && !strcmp(was, s_device)) Log("Sound: %s; the game's sound is going to \"%s\" again", why, s_device);
    else if (r == 0) Log("Sound: %s; playing on \"%s\" now (was \"%s\")", why, s_device, was);
    else Log("Sound: %s; could not move to \"%s\" (FMOD error %d)", why, want, r);
    return r == 0;
}
static DWORD s_nextTry, s_clockAt; static unsigned long long s_clock;
static volatile LONG s_forceMove;         // test builds: move now
static void Retry(DWORD now) { s_retries = 1; s_nextTry = now + 2000; }
static void Watch() {
    DWORD now = GetTickCount();
    // the device changed (Windows or FMOD said so): move once things have settled for a moment
    if (s_changed && now - s_changedAt > 700) {
        InterlockedExchange(&s_changed, 0); bool lost = InterlockedExchange(&s_lost, 0) != 0;
        char want[256]; DefaultDevice(want, sizeof want);
        if (lost || strcmp(want, s_device) || s_still >= 2) { s_retries = 0; if (!MoveToDefault(lost ? "the sound device was reset" : "the Windows sound device changed")) Retry(now); }
        s_clockAt = now;
    }
    if (InterlockedExchange(&s_forceMove, 0)) MoveToDefault("asked to move");
    if (s_retries && (LONG)(now - s_nextTry) >= 0) {
        if (MoveToDefault("trying the sound device again")) s_retries = 0;
        else if (++s_retries > 15) { s_retries = 0; Log("Sound: gave up for now (no sound device takes sound)"); }
        else s_nextTry = now + 2000;
    }
    // the device stopped taking sound without a word: the mixer's clock stands still
    if (now - s_clockAt >= 1000) {
        s_clockAt = now; unsigned hi = 0, lo = 0;
        if (f_Clock && f_Clock(s_sys, &hi, &lo) == 0) {
            unsigned long long c = ((unsigned long long)hi << 32) | lo;
            if (c != s_clock) s_still = 0;
            else if (++s_still == 3 && !s_retries && !s_changed) { if (!MoveToDefault("the sound device stopped taking sound")) Retry(now); }
            s_clock = c;
        }
    }
}
static int __stdcall Hook_Update(void* sys) {
    int r = o_Update(sys);
#ifdef DIAG
    static int off = -1; if (off < 0) { char f[MAX_PATH]; snprintf(f, sizeof f, "%s\\ibnosoundfix.txt", ModDir()); off = GetFileAttributesA(f) != INVALID_FILE_ATTRIBUTES; if (off) Log("test: the sound device is not followed"); }
    if (off) return r;
#endif
    if (sys == s_sys && s_state == 1 && f_SetDriver && f_Info && f_NumDrivers) Watch();
    return r;
}

void InstallSound(HMODULE exe) {
    HMODULE fx = GetModuleHandleA("fmodex.dll"), ev = GetModuleHandleA("fmod_event.dll");
    if (!fx || !ev) { Log("Sound: the game's sound engine is not loaded"); return; }
    f_GetOutput = (SysPInt_t)GetProcAddress(fx, "?getOutput@System@FMOD@@QAG?AW4FMOD_RESULT@@PAW4FMOD_OUTPUTTYPE@@@Z");
    f_GetDriver = (SysPInt_t)GetProcAddress(fx, "?getDriver@System@FMOD@@QAG?AW4FMOD_RESULT@@PAH@Z");
    f_SetDriver = (SysInt_t)GetProcAddress(fx, "?setDriver@System@FMOD@@QAG?AW4FMOD_RESULT@@H@Z");
    f_GetSpeakers = (SysPInt_t)GetProcAddress(fx, "?getSpeakerMode@System@FMOD@@QAG?AW4FMOD_RESULT@@PAW4FMOD_SPEAKERMODE@@@Z");
    f_Playing = (SysPInt_t)GetProcAddress(fx, "?getChannelsPlaying@System@FMOD@@QAG?AW4FMOD_RESULT@@PAH@Z");
    f_NumDrivers = (SysPInt_t)GetProcAddress(fx, "?getNumDrivers@System@FMOD@@QAG?AW4FMOD_RESULT@@PAH@Z");
    f_Info = (SysInfo_t)GetProcAddress(fx, "?getDriverInfo@System@FMOD@@QAG?AW4FMOD_RESULT@@HPADHPAUFMOD_GUID@@@Z");
    f_GetFmt = (SysGetFmt_t)GetProcAddress(fx, "?getSoftwareFormat@System@FMOD@@QAG?AW4FMOD_RESULT@@PAHPAW4FMOD_SOUND_FORMAT@@00PAW4FMOD_DSP_RESAMPLER@@0@Z");
    f_Clock = (SysClock_t)GetProcAddress(fx, "?getDSPClock@System@FMOD@@QAG?AW4FMOD_RESULT@@PAI0@Z");
    bool ok = HookImport(ev, "fmodex.dll", "?init@System@FMOD@@QAG?AW4FMOD_RESULT@@HIPAX@Z", (void*)Hook_Init, (void**)&o_Init);
    bool up = HookImport(ev, "fmodex.dll", "?update@System@FMOD@@QAG?AW4FMOD_RESULT@@XZ", (void*)Hook_Update, (void**)&o_Update);
    HookImport(exe, "fmodex.dll", "?setOutput@System@FMOD@@QAG?AW4FMOD_RESULT@@W4FMOD_OUTPUTTYPE@@@Z", (void*)Hook_SetOutput, (void**)&o_SetOutput);
    HookImport(exe, "fmodex.dll", "?setSpeakerMode@System@FMOD@@QAG?AW4FMOD_RESULT@@W4FMOD_SPEAKERMODE@@@Z", (void*)Hook_SetSpeakers, (void**)&o_SetSpeakers);
    HookImport(exe, "fmodex.dll", "?getNumDrivers@System@FMOD@@QAG?AW4FMOD_RESULT@@PAH@Z", (void*)Hook_NumDrivers, (void**)&o_NumDrivers);
    HookImport(exe, "fmodex.dll", "?getDriverCaps@System@FMOD@@QAG?AW4FMOD_RESULT@@HPAIPAH1PAW4FMOD_SPEAKERMODE@@@Z", (void*)Hook_Caps, (void**)&o_Caps);
    HookImport(exe, "fmodex.dll", "?setSoftwareFormat@System@FMOD@@QAG?AW4FMOD_RESULT@@HW4FMOD_SOUND_FORMAT@@HHW4FMOD_DSP_RESAMPLER@@@Z", (void*)Hook_SetFmt, (void**)&o_SetFmt);
    HookImport(exe, "fmodex.dll", "?setCallback@System@FMOD@@QAG?AW4FMOD_RESULT@@P6G?AW43@PAUFMOD_SYSTEM@@W4FMOD_SYSTEM_CALLBACKTYPE@@PAX2@Z@Z", (void*)Hook_SetCb, (void**)&o_SetCb);
    if (!o_SetOutput) o_SetOutput = (SysInt_t)GetProcAddress(fx, "?setOutput@System@FMOD@@QAG?AW4FMOD_RESULT@@W4FMOD_OUTPUTTYPE@@@Z");
    if (!o_SetSpeakers) o_SetSpeakers = (SysInt_t)GetProcAddress(fx, "?setSpeakerMode@System@FMOD@@QAG?AW4FMOD_RESULT@@W4FMOD_SPEAKERMODE@@@Z");
    if (!ok || !up) { Log("Sound: could not watch the sound engine"); return; }
    if (HANDLE t = CreateThread(nullptr, 0, WatchStart, nullptr, 0, nullptr)) CloseHandle(t);
}

// The settings panel: what the game's sound is doing.
const char* SoundStatus() {
    static char out[300];
    if (s_state == 2) snprintf(out, sizeof out, "No sound this run: the sound engine could not start (FMOD error %d). Start the game again.", s_initErr);
    else if (s_state != 1) snprintf(out, sizeof out, "The sound engine has not started.");
    else if (s_retries) snprintf(out, sizeof out, "Waiting for a sound device to play on.");
    else snprintf(out, sizeof out, "Playing on %.250s.", s_device[0] ? s_device : "the Windows default device");
    return out;
}

// Main thread: what the engine is doing, once it has had time to start (and again on the ship). Called twice a second
// apart: the first call notes the mixer's clock, the second says whether it moved.
void SoundEngineReport(int step) {
    static unsigned long long clock0; static bool said;
    if (s_state == 2) { if (!said) Log("Sound: no sound this run (the sound engine failed to start, FMOD error %d)", s_initErr); said = true; return; }
    if (s_state != 1 || !s_sys) { if (!said && step) Log("Sound: the sound engine has not started"); said = step; return; }
    unsigned hi = 0, lo = 0; if (f_Clock) f_Clock(s_sys, &hi, &lo); unsigned long long now = ((unsigned long long)hi << 32) | lo;
    if (!step) { clock0 = now; return; }
    int out = -1, spk = -1, rate = 0, fmt = 0, oc = 0, ic = 0, rs = 0, bits = 0, playing = -1;
    if (f_GetOutput) f_GetOutput(s_sys, &out); if (f_GetSpeakers) f_GetSpeakers(s_sys, &spk);
    if (f_GetFmt) f_GetFmt(s_sys, &rate, &fmt, &oc, &ic, &rs, &bits); if (f_Playing) f_Playing(s_sys, &playing);
    Log("Sound: the game plays on \"%s\" (%s, %s, %d Hz), %d sounds now, mixer %s", s_device, OutputName(out), SpeakerName(spk), rate, playing,
        now != clock0 ? "running" : "NOT running (the device takes no sound)");
}

#ifdef DIAG
// Test builds: "sound devices", "sound default N" (makes Windows' device N its default, through the interface the
// Sound control panel uses), "sound move".
struct IPolicyConfig : IUnknown {
    virtual HRESULT STDMETHODCALLTYPE GetMixFormat(LPCWSTR id, WAVEFORMATEX** f) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetDeviceFormat(LPCWSTR id, INT dflt, WAVEFORMATEX** f) = 0;
    virtual HRESULT STDMETHODCALLTYPE ResetDeviceFormat(LPCWSTR id) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetDeviceFormat(LPCWSTR id, WAVEFORMATEX* endpoint, WAVEFORMATEX* mix) = 0;
    virtual HRESULT STDMETHODCALLTYPE a4() = 0; virtual HRESULT STDMETHODCALLTYPE a5() = 0;
    virtual HRESULT STDMETHODCALLTYPE a6() = 0; virtual HRESULT STDMETHODCALLTYPE a7() = 0; virtual HRESULT STDMETHODCALLTYPE a8() = 0;
    virtual HRESULT STDMETHODCALLTYPE a9() = 0; virtual HRESULT STDMETHODCALLTYPE SetDefaultEndpoint(LPCWSTR id, ERole role) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetEndpointVisibility(LPCWSTR id, INT visible) = 0;
};
static void Rate(WAVEFORMATEX* f, DWORD rate) { f->nSamplesPerSec = rate; f->nAvgBytesPerSec = rate * f->nBlockAlign; }
static const GUID kClsidPolicy = { 0x870af99c, 0x171d, 0x4f9e, { 0xaf, 0x0d, 0xe6, 0x3d, 0xf4, 0x0c, 0x2b, 0xc9 } };
static const GUID kIidPolicy = { 0xf8679f50, 0x850a, 0x41cf, { 0x9c, 0x72, 0x43, 0x0f, 0x29, 0x02, 0x90, 0xc8 } };
// "sound record N": N seconds of what Windows sends to its default device (everything, the game included) into
// IronBrigadeSound.wav next to the game, recorded on a thread of its own.
#include <audioclient.h>
static DWORD WINAPI RecordThread(void* p) {
    int secs = (int)(uintptr_t)p; CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    IMMDeviceEnumerator* en = nullptr; IMMDevice* dev = nullptr; IAudioClient* ac = nullptr; IAudioCaptureClient* cc = nullptr; WAVEFORMATEX* wf = nullptr;
    char path[MAX_PATH]; snprintf(path, sizeof path, "%s\\IronBrigadeSound.wav", ModDir()); FILE* f = nullptr; unsigned long data = 0; HRESULT h = E_FAIL;
    if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, __uuidof(IMMDeviceEnumerator), (void**)&en)) &&
        SUCCEEDED(en->GetDefaultAudioEndpoint(eRender, eConsole, &dev)) && SUCCEEDED(dev->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, (void**)&ac)) &&
        SUCCEEDED(ac->GetMixFormat(&wf)) && SUCCEEDED(h = ac->Initialize(AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_LOOPBACK, 10000000, 0, wf, nullptr)) &&
        SUCCEEDED(h = ac->GetService(__uuidof(IAudioCaptureClient), (void**)&cc)) && (f = fopen(path, "wb"))) {
        unsigned long fmtLen = sizeof(WAVEFORMATEX) + wf->cbSize, zero = 0;
        fwrite("RIFF", 1, 4, f); fwrite(&zero, 4, 1, f); fwrite("WAVEfmt ", 1, 8, f); fwrite(&fmtLen, 4, 1, f); fwrite(wf, 1, fmtLen, f); fwrite("data", 1, 4, f); fwrite(&zero, 4, 1, f);
        ac->Start(); DWORD end = GetTickCount() + secs * 1000; unsigned long frames = 0;
        while ((LONG)(GetTickCount() - end) < 0) {
            Sleep(10); UINT32 n = 0;
            while (SUCCEEDED(cc->GetNextPacketSize(&n)) && n) {
                BYTE* d = nullptr; UINT32 got = 0; DWORD fl = 0; if (FAILED(cc->GetBuffer(&d, &got, &fl, nullptr, nullptr))) break;
                size_t bytes = (size_t)got * wf->nBlockAlign;
                if (fl & AUDCLNT_BUFFERFLAGS_SILENT) { static BYTE z[65536] = {}; for (size_t k = 0; k < bytes; k += sizeof z) fwrite(z, 1, bytes - k < sizeof z ? bytes - k : sizeof z, f); }
                else fwrite(d, 1, bytes, f);
                data += (unsigned long)bytes; frames += got; cc->ReleaseBuffer(got);
            }
        }
        ac->Stop(); unsigned long riff = 4 + 8 + fmtLen + 8 + data; fseek(f, 4, SEEK_SET); fwrite(&riff, 4, 1, f); fseek(f, 20 + fmtLen + 4, SEEK_SET); fwrite(&data, 4, 1, f); fclose(f);
        Log("sound: recorded %lu frames (%d s) at %lu Hz, %u channels into IronBrigadeSound.wav", frames, secs, (unsigned long)wf->nSamplesPerSec, wf->nChannels);
    } else Log("sound: could not record what goes to the default device (%08lx)", (unsigned long)h);
    if (wf) CoTaskMemFree(wf); if (cc) cc->Release(); if (ac) ac->Release(); if (dev) dev->Release(); if (en) en->Release();
    return 0;
}
static wchar_t s_hidden[512];             // the device "sound hide" hid, for "sound show"
static DWORD WINAPI ShowLater(void* ms) {
    Sleep((DWORD)(uintptr_t)ms); CoInitializeEx(nullptr, COINIT_MULTITHREADED); IPolicyConfig* pc = nullptr; HRESULT h = E_FAIL;
    for (int i = 0; i < 5 && FAILED(h); i++) { if (SUCCEEDED(CoCreateInstance(kClsidPolicy, nullptr, CLSCTX_ALL, kIidPolicy, (void**)&pc))) { h = pc->SetEndpointVisibility(s_hidden, TRUE); pc->Release(); } if (FAILED(h)) Sleep(500); }
    Log("test: the sound device is back (%08lx)", (unsigned long)h); return 0;
}
// With ibhidesound.txt (its text: how many ms) the default device is hidden just before the game counts its devices.
void SoundHideAtStart() {
    char f[MAX_PATH]; snprintf(f, sizeof f, "%s\\ibhidesound.txt", ModDir()); FILE* fp = fopen(f, "rb"); if (!fp) return;
    int ms = 2000; if (fscanf(fp, "%d", &ms) != 1) ms = 2000; fclose(fp); DeleteFileA(f);
    HRESULT ci = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    IMMDeviceEnumerator* en = nullptr; IMMDevice* dev = nullptr; LPWSTR id = nullptr; IPolicyConfig* pc = nullptr;
    if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, __uuidof(IMMDeviceEnumerator), (void**)&en)) &&
        SUCCEEDED(en->GetDefaultAudioEndpoint(eRender, eConsole, &dev)) && SUCCEEDED(dev->GetId(&id)) &&
        SUCCEEDED(CoCreateInstance(kClsidPolicy, nullptr, CLSCTX_ALL, kIidPolicy, (void**)&pc))) {
        wcsncpy(s_hidden, id, 511); HRESULT h = pc->SetEndpointVisibility(id, FALSE);
        Log("test: sound device hidden for %d ms (%08lx)", ms, (unsigned long)h);
        if (HANDLE t = CreateThread(nullptr, 0, ShowLater, (void*)(uintptr_t)ms, 0, nullptr)) CloseHandle(t);
    }
    if (pc) pc->Release(); if (id) CoTaskMemFree(id); if (dev) dev->Release(); if (en) en->Release();
    if (SUCCEEDED(ci)) CoUninitialize();
}
void SoundTest(const char* arg) {
    char what[16] = ""; int n = -1; sscanf(arg, "%15s %d", what, &n);
    if (!strcmp(what, "move")) { InterlockedExchange(&s_forceMove, 1); return; }
    if (!strcmp(what, "record")) { if (HANDLE t = CreateThread(nullptr, 0, RecordThread, (void*)(uintptr_t)(n > 0 && n <= 30 ? n : 6), 0, nullptr)) CloseHandle(t); return; }
    HRESULT ci = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    if (!strcmp(what, "channels")) SoundChannels(n == 1, true);
    if (!strcmp(what, "zero")) { s_zeroChannels = true; SoundChannels(false, true); s_zeroChannels = false; }
    if (!strcmp(what, "all")) {             // every playback device Windows knows, in any state, and what reaches the default one
        IMMDeviceEnumerator* e2 = nullptr; IMMDeviceCollection* col = nullptr; IMMDevice* def = nullptr; LPWSTR defId = nullptr;
        if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, __uuidof(IMMDeviceEnumerator), (void**)&e2))) {
            if (SUCCEEDED(e2->GetDefaultAudioEndpoint(eRender, eConsole, &def))) def->GetId(&defId);
            if (SUCCEEDED(e2->EnumAudioEndpoints(eRender, DEVICE_STATEMASK_ALL, &col))) { UINT c = 0; col->GetCount(&c);
                for (UINT i = 0; i < c; i++) { IMMDevice* d = nullptr; if (FAILED(col->Item(i, &d))) continue; LPWSTR id = nullptr; d->GetId(&id); DWORD st = 0; d->GetState(&st);
                    IPropertyStore* ps = nullptr; char name[256] = "?", form[256] = "";
                    if (SUCCEEDED(d->OpenPropertyStore(STGM_READ, &ps))) { PROPVARIANT v; PropVariantInit(&v);
                        if (SUCCEEDED(ps->GetValue(PKEY_Device_FriendlyName, &v)) && v.vt == VT_LPWSTR) WideCharToMultiByte(CP_ACP, 0, v.pwszVal, -1, name, sizeof name, nullptr, nullptr); PropVariantClear(&v);
                        static const PROPERTYKEY kForm = { { 0x1da5d803, 0xd492, 0x4edd, { 0x8c, 0x23, 0xe0, 0xc0, 0xff, 0xee, 0x7f, 0x0e } }, 0 };
                        if (SUCCEEDED(ps->GetValue(kForm, &v)) && v.vt == VT_UI4) snprintf(form, sizeof form, " form %lu", (unsigned long)v.ulVal); PropVariantClear(&v);
                        ps->Release(); }
                    Log("sound: device \"%s\" state %lu%s%s", name, (unsigned long)st, form, id && defId && !wcscmp(id, defId) ? " (DEFAULT)" : "");
                    if (id) CoTaskMemFree(id); d->Release(); }
                col->Release(); }
            if (def) { IAudioEndpointVolume* ev = nullptr; struct IMeter2 : IUnknown { virtual HRESULT STDMETHODCALLTYPE GetPeakValue(float*) = 0; }* m = nullptr;
                static const GUID kIidMeter2 = { 0xC02216F6, 0x8C67, 0x4B5B, { 0x9D, 0x00, 0xD0, 0x08, 0xE7, 0x3E, 0x00, 0x64 } };
                float vol = -1, top = 0; BOOL mute = FALSE; UINT chans = 0;
                if (SUCCEEDED(def->Activate(__uuidof(IAudioEndpointVolume), CLSCTX_ALL, nullptr, (void**)&ev))) { ev->GetMasterVolumeLevelScalar(&vol); ev->GetMute(&mute); ev->GetChannelCount(&chans); ev->Release(); }
                if (SUCCEEDED(def->Activate(kIidMeter2, CLSCTX_ALL, nullptr, (void**)&m))) { for (int k = 0; k < 20; k++) { float pk = 0; m->GetPeakValue(&pk); if (pk > top) top = pk; Sleep(50); } m->Release(); }
                Log("sound: default device volume %d%%%s, %u channels, loudest level leaving Windows for it in 1 s: %.3f", (int)(vol * 100 + 0.5f), mute ? " MUTED" : "", chans, top);
                def->Release(); }
            if (defId) CoTaskMemFree(defId); e2->Release(); }
    }
    char sub[64] = ""; sscanf(arg, "%*s %63s", sub);
    if (!strcmp(what, "show") && sub[0]) {        // "sound show PG42UQ": a disabled device with that in its name, shown again
        IMMDeviceEnumerator* e2 = nullptr; IMMDeviceCollection* dis = nullptr;
        if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, __uuidof(IMMDeviceEnumerator), (void**)&e2)) && SUCCEEDED(e2->EnumAudioEndpoints(eRender, DEVICE_STATE_DISABLED, &dis))) {
            UINT c = 0; dis->GetCount(&c);
            for (UINT i = 0; i < c; i++) { IMMDevice* d = nullptr; if (FAILED(dis->Item(i, &d))) continue; LPWSTR id = nullptr; d->GetId(&id); IPropertyStore* ps = nullptr; char name[256] = "";
                if (SUCCEEDED(d->OpenPropertyStore(STGM_READ, &ps))) { PROPVARIANT v; PropVariantInit(&v); if (SUCCEEDED(ps->GetValue(PKEY_Device_FriendlyName, &v)) && v.vt == VT_LPWSTR) WideCharToMultiByte(CP_ACP, 0, v.pwszVal, -1, name, sizeof name, nullptr, nullptr); PropVariantClear(&v); ps->Release(); }
                if (id && strstr(name, sub)) { IPolicyConfig* pc = nullptr; HRESULT h = CoCreateInstance(kClsidPolicy, nullptr, CLSCTX_ALL, kIidPolicy, (void**)&pc); if (SUCCEEDED(h)) { h = pc->SetEndpointVisibility(id, TRUE); pc->Release(); } Log("sound: \"%s\" shown again (%08lx)", name, (unsigned long)h); }
                if (id) CoTaskMemFree(id); d->Release(); }
        }
        if (dis) dis->Release(); if (e2) e2->Release();
    }
    if (!strcmp(what, "show") && !sub[0] && s_hidden[0]) { IPolicyConfig* pc = nullptr; HRESULT h = CoCreateInstance(kClsidPolicy, nullptr, CLSCTX_ALL, kIidPolicy, (void**)&pc);
        if (SUCCEEDED(h)) { h = pc->SetEndpointVisibility(s_hidden, TRUE); pc->Release(); } Log("sound: hidden device shown again (%08lx)", (unsigned long)h); }
    IMMDeviceEnumerator* en = nullptr; IMMDeviceCollection* all = nullptr;
    if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, __uuidof(IMMDeviceEnumerator), (void**)&en)) &&
        SUCCEEDED(en->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &all))) {
        UINT c = 0; all->GetCount(&c);
        for (UINT i = 0; i < c; i++) {
            IMMDevice* d = nullptr; if (FAILED(all->Item(i, &d))) continue;
            LPWSTR id = nullptr; d->GetId(&id); IPropertyStore* ps = nullptr; char name[256] = "?";
            if (SUCCEEDED(d->OpenPropertyStore(STGM_READ, &ps))) { PROPVARIANT v; PropVariantInit(&v);
                if (SUCCEEDED(ps->GetValue(PKEY_Device_FriendlyName, &v)) && v.vt == VT_LPWSTR) WideCharToMultiByte(CP_ACP, 0, v.pwszVal, -1, name, sizeof name, nullptr, nullptr);
                PropVariantClear(&v); ps->Release(); }
            if (!strcmp(what, "devices")) Log("sound: Windows device %u \"%s\"", i, name);
            if (!strcmp(what, "format") && (int)i == n && id) {        // the device's rate changed and put back, as the Sound control panel does
                IPolicyConfig* pc = nullptr; WAVEFORMATEX *dev = nullptr, *mix = nullptr;
                if (SUCCEEDED(CoCreateInstance(kClsidPolicy, nullptr, CLSCTX_ALL, kIidPolicy, (void**)&pc)) && SUCCEEDED(pc->GetDeviceFormat(id, FALSE, &dev)) && SUCCEEDED(pc->GetMixFormat(id, &mix))) {
                    size_t dn = sizeof(WAVEFORMATEX) + dev->cbSize, mn = sizeof(WAVEFORMATEX) + mix->cbSize; DWORD was = dev->nSamplesPerSec, other = was == 48000 ? 44100 : 48000;
                    WAVEFORMATEX* d2 = (WAVEFORMATEX*)malloc(dn); WAVEFORMATEX* m2 = (WAVEFORMATEX*)malloc(mn); memcpy(d2, dev, dn); memcpy(m2, mix, mn); Rate(d2, other); Rate(m2, other);
                    HRESULT h1 = pc->SetDeviceFormat(id, d2, m2); Sleep(1500); HRESULT h2 = pc->SetDeviceFormat(id, dev, mix);
                    Log("sound: \"%s\" set to %lu Hz (%08lx), back to %lu Hz (%08lx)", name, other, (unsigned long)h1, was, (unsigned long)h2);
                    free(d2); free(m2);
                } else Log("sound: could not read the format of \"%s\"", name);
                if (dev) CoTaskMemFree(dev); if (mix) CoTaskMemFree(mix); if (pc) pc->Release();
            }
            if (!strcmp(what, "hide") && (int)i == n && id) {          // the device goes away for 2 s and comes back, as a monitor's sound does
                IPolicyConfig* pc = nullptr;
                if (SUCCEEDED(CoCreateInstance(kClsidPolicy, nullptr, CLSCTX_ALL, kIidPolicy, (void**)&pc))) {
                    wcsncpy(s_hidden, id, 511); HRESULT h1 = pc->SetEndpointVisibility(id, FALSE); Sleep(2000); HRESULT h2 = pc->SetEndpointVisibility(id, TRUE);
                    if (FAILED(h2)) { Sleep(500); h2 = pc->SetEndpointVisibility(id, TRUE); }
                    Log("sound: \"%s\" hidden (%08lx) and back (%08lx)", name, (unsigned long)h1, (unsigned long)h2); pc->Release(); }
            }
            if (!strcmp(what, "default") && (int)i == n && id) {
                IPolicyConfig* pc = nullptr; HRESULT h = CoCreateInstance(kClsidPolicy, nullptr, CLSCTX_ALL, kIidPolicy, (void**)&pc);
                if (SUCCEEDED(h)) { h = pc->SetDefaultEndpoint(id, eConsole); pc->SetDefaultEndpoint(id, eMultimedia); pc->Release(); }
                Log("sound: made \"%s\" the Windows default (%08lx)", name, (unsigned long)h);
            }
            if (id) CoTaskMemFree(id); d->Release();
        }
    }
    if (all) all->Release(); if (en) en->Release();
    if (SUCCEEDED(ci)) CoUninitialize();
}
#endif
