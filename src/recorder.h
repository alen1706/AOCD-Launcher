// ANTI OCD built-in recorder (beta)
//
//   video: the game's own window (Windows.Graphics.Capture - wherever it is, even behind other windows);
//          the whole monitor (DXGI Desktop Duplication) if window capture isn't possible, and for the settings test
//          -> D3D11 video processor (scale + RGB to NV12, on the GPU)
//          -> Media Foundation H.264 encoder (the GPU's own: NVENC / AMF / Quick Sync; software as fallback)
//   audio: the game's own sound only (WASAPI process loopback, Windows 10 2004+) + microphone
//          -> mixed on one clock with the video -> AAC
//   file:  .mp4 written by the Media Foundation sink writer
//
// Everything runs on one thread per recording. The rest of ANTI OCD only calls Start / SetPaused / Stop.
#pragma once
#include <windows.h>
#include <d3d11.h>
#include <d3d11_1.h>
#include <dxgi1_2.h>
#include <dxgi1_5.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mferror.h>
#include <codecapi.h>
#include <strmif.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <mmreg.h>
#include <ksmedia.h>
#include <mmsystem.h>
#include <functiondiscoverykeys_devpkey.h>
#include <tlhelp32.h>
#include <wrl/client.h>
#include <atomic>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#include <cmath>
#include <algorithm>
#include <hstring.h>
#include "wgc.h"

namespace rec {
using Microsoft::WRL::ComPtr;

// ---- process loopback (not in MinGW's headers) ----
enum AC_ACTIVATION_TYPE { AC_ACT_DEFAULT = 0, AC_ACT_PROCESS_LOOPBACK = 1 };
enum AC_LOOPBACK_MODE { AC_INCLUDE_TREE = 0, AC_EXCLUDE_TREE = 1 };
struct AC_PROCESS_LOOPBACK_PARAMS { DWORD TargetProcessId; AC_LOOPBACK_MODE ProcessLoopbackMode; };
struct AC_ACTIVATION_PARAMS { AC_ACTIVATION_TYPE ActivationType; AC_PROCESS_LOOPBACK_PARAMS ProcessLoopbackParams; };

static const int kRate = 48000;     // everything is mixed at 48 kHz stereo
static const GUID kIID_ICodecAPI = {0x901db4c7, 0x31ce, 0x41a2, {0x85, 0xdc, 0x8f, 0xa0, 0xbf, 0x41, 0xb8, 0xda}};
static const PROPERTYKEY kPKEY_FriendlyName = {{0xa45c254e, 0xdf1c, 0x4efd, {0x80, 0x20, 0x67, 0xd1, 0x46, 0xa8, 0x50, 0xe0}}, 14};
//     // everything is mixed at 48 kHz stereo

struct Config {
    std::wstring path;              // output .mp4
    std::wstring exeName;           // game exe file name (lower case); empty = test mode
    int   outHeight = 1080;         // 0 = native
    int   fps = 60;
    int   bitrateMbps = 20;
    bool  gameAudio = true;
    bool  mic = true;
    std::wstring micId;             // empty = default microphone
    float gameVol = 1.0f, micVol = 1.0f;
    bool  testAllAudio = false;     // test mode: every sound except ANTI OCD's own
    HMONITOR monitor = nullptr;     // test mode: which monitor
    HWND window = nullptr;          // test mode: record this window (ANTI OCD's own), the way games are recorded
    // encoding
    int   codec = -1;               // -1 auto (H.264: plays everywhere), 0 H.264, 1 HEVC, 2 AV1
    int   rc = 1;                   // 0 constant quality, 1 variable bitrate (cap), 2 constant bitrate
    int   quality = 70;             // constant quality: 0..100
    int   speed = 2;                // encoder preset: 0 speed, 1 balanced, 2 quality
    int   gopSec = 2;               // keyframe every N seconds
    int   audioKbps = 160;
};

enum { CODEC_H264 = 0, CODEC_HEVC = 1, CODEC_AV1 = 2 };
inline const char* CodecName(int c) { return c == CODEC_AV1 ? "AV1" : c == CODEC_HEVC ? "HEVC" : "H.264"; }
inline const GUID& CodecGuid(int c) { return c == CODEC_AV1 ? MFVideoFormat_AV1 : c == CODEC_HEVC ? MFVideoFormat_HEVC : MFVideoFormat_H264; }

// Which video encoders the graphics card has (hardware Media Foundation encoders). bit 0 H.264, 1 HEVC, 2 AV1
struct HwInfo { int mask = 0; std::wstring names[3]; };
inline HwInfo DetectHwEncoders() {
    HwInfo h;
    MFStartup(MF_VERSION, MFSTARTUP_FULL);
    for (int c = 0; c < 3; c++) {
        MFT_REGISTER_TYPE_INFO out{MFMediaType_Video, CodecGuid(c)};
        IMFActivate** acts = nullptr; UINT32 n = 0;
        if (SUCCEEDED(MFTEnumEx(MFT_CATEGORY_VIDEO_ENCODER, MFT_ENUM_FLAG_HARDWARE | MFT_ENUM_FLAG_SORTANDFILTER, nullptr, &out, &acts, &n)) && n) {
            h.mask |= 1 << c;
            WCHAR* name = nullptr; UINT32 len = 0;
            if (SUCCEEDED(acts[0]->GetAllocatedString(MFT_FRIENDLY_NAME_Attribute, &name, &len)) && name) { h.names[c] = name; CoTaskMemFree(name); }
        }
        for (UINT32 i = 0; i < n; i++) acts[i]->Release();
        CoTaskMemFree(acts);
    }
    MFShutdown();
    return h;
}

struct Stats {
    std::atomic<int64_t> frames{0}, dropped{0};
    std::atomic<bool> hardware{false}, gameAudioOn{false}, micOn{false};
    std::atomic<bool> waiting{false};          // game mode: waiting for the game's window to appear
    std::atomic<int>  source{0};               // 1 the game's window, 2 a whole monitor
    std::mutex mx; std::string encoding;     // e.g. "HEVC on the GPU, constant quality 70"
    std::string Encoding() { std::lock_guard<std::mutex> lk(mx); return encoding; }
};

inline int64_t Qpc100ns() {
    static LARGE_INTEGER f = [] { LARGE_INTEGER x; QueryPerformanceFrequency(&x); return x; }();
    LARGE_INTEGER c; QueryPerformanceCounter(&c);
    return (int64_t)((double)c.QuadPart * 1e7 / (double)f.QuadPart);
}

inline std::string Hr(HRESULT hr) { char b[32]; snprintf(b, sizeof(b), "0x%08lX", (unsigned long)hr); return b; }
inline std::string Narrow(const std::wstring& w) {
    if (w.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s(n, 0); WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), &s[0], n, nullptr, nullptr); return s;
}

// ---------------------------------------------------------------------------------------------
// Microphones for the settings list
struct Device { std::wstring id, name; };
inline std::vector<Device> ListMics() {
    std::vector<Device> out;
    ComPtr<IMMDeviceEnumerator> en;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&en)))) return out;
    ComPtr<IMMDeviceCollection> col;
    if (FAILED(en->EnumAudioEndpoints(eCapture, DEVICE_STATE_ACTIVE, &col))) return out;
    UINT n = 0; col->GetCount(&n);
    for (UINT i = 0; i < n; i++) {
        ComPtr<IMMDevice> d; if (FAILED(col->Item(i, &d))) continue;
        LPWSTR id = nullptr; d->GetId(&id);
        ComPtr<IPropertyStore> ps; std::wstring name;
        if (SUCCEEDED(d->OpenPropertyStore(STGM_READ, &ps))) {
            PROPVARIANT v; PropVariantInit(&v);
            if (SUCCEEDED(ps->GetValue(kPKEY_FriendlyName, &v)) && v.vt == VT_LPWSTR) name = v.pwszVal;
            PropVariantClear(&v);
        }
        if (id) { out.push_back({id, name.empty() ? std::wstring(id) : name}); CoTaskMemFree(id); }
    }
    return out;
}

// ---------------------------------------------------------------------------------------------
// Audio mixer: every source writes into one ring buffer at the position its timestamp says
class Mixer {
public:
    struct Src { int64_t next = -1; };
    Mixer() : ring_(kCap * 2, 0.0f) {}
    void Reset(int64_t pos) { std::lock_guard<std::mutex> lk(mx_); std::fill(ring_.begin(), ring_.end(), 0.0f); written_ = pos; }
    // expected = where (in 48 kHz frames on the recording's timeline) this packet's first frame belongs
    void Add(Src& s, int64_t expected, const float* st, int n, float gain) {
        std::lock_guard<std::mutex> lk(mx_);
        if (s.next < 0 || std::llabs(expected - s.next) > kRate / 20) s.next = expected;   // re-anchor after >50 ms drift / gaps
        for (int i = 0; i < n; i++) {
            int64_t p = s.next + i;
            if (p < written_) continue;               // too late, already written out
            if (p >= written_ + kCap) break;          // too far ahead (shouldn't happen)
            size_t k = (size_t)(p % kCap) * 2;
            ring_[k] += st[i * 2] * gain; ring_[k + 1] += st[i * 2 + 1] * gain;
        }
        s.next += n;
    }
    // Takes everything before `upto` out as 16-bit stereo
    int64_t Take(int64_t upto, std::vector<int16_t>& out) {
        std::lock_guard<std::mutex> lk(mx_);
        int64_t from = written_;
        if (upto <= from) { out.clear(); return from; }
        if (upto - from > kCap) from = upto - kCap;
        out.resize((size_t)(upto - from) * 2);
        for (int64_t p = from; p < upto; p++) {
            size_t k = (size_t)(p % kCap) * 2, o = (size_t)(p - from) * 2;
            for (int c = 0; c < 2; c++) {
                float v = ring_[k + c] * 32767.0f;
                out[o + c] = (int16_t)std::clamp(v, -32768.0f, 32767.0f);
                ring_[k + c] = 0.0f;
            }
        }
        written_ = upto;
        return from;
    }
    int64_t Written() { std::lock_guard<std::mutex> lk(mx_); return written_; }
private:
    static const int64_t kCap = kRate * 4;
    std::mutex mx_;
    std::vector<float> ring_;
    int64_t written_ = 0;
};

// ---------------------------------------------------------------------------------------------
// Process-loopback activation needs an (agile) completion handler
class ActivateHandler : public IActivateAudioInterfaceCompletionHandler, public IAgileObject {
public:
    HANDLE done = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    HRESULT result = E_FAIL;
    ComPtr<IAudioClient> client;
    virtual ~ActivateHandler() { CloseHandle(done); }
    STDMETHODIMP QueryInterface(REFIID riid, void** pp) override {
        if (riid == __uuidof(IUnknown) || riid == __uuidof(IActivateAudioInterfaceCompletionHandler)) *pp = static_cast<IActivateAudioInterfaceCompletionHandler*>(this);
        else if (riid == __uuidof(IAgileObject)) *pp = static_cast<IAgileObject*>(this);
        else { *pp = nullptr; return E_NOINTERFACE; }
        AddRef(); return S_OK;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return InterlockedIncrement(&ref_); }
    STDMETHODIMP_(ULONG) Release() override { ULONG r = InterlockedDecrement(&ref_); if (!r) delete this; return r; }
    STDMETHODIMP ActivateCompleted(IActivateAudioInterfaceAsyncOperation* op) override {
        HRESULT hr = E_FAIL; ComPtr<IUnknown> u;
        if (SUCCEEDED(op->GetActivateResult(&hr, &u)) && SUCCEEDED(hr) && u) hr = u.As(&client);
        result = hr; SetEvent(done); return S_OK;
    }
private:
    LONG ref_ = 1;
};

// One audio input (game loopback or microphone) on its own thread
class AudioSource {
public:
    std::function<void(const std::string&)> log;
    std::function<bool()> paused;
    std::function<int64_t(int64_t)> toTimeline;   // QPC (100 ns) -> recording timeline (100 ns)
    Mixer* mixer = nullptr;
    float gain = 1.0f;
    std::string label;

    // game: process loopback of pid's process tree (exclude = everything BUT that tree)
    bool StartLoopback(DWORD pid, bool exclude) {
        AC_ACTIVATION_PARAMS p{}; p.ActivationType = AC_ACT_PROCESS_LOOPBACK;
        p.ProcessLoopbackParams.TargetProcessId = pid;
        p.ProcessLoopbackParams.ProcessLoopbackMode = exclude ? AC_EXCLUDE_TREE : AC_INCLUDE_TREE;
        PROPVARIANT pv; PropVariantInit(&pv);
        pv.vt = VT_BLOB; pv.blob.cbSize = sizeof(p); pv.blob.pBlobData = (BYTE*)&p;
        auto* h = new ActivateHandler();
        ComPtr<IActivateAudioInterfaceAsyncOperation> op;
        HRESULT hr = ActivateAudioInterfaceAsync(L"VAD\\Process_Loopback", __uuidof(IAudioClient), &pv, h, &op);
        if (SUCCEEDED(hr)) { WaitForSingleObject(h->done, 5000); hr = h->result; }
        ComPtr<IAudioClient> c = h->client;
        h->Release();
        if (FAILED(hr) || !c) { log(label + ": process audio capture not available (" + Hr(hr) + ") - needs Windows 10 2004 or newer"); return false; }
        WAVEFORMATEX wf{}; wf.wFormatTag = WAVE_FORMAT_PCM; wf.nChannels = 2; wf.nSamplesPerSec = kRate; wf.wBitsPerSample = 16;
        wf.nBlockAlign = 4; wf.nAvgBytesPerSec = kRate * 4;
        hr = c->Initialize(AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_LOOPBACK | AUDCLNT_STREAMFLAGS_EVENTCALLBACK | AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM,
                           2000000, 0, &wf, nullptr);
        if (FAILED(hr)) { log(label + ": Initialize failed " + Hr(hr)); return false; }
        SetFormat(&wf);
        return Run(c);
    }
    bool StartMic(const std::wstring& id) {
        ComPtr<IMMDeviceEnumerator> en; ComPtr<IMMDevice> dev;
        if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&en)))) return false;
        HRESULT hr = id.empty() ? en->GetDefaultAudioEndpoint(eCapture, eConsole, &dev) : en->GetDevice(id.c_str(), &dev);
        if (FAILED(hr) && !id.empty()) { log(label + ": chosen microphone not found, using the default one"); hr = en->GetDefaultAudioEndpoint(eCapture, eConsole, &dev); }
        if (FAILED(hr)) { log(label + ": no microphone (" + Hr(hr) + ")"); return false; }
        ComPtr<IAudioClient> c;
        if (FAILED(hr = dev->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, (void**)c.GetAddressOf()))) { log(label + ": activate failed " + Hr(hr)); return false; }
        // Ask Windows to hand us 48 kHz stereo; if it won't, take the device's own format and convert here
        WAVEFORMATEX wf{}; wf.wFormatTag = WAVE_FORMAT_PCM; wf.nChannels = 2; wf.nSamplesPerSec = kRate; wf.wBitsPerSample = 16;
        wf.nBlockAlign = 4; wf.nAvgBytesPerSec = kRate * 4;
        const DWORD conv = AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | 0x08000000 /*SRC_DEFAULT_QUALITY*/;
        hr = c->Initialize(AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_EVENTCALLBACK | conv, 2000000, 0, &wf, nullptr);
        if (SUCCEEDED(hr)) SetFormat(&wf);
        else {
            c.Reset();
            if (FAILED(dev->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, (void**)c.GetAddressOf()))) return false;
            WAVEFORMATEX* mf = nullptr;
            if (FAILED(c->GetMixFormat(&mf))) return false;
            hr = c->Initialize(AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_EVENTCALLBACK, 2000000, 0, mf, nullptr);
            if (SUCCEEDED(hr)) SetFormat(mf);
            CoTaskMemFree(mf);
            if (FAILED(hr)) { log(label + ": Initialize failed " + Hr(hr)); return false; }
        }
        return Run(c);
    }
    void Stop() {
        quit_ = true;
        if (th_.joinable()) th_.join();
        quit_ = false;
    }
    bool Alive() const { return th_.joinable() && !dead_; }
    ~AudioSource() { Stop(); }

private:
    std::thread th_;
    std::atomic<bool> quit_{false}, dead_{false};
    Mixer::Src slot_;
    // input format
    int ch_ = 2, rate_ = kRate, bits_ = 16; bool float_ = false;
    double frac_ = 0.0; float prevL_ = 0, prevR_ = 0;    // resampler state

    void SetFormat(const WAVEFORMATEX* f) {
        ch_ = f->nChannels; rate_ = (int)f->nSamplesPerSec; bits_ = f->wBitsPerSample;
        float_ = f->wFormatTag == WAVE_FORMAT_IEEE_FLOAT;
        if (f->wFormatTag == WAVE_FORMAT_EXTENSIBLE && f->cbSize >= 22) {
            auto* x = (const WAVEFORMATEXTENSIBLE*)f;
            float_ = memcmp(&x->SubFormat, &KSDATAFORMAT_SUBTYPE_IEEE_FLOAT, sizeof(GUID)) == 0;
            if (x->Samples.wValidBitsPerSample) bits_ = f->wBitsPerSample;
        }
        log(label + Fmtf(": %d Hz, %d ch, %d-bit %s", rate_, ch_, bits_, float_ ? "float" : "PCM"));
    }
    static std::string Fmtf(const char* f, int a, int b, int c, const char* d) { char buf[128]; snprintf(buf, sizeof(buf), f, a, b, c, d); return buf; }

    float Sample(const BYTE* p) const {
        if (float_) return bits_ == 64 ? (float)*(const double*)p : *(const float*)p;
        switch (bits_) {
        case 8:  return ((int)*p - 128) / 128.0f;
        case 16: return *(const int16_t*)p / 32768.0f;
        case 24: { int v = (p[0] << 8) | (p[1] << 16) | (p[2] << 24); return (v >> 8) / 8388608.0f; }
        case 32: return *(const int32_t*)p / 2147483648.0f;
        }
        return 0.0f;
    }

    bool Run(ComPtr<IAudioClient> c) {
        HANDLE ev = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        ComPtr<IAudioCaptureClient> cap;
        HRESULT hr = c->SetEventHandle(ev);
        if (SUCCEEDED(hr)) hr = c->GetService(IID_PPV_ARGS(&cap));
        if (SUCCEEDED(hr)) hr = c->Start();
        if (FAILED(hr)) { CloseHandle(ev); log(label + ": start failed " + Hr(hr)); return false; }
        dead_ = false;
        th_ = std::thread([this, c, cap, ev]() {
            CoInitializeEx(nullptr, COINIT_MULTITHREADED);
            std::vector<float> st;
            int bpf = ch_ * (bits_ / 8);
            while (!quit_) {
                WaitForSingleObject(ev, 100);
                for (;;) {
                    BYTE* data = nullptr; UINT32 n = 0; DWORD flags = 0; UINT64 pos = 0, qpc = 0;
                    HRESULT h = cap->GetBuffer(&data, &n, &flags, &pos, &qpc);
                    if (h == AUDCLNT_S_BUFFER_EMPTY || n == 0) { if (SUCCEEDED(h) && n == 0 && h != AUDCLNT_S_BUFFER_EMPTY) cap->ReleaseBuffer(0); break; }
                    if (FAILED(h)) { log(label + ": capture error " + Hr(h)); dead_ = true; break; }
                    if (!paused()) {
                        // to 48 kHz stereo float
                        bool silent = (flags & AUDCLNT_BUFFERFLAGS_SILENT) != 0;
                        st.clear();
                        if (rate_ == kRate) {
                            st.resize((size_t)n * 2);
                            for (UINT32 i = 0; i < n; i++) {
                                const BYTE* f = data + (size_t)i * bpf;
                                float l = silent ? 0.f : Sample(f), r = silent ? 0.f : (ch_ > 1 ? Sample(f + bits_ / 8) : l);
                                st[i * 2] = l; st[i * 2 + 1] = r;
                            }
                        } else {
                            double step = (double)rate_ / kRate;
                            for (UINT32 i = 0; i < n; i++) {
                                const BYTE* f = data + (size_t)i * bpf;
                                float l = silent ? 0.f : Sample(f), r = silent ? 0.f : (ch_ > 1 ? Sample(f + bits_ / 8) : l);
                                while (frac_ < 1.0) {
                                    st.push_back(prevL_ + (l - prevL_) * (float)frac_);
                                    st.push_back(prevR_ + (r - prevR_) * (float)frac_);
                                    frac_ += step;
                                }
                                frac_ -= 1.0; prevL_ = l; prevR_ = r;
                            }
                        }
                        int64_t t = (qpc && (flags & AUDCLNT_BUFFERFLAGS_TIMESTAMP_ERROR) == 0) ? (int64_t)qpc : Qpc100ns() - (int64_t)n * 10000000 / rate_;
                        int64_t tl = toTimeline(t);
                        mixer->Add(slot_, tl * kRate / 10000000, st.data(), (int)(st.size() / 2), gain);
                    } else slot_.next = -1;
                    cap->ReleaseBuffer(n);
                }
                if (dead_) break;
            }
            c->Stop();
            CloseHandle(ev);
            CoUninitialize();
        });
        log(label + ": capturing");
        return true;
    }
};

// ---------------------------------------------------------------------------------------------
// A popup to draw into the video: premultiplied BGRA, how far it's in (0..1), which corner
struct OvlShot { std::vector<uint32_t> px; int w = 0, h = 0; float k = 0; int corner = 0, margin = 0; uint64_t serial = 0; };

class Recorder {
public:
    // Fills `o` when a popup is showing right now (px only re-copied when its serial changed); false = nothing to draw
    std::function<bool(OvlShot&)> overlay;
    std::function<void(const std::string&)> log;
    std::function<void()> onStarted;                               // first frame written
    std::function<void(const std::string&)> onFailed;              // couldn't start (file deleted)
    std::function<void(const std::wstring&, int64_t)> onFinished;  // path, seconds recorded
    Stats stats;

    bool Running() const { return th_.joinable() && !finished_; }
    void Start(const Config& c) {
        cfg_ = c; stop_ = false; paused_ = false; finished_ = false;
        th_ = std::thread([this] { Thread(); });
    }
    void SetPaused(bool p) {
        std::lock_guard<std::mutex> lk(pmx_);
        if (p == paused_) return;
        int64_t now = Qpc100ns();
        if (p) pausedAt_ = now; else pausedTotal_ += now - pausedAt_;
        paused_ = p;
    }
    bool Paused() { std::lock_guard<std::mutex> lk(pmx_); return paused_; }
    void RequestStop() { stop_ = true; }
    void Join() { if (th_.joinable()) th_.join(); }
    ~Recorder() { stop_ = true; Join(); }

private:
    Config cfg_;
    std::thread th_;
    std::atomic<bool> stop_{false}, finished_{false};
    std::mutex pmx_;
    bool paused_ = false;
    int64_t start_ = 0, pausedAt_ = 0, pausedTotal_ = 0;

    // D3D
    ComPtr<ID3D11Device> dev_; ComPtr<ID3D11DeviceContext> ctx_;
    ComPtr<IDXGIAdapter1> adapter_;
    ComPtr<IDXGIOutput1> output_; HMONITOR mon_ = nullptr;
    ComPtr<IDXGIOutputDuplication> dupl_;
    ComPtr<ID3D11Texture2D> desk_; UINT deskW_ = 0, deskH_ = 0; DXGI_FORMAT deskFmt_ = DXGI_FORMAT_UNKNOWN;
    ComPtr<ID3D11VideoDevice> vdev_; ComPtr<ID3D11VideoContext> vctx_;
    ComPtr<ID3D11VideoProcessorEnumerator> venum_; ComPtr<ID3D11VideoProcessor> vp_;
    ComPtr<ID3D11VideoProcessorInputView> vin_;
    std::vector<ComPtr<ID3D11Texture2D>> pool_; std::vector<ComPtr<ID3D11VideoProcessorOutputView>> vout_; size_t poolIdx_ = 0;
    ComPtr<ID3D11Texture2D> staging_;
    UINT outW_ = 0, outH_ = 0;
    // MF
    ComPtr<IMFDXGIDeviceManager> mgr_; UINT resetToken_ = 0;
    ComPtr<IMFSinkWriter> sw_; DWORD vStream_ = 0, aStream_ = 0;
    bool hw_ = false;
    // audio
    Mixer mixer_;
    AudioSource game_, mic_;
    DWORD gamePid_ = 0; HANDLE gameProc_ = nullptr; int gameAudioFails_ = 0; bool audioWarned_ = false;

    int64_t Timeline(int64_t qpc) { std::lock_guard<std::mutex> lk(pmx_); return qpc - start_ - pausedTotal_; }
    void L(const std::string& s) { if (log) log(s); }

    // ---- finding the game ----
    std::vector<DWORD> GamePids() {
        std::vector<DWORD> pids;
        if (cfg_.exeName.empty()) return pids;
        HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
        if (snap == INVALID_HANDLE_VALUE) return pids;
        PROCESSENTRY32W pe{}; pe.dwSize = sizeof(pe);
        for (BOOL ok = Process32FirstW(snap, &pe); ok; ok = Process32NextW(snap, &pe)) {
            std::wstring n = pe.szExeFile; for (auto& ch : n) ch = towlower(ch);
            if (n == cfg_.exeName) pids.push_back(pe.th32ProcessID);
        }
        CloseHandle(snap);
        return pids;
    }
    HWND GameWindow(const std::vector<DWORD>& pids, DWORD* pidOut) {
        struct C { const std::vector<DWORD>* pids; HWND best = nullptr; LONGLONG area = 0; DWORD pid = 0; } c{&pids};
        EnumWindows([](HWND h, LPARAM lp) -> BOOL {
            auto* c = (C*)lp;
            if (!IsWindowVisible(h) || GetWindow(h, GW_OWNER) || IsIconic(h)) return TRUE;
            DWORD pid = 0; GetWindowThreadProcessId(h, &pid);
            if (std::find(c->pids->begin(), c->pids->end(), pid) == c->pids->end()) return TRUE;
            RECT r; GetWindowRect(h, &r);
            LONGLONG a = (LONGLONG)(r.right - r.left) * (r.bottom - r.top);
            if (a > c->area) { c->area = a; c->best = h; c->pid = pid; }
            return TRUE;
        }, (LPARAM)&c);
        if (pidOut) *pidOut = c.pid;
        return c.best;
    }

    // ---- D3D / duplication ----
    bool FindOutput(HMONITOR m, ComPtr<IDXGIAdapter1>& adOut, ComPtr<IDXGIOutput1>& outOut) {
        ComPtr<IDXGIFactory1> f;
        if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&f)))) return false;
        ComPtr<IDXGIAdapter1> ad;
        for (UINT i = 0; f->EnumAdapters1(i, &ad) != DXGI_ERROR_NOT_FOUND; i++, ad.Reset()) {
            ComPtr<IDXGIOutput> o;
            for (UINT k = 0; ad->EnumOutputs(k, &o) != DXGI_ERROR_NOT_FOUND; k++, o.Reset()) {
                DXGI_OUTPUT_DESC d; o->GetDesc(&d);
                if (d.Monitor == m || !m) { adOut = ad; o.As(&outOut); return outOut != nullptr; }
            }
        }
        return false;
    }
    bool CreateDevice() {
        UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT | D3D11_CREATE_DEVICE_VIDEO_SUPPORT;
        D3D_FEATURE_LEVEL fl[] = {D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1};
        HRESULT hr = D3D11CreateDevice(adapter_.Get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr, flags, fl, 3, D3D11_SDK_VERSION, &dev_, nullptr, &ctx_);
        if (hr == E_INVALIDARG) hr = D3D11CreateDevice(adapter_.Get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr, flags, fl + 1, 2, D3D11_SDK_VERSION, &dev_, nullptr, &ctx_);
        if (FAILED(hr)) { L("D3D11CreateDevice failed " + Hr(hr)); return false; }
        ComPtr<ID3D10Multithread> mt;
        if (SUCCEEDED(dev_.As(&mt))) mt->SetMultithreadProtected(TRUE);
        if (FAILED(dev_.As(&vdev_)) || FAILED(ctx_.As(&vctx_))) { L("GPU has no video processor"); return false; }
        DXGI_ADAPTER_DESC1 ad; adapter_->GetDesc1(&ad);
        L("GPU: " + Narrow(ad.Description));
        return true;
    }
    bool Duplicate() {
        dupl_.Reset();
        HRESULT hr = E_FAIL;
        ComPtr<IDXGIOutput5> o5;
        if (SUCCEEDED(output_.As(&o5))) {
            DXGI_FORMAT fmts[] = {DXGI_FORMAT_B8G8R8A8_UNORM};
            hr = o5->DuplicateOutput1(dev_.Get(), 0, 1, fmts, &dupl_);
        }
        if (FAILED(hr)) hr = output_->DuplicateOutput(dev_.Get(), &dupl_);
        if (FAILED(hr)) { dupl_.Reset(); return false; }
        DXGI_OUTDUPL_DESC d; dupl_->GetDesc(&d);
        DXGI_FORMAT f = d.ModeDesc.Format == DXGI_FORMAT_UNKNOWN ? DXGI_FORMAT_B8G8R8A8_UNORM : d.ModeDesc.Format;
        if (!MakeDesk(d.ModeDesc.Width, d.ModeDesc.Height, f, "monitor")) return false;
        stats.source = 2;
        return true;
    }
    // The texture every captured image is copied into (and the scaler that reads it). Only remade when the size changes.
    bool MakeDesk(UINT w, UINT h, DXGI_FORMAT f, const char* what) {
        if (desk_ && w == deskW_ && h == deskH_ && f == deskFmt_) return true;
        deskW_ = w; deskH_ = h; deskFmt_ = f;
        L(std::string("Capturing ") + what + " " + std::to_string(deskW_) + "x" + std::to_string(deskH_));
        desk_.Reset(); vin_.Reset(); vp_.Reset(); venum_.Reset(); vout_.clear();
        D3D11_TEXTURE2D_DESC td{}; td.Width = deskW_; td.Height = deskH_; td.MipLevels = 1; td.ArraySize = 1;
        td.Format = deskFmt_; td.SampleDesc.Count = 1; td.Usage = D3D11_USAGE_DEFAULT;
        td.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
        if (FAILED(dev_->CreateTexture2D(&td, nullptr, &desk_))) { L("capture texture failed"); return false; }
        // start black, not with whatever the memory held
        ComPtr<ID3D11RenderTargetView> rtv;
        if (SUCCEEDED(dev_->CreateRenderTargetView(desk_.Get(), nullptr, &rtv))) { float k[4] = {0, 0, 0, 1}; ctx_->ClearRenderTargetView(rtv.Get(), k); }
        return pool_.empty() ? true : MakeProcessor();      // before the encoder's frames exist (setup), the scaler comes later
    }

    // ---- window capture ----
    wgc::WindowCapture win_;
    ULONGLONG winOpenedAt_ = 0, winLastFrame_ = 0;
    bool StartWindow(HWND w) {
        if (!win_.Open(dev_.Get(), w)) { L("Window capture not possible: " + win_.error); return false; }
        winOpenedAt_ = winLastFrame_ = GetTickCount64();
        wchar_t t[128] = {}; GetWindowTextW(w, t, 127);
        L("Recording the game's window \"" + Narrow(t) + "\"");
        stats.source = 1;
        return true;
    }
    // Copies the newest window image into desk_ (waits up to ms for one)
    bool WinGrab(UINT ms) {
        ULONGLONG until = GetTickCount64() + ms;
        for (;;) {
            ComPtr<ID3D11Texture2D> t; UINT cw = 0, ch = 0;
            if (win_.Next(t, cw, ch)) {
                if (MakeDesk(cw, ch, DXGI_FORMAT_B8G8R8A8_UNORM, "window")) {
                    D3D11_BOX box{0, 0, 0, cw, ch, 1};
                    ctx_->CopySubresourceRegion(desk_.Get(), 0, 0, 0, 0, t.Get(), 0, &box);
                }
                win_.Done();
                winLastFrame_ = GetTickCount64();
                return true;
            }
            if (GetTickCount64() >= until || stop_) return true;
            Sleep(1);
        }
    }
    // The newest image from whichever capture is in use
    void Poll(UINT ms) {
        if (win_.IsOpen()) WinGrab(ms);
        else if (!useMonitor_) Sleep(std::min<UINT>(ms, 50));       // the game's window is away: keep its last picture
        else if (dupl_) Grab(ms);
        else if (!Duplicate()) Sleep(std::min<UINT>(ms, 50));
    }
    bool MakeProcessor() {
        D3D11_VIDEO_PROCESSOR_CONTENT_DESC cd{};
        cd.InputFrameFormat = D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE;
        cd.InputWidth = deskW_; cd.InputHeight = deskH_; cd.OutputWidth = outW_; cd.OutputHeight = outH_;
        cd.InputFrameRate = {(UINT)cfg_.fps, 1}; cd.OutputFrameRate = {(UINT)cfg_.fps, 1};
        cd.Usage = D3D11_VIDEO_USAGE_PLAYBACK_NORMAL;
        HRESULT hr = vdev_->CreateVideoProcessorEnumerator(&cd, &venum_);
        if (SUCCEEDED(hr)) hr = vdev_->CreateVideoProcessor(venum_.Get(), 0, &vp_);
        if (FAILED(hr)) { L("video processor failed " + Hr(hr)); return false; }
        D3D11_VIDEO_PROCESSOR_INPUT_VIEW_DESC ivd{}; ivd.ViewDimension = D3D11_VPIV_DIMENSION_TEXTURE2D;
        if (FAILED(hr = vdev_->CreateVideoProcessorInputView(desk_.Get(), venum_.Get(), &ivd, &vin_))) { L("input view failed " + Hr(hr)); return false; }
        vout_.clear();
        for (auto& t : pool_) {
            D3D11_VIDEO_PROCESSOR_OUTPUT_VIEW_DESC ovd{}; ovd.ViewDimension = D3D11_VPOV_DIMENSION_TEXTURE2D;
            ComPtr<ID3D11VideoProcessorOutputView> v;
            if (FAILED(hr = vdev_->CreateVideoProcessorOutputView(t.Get(), venum_.Get(), &ovd, &v))) { L("output view failed " + Hr(hr)); return false; }
            vout_.push_back(v);
        }
        // full-range RGB in, BT.709 limited-range YUV out
        D3D11_VIDEO_PROCESSOR_COLOR_SPACE in{}; in.RGB_Range = 0;
        D3D11_VIDEO_PROCESSOR_COLOR_SPACE out{}; out.RGB_Range = 0; out.YCbCr_Matrix = 1; out.Nominal_Range = D3D11_VIDEO_PROCESSOR_NOMINAL_RANGE_16_235;
        vctx_->VideoProcessorSetStreamColorSpace(vp_.Get(), 0, &in);
        vctx_->VideoProcessorSetOutputColorSpace(vp_.Get(), &out);
        vctx_->VideoProcessorSetStreamFrameFormat(vp_.Get(), 0, D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE);
        vctx_->VideoProcessorSetStreamAutoProcessingMode(vp_.Get(), 0, FALSE);
        RECT src{0, 0, (LONG)deskW_, (LONG)deskH_};
        // keep the aspect ratio (black bars if the monitor's shape differs from the video's)
        double sa = (double)deskW_ / deskH_, oa = (double)outW_ / outH_;
        RECT dst{0, 0, (LONG)outW_, (LONG)outH_};
        if (sa > oa + 0.01) { LONG h = (LONG)(outW_ / sa) & ~1; dst.top = ((LONG)outH_ - h) / 2 & ~1; dst.bottom = dst.top + h; }
        else if (sa < oa - 0.01) { LONG w = (LONG)(outH_ * sa) & ~1; dst.left = ((LONG)outW_ - w) / 2 & ~1; dst.right = dst.left + w; }
        RECT full{0, 0, (LONG)outW_, (LONG)outH_};
        vctx_->VideoProcessorSetStreamSourceRect(vp_.Get(), 0, TRUE, &src);
        vctx_->VideoProcessorSetStreamDestRect(vp_.Get(), 0, TRUE, &dst);
        vctx_->VideoProcessorSetOutputTargetRect(vp_.Get(), TRUE, &full);
        D3D11_VIDEO_COLOR black{}; black.YCbCr.Y = 0.0625f; black.YCbCr.Cb = 0.5f; black.YCbCr.Cr = 0.5f; black.YCbCr.A = 1.0f;
        vctx_->VideoProcessorSetOutputBackgroundColor(vp_.Get(), TRUE, &black);
        return true;
    }
    bool MakePool() {
        pool_.clear();
        for (int i = 0; i < 8; i++) {
            D3D11_TEXTURE2D_DESC td{}; td.Width = outW_; td.Height = outH_; td.MipLevels = 1; td.ArraySize = 1;
            td.Format = DXGI_FORMAT_NV12; td.SampleDesc.Count = 1; td.Usage = D3D11_USAGE_DEFAULT;
            td.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;    // some encoders read frames through a shader
            ComPtr<ID3D11Texture2D> t;
            HRESULT hr = dev_->CreateTexture2D(&td, nullptr, &t);
            if (FAILED(hr)) { td.BindFlags = D3D11_BIND_RENDER_TARGET; hr = dev_->CreateTexture2D(&td, nullptr, &t); }
            if (FAILED(hr)) { L("NV12 texture failed " + Hr(hr)); return false; }
            pool_.push_back(t);
        }
        D3D11_TEXTURE2D_DESC sd{}; sd.Width = outW_; sd.Height = outH_; sd.MipLevels = 1; sd.ArraySize = 1;
        sd.Format = DXGI_FORMAT_NV12; sd.SampleDesc.Count = 1; sd.Usage = D3D11_USAGE_STAGING; sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        dev_->CreateTexture2D(&sd, nullptr, &staging_);
        return true;
    }
    // Copies the newest screen image into desk_ (waits up to ms for one). False if duplication was lost.
    bool Grab(UINT ms) {
        if (!dupl_) return false;
        DXGI_OUTDUPL_FRAME_INFO fi; ComPtr<IDXGIResource> res;
        HRESULT hr = dupl_->AcquireNextFrame(ms, &fi, &res);
        if (hr == DXGI_ERROR_WAIT_TIMEOUT) return true;
        if (FAILED(hr)) { L("duplication lost " + Hr(hr) + " - reconnecting"); dupl_.Reset(); return false; }
        if (fi.LastPresentTime.QuadPart != 0 || fi.AccumulatedFrames) {
            ComPtr<ID3D11Texture2D> t;
            if (SUCCEEDED(res.As(&t))) {
                D3D11_TEXTURE2D_DESC d; t->GetDesc(&d);
                if (d.Width == deskW_ && d.Height == deskH_ && d.Format == deskFmt_) ctx_->CopyResource(desk_.Get(), t.Get());
            }
        }
        dupl_->ReleaseFrame();
        return true;
    }

    // ---- encoder ----
    int codecUsed_ = CODEC_H264, rcUsed_ = 1;
    // A bitrate that looks clean for this size and frame rate (used when no sensible one is set)
    int AutoMbps() const {
        double mp = outW_ * (double)outH_ / 1e6;
        double m = mp * (cfg_.fps <= 30 ? 7.5 : 11.0) * (codecUsed_ == CODEC_H264 ? 1.0 : 0.65);
        return (int)std::clamp(std::lround(m), 4L, 80L);
    }
    bool OpenWriter(bool hardware, int codec) {
        sw_.Reset();
        DeleteFileW(cfg_.path.c_str());
        ComPtr<IMFAttributes> at;
        MFCreateAttributes(&at, 4);
        at->SetUINT32(MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS, hardware ? TRUE : FALSE);
        if (hardware) at->SetUnknown(MF_SINK_WRITER_D3D_MANAGER, mgr_.Get());
        HRESULT hr = MFCreateSinkWriterFromURL(cfg_.path.c_str(), nullptr, at.Get(), &sw_);
        if (FAILED(hr)) { L("can't create the file " + Hr(hr)); return false; }
        // video
        ComPtr<IMFMediaType> vo, vi;
        MFCreateMediaType(&vo);
        vo->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
        vo->SetGUID(MF_MT_SUBTYPE, CodecGuid(codec));
        // constant quality has no target bitrate; give the encoder a generous ceiling as a hint
        UINT32 avg = (UINT32)cfg_.bitrateMbps * 1000000u;
        if (cfg_.rc == 0) avg = std::max<UINT32>(avg, (UINT32)(outW_ * (double)outH_ * cfg_.fps * 0.25));
        vo->SetUINT32(MF_MT_AVG_BITRATE, avg);
        vo->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
        if (codec == CODEC_H264) vo->SetUINT32(MF_MT_MPEG2_PROFILE, eAVEncH264VProfile_High);
        if (codec == CODEC_HEVC) vo->SetUINT32(MF_MT_MPEG2_PROFILE, 1 /*eAVEncH265VProfile_Main_420_8*/);
        MFSetAttributeSize(vo.Get(), MF_MT_FRAME_SIZE, outW_, outH_);
        MFSetAttributeRatio(vo.Get(), MF_MT_FRAME_RATE, cfg_.fps, 1);
        MFSetAttributeRatio(vo.Get(), MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
        if (FAILED(hr = sw_->AddStream(vo.Get(), &vStream_))) { L(std::string(CodecName(codec)) + " stream refused " + Hr(hr)); return false; }
        MFCreateMediaType(&vi);
        vi->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
        vi->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_NV12);
        vi->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
        MFSetAttributeSize(vi.Get(), MF_MT_FRAME_SIZE, outW_, outH_);
        MFSetAttributeRatio(vi.Get(), MF_MT_FRAME_RATE, cfg_.fps, 1);
        MFSetAttributeRatio(vi.Get(), MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
        vi->SetUINT32(MF_MT_YUV_MATRIX, MFVideoTransferMatrix_BT709);
        vi->SetUINT32(MF_MT_VIDEO_NOMINAL_RANGE, MFNominalRange_16_235);
        vi->SetUINT32(MF_MT_VIDEO_PRIMARIES, MFVideoPrimaries_BT709);
        vi->SetUINT32(MF_MT_TRANSFER_FUNCTION, MFVideoTransFunc_709);
        // Encoder settings: handed over when the encoder is created (some only accept them then), and set again below
        const UINT32 qp = (UINT32)std::clamp((int)std::lround(42 - cfg_.quality * 0.27), 12, 45);   // 70 -> 23
        const UINT32 modes[3] = {eAVEncCommonRateControlMode_Quality, eAVEncCommonRateControlMode_PeakConstrainedVBR, eAVEncCommonRateControlMode_CBR};
        const UINT32 mean = (UINT32)cfg_.bitrateMbps * 1000000u;
        const UINT32 speeds[3] = {0, 50, 100};
        ComPtr<IMFAttributes> ep; MFCreateAttributes(&ep, 8);
        ep->SetUINT32(CODECAPI_AVEncCommonRateControlMode, modes[std::clamp(cfg_.rc, 0, 2)]);
        if (cfg_.rc == 0) {
            ep->SetUINT32(CODECAPI_AVEncCommonQuality, (UINT32)std::clamp(cfg_.quality, 0, 100));
            ep->SetUINT64(CODECAPI_AVEncVideoEncodeQP, (UINT64)qp | ((UINT64)qp << 16) | ((UINT64)qp << 32));
        } else {
            ep->SetUINT32(CODECAPI_AVEncCommonMeanBitRate, mean);
            if (cfg_.rc == 1) ep->SetUINT32(CODECAPI_AVEncCommonMaxBitRate, mean + mean / 2);
        }
        ep->SetUINT32(CODECAPI_AVEncCommonQualityVsSpeed, speeds[std::clamp(cfg_.speed, 0, 2)]);
        ep->SetUINT32(CODECAPI_AVEncMPVGOPSize, (UINT32)(cfg_.fps * std::max(1, cfg_.gopSec)));
        if (FAILED(hr = sw_->SetInputMediaType(vStream_, vi.Get(), ep.Get()))) { L("encoder refused NV12 input " + Hr(hr)); return false; }
        // audio: 48 kHz stereo 16-bit in, AAC 192 kbit/s out
        ComPtr<IMFMediaType> ao, ai;
        MFCreateMediaType(&ao);
        ao->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
        ao->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_AAC);
        ao->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 16);
        ao->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, kRate);
        ao->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS, 2);
        { int k = cfg_.audioKbps; UINT32 bps = k <= 96 ? 12000 : k <= 128 ? 16000 : k <= 160 ? 20000 : 24000; ao->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND, bps); }
        if (FAILED(hr = sw_->AddStream(ao.Get(), &aStream_))) { L("AAC stream refused " + Hr(hr)); return false; }
        MFCreateMediaType(&ai);
        ai->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
        ai->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_PCM);
        ai->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 16);
        ai->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, kRate);
        ai->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS, 2);
        ai->SetUINT32(MF_MT_AUDIO_BLOCK_ALIGNMENT, 4);
        ai->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND, kRate * 4);
        if (FAILED(hr = sw_->SetInputMediaType(aStream_, ai.Get(), nullptr))) { L("AAC encoder refused PCM " + Hr(hr)); return false; }
        // the same settings through ICodecAPI, then read back what the encoder really uses
        std::string rcText;
        rcUsed_ = std::clamp(cfg_.rc, 0, 2);
        ComPtr<ICodecAPI> api;
        if (SUCCEEDED(sw_->GetServiceForStream(vStream_, GUID_NULL, kIID_ICodecAPI, (void**)api.GetAddressOf()))) {
            auto set32 = [&](const GUID& g, UINT32 x) { VARIANT v; VariantInit(&v); v.vt = VT_UI4; v.ulVal = x; return SUCCEEDED(api->SetValue(&g, &v)); };
            int rc = std::clamp(cfg_.rc, 0, 2);
            bool ok = set32(CODECAPI_AVEncCommonRateControlMode, modes[rc]);
            if (rc == 0) {
                bool q = set32(CODECAPI_AVEncCommonQuality, (UINT32)std::clamp(cfg_.quality, 0, 100));
                VARIANT v; VariantInit(&v); v.vt = VT_UI8; v.ullVal = (UINT64)qp | ((UINT64)qp << 16) | ((UINT64)qp << 32);
                bool p = SUCCEEDED(api->SetValue(&CODECAPI_AVEncVideoEncodeQP, &v));
                L(std::string("constant quality: mode ") + (ok ? "ok" : "refused") + ", quality " + (q ? "ok" : "refused") + ", QP " + std::to_string(qp) + (p ? " ok" : " refused"));
                if (!ok && !q && !p) {
                    // this encoder can't do constant quality: a bitrate cap instead (picked from resolution and fps)
                    UINT32 m = (UINT32)(outW_ * (double)outH_ * cfg_.fps * (0.04 + cfg_.quality * 0.0012));
                    set32(CODECAPI_AVEncCommonRateControlMode, eAVEncCommonRateControlMode_PeakConstrainedVBR);
                    set32(CODECAPI_AVEncCommonMeanBitRate, m); set32(CODECAPI_AVEncCommonMaxBitRate, m + m / 2);
                    rc = 1; rcUsed_ = 1; rcText = "variable bitrate ~" + std::to_string(m / 1000000) + " Mbit/s (constant quality not supported)";
                }
            } else {
                set32(CODECAPI_AVEncCommonMeanBitRate, mean);
                if (rc == 1) set32(CODECAPI_AVEncCommonMaxBitRate, mean + mean / 2);
            }
            set32(CODECAPI_AVEncCommonQualityVsSpeed, speeds[std::clamp(cfg_.speed, 0, 2)]);
            set32(CODECAPI_AVEncMPVGOPSize, (UINT32)(cfg_.fps * std::max(1, cfg_.gopSec)));
            VARIANT r; VariantInit(&r);
            if (SUCCEEDED(api->GetValue(&CODECAPI_AVEncCommonRateControlMode, &r)) && r.vt == VT_UI4) L("encoder reports rate control mode " + std::to_string(r.ulVal) + " (0 CBR, 1 VBR cap, 2 VBR, 3 quality)");
            VariantClear(&r);
        } else L("encoder settings interface not available - encoder defaults used");
        if (rcText.empty()) rcText = cfg_.rc == 0 ? "constant quality " + std::to_string(cfg_.quality)
                                   : (cfg_.rc == 1 ? "variable bitrate " : "constant bitrate ") + std::to_string(cfg_.bitrateMbps) + " Mbit/s";
        if (FAILED(hr = sw_->BeginWriting())) { L("BeginWriting failed " + Hr(hr)); return false; }
        hw_ = hardware; codecUsed_ = codec;
        std::string enc = std::string(CodecName(codec)) + (hardware ? " on the GPU" : " on the CPU") + ", " + rcText + ", " +
                          std::to_string(outW_) + "x" + std::to_string(outH_) + " " + std::to_string(cfg_.fps) + " fps";
        { std::lock_guard<std::mutex> lk(stats.mx); stats.encoding = enc; }
        L("Encoder: " + enc);
        return true;
    }
    // ---- the achievement popup, drawn into the frame ----
    // Only with window capture: a screen capture has the popup in it already. The bit of the game picture under it is
    // read back, blended on the CPU (a few hundred pixels square) and written back - then restored after the frame is
    // taken, so a game that hasn't sent a new picture doesn't get the popup blended twice.
    OvlShot ovs_; ComPtr<ID3D11Texture2D> ovst_; int ovstW_ = 0, ovstH_ = 0;
    std::vector<uint32_t> ovOrig_, ovMix_;
    bool BlendPopup(D3D11_BOX& box) {
        if (!overlay || stats.source != 1 || deskFmt_ != DXGI_FORMAT_B8G8R8A8_UNORM || !desk_) return false;
        if (!overlay(ovs_) || ovs_.w <= 0 || ovs_.h <= 0 || ovs_.px.size() < (size_t)ovs_.w * ovs_.h || ovs_.k <= 0) return false;
        int W = (int)deskW_, H = (int)deskH_, m = ovs_.margin;
        if (ovs_.w + m * 2 > W || ovs_.h + m * 2 > H) return false;            // a tiny window: leave it
        bool right = ovs_.corner == 0 || ovs_.corner == 2, bottom = ovs_.corner < 2;
        int x = right ? W - m - ovs_.w : m;
        int yRest = bottom ? H - m - ovs_.h : m, yOff = bottom ? H : -ovs_.h;
        int y = (int)(yOff + (yRest - yOff) * ovs_.k);
        int x0 = std::max(0, x), y0 = std::max(0, y), x1 = std::min(W, x + ovs_.w), y1 = std::min(H, y + ovs_.h);
        if (x1 <= x0 || y1 <= y0) return false;
        int bw = x1 - x0, bh = y1 - y0;
        if (!ovst_ || ovstW_ < bw || ovstH_ < bh) {
            ovst_.Reset();
            D3D11_TEXTURE2D_DESC td{}; td.Width = ovs_.w; td.Height = ovs_.h; td.MipLevels = 1; td.ArraySize = 1;
            td.Format = DXGI_FORMAT_B8G8R8A8_UNORM; td.SampleDesc.Count = 1; td.Usage = D3D11_USAGE_STAGING; td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
            if (FAILED(dev_->CreateTexture2D(&td, nullptr, &ovst_))) return false;
            ovstW_ = ovs_.w; ovstH_ = ovs_.h;
        }
        box = {(UINT)x0, (UINT)y0, 0, (UINT)x1, (UINT)y1, 1};
        ctx_->CopySubresourceRegion(ovst_.Get(), 0, 0, 0, 0, desk_.Get(), 0, &box);
        D3D11_MAPPED_SUBRESOURCE mp;
        if (FAILED(ctx_->Map(ovst_.Get(), 0, D3D11_MAP_READ, 0, &mp))) return false;
        ovOrig_.resize((size_t)bw * bh);
        for (int r = 0; r < bh; r++) memcpy(&ovOrig_[(size_t)r * bw], (const BYTE*)mp.pData + (size_t)r * mp.RowPitch, (size_t)bw * 4);
        ctx_->Unmap(ovst_.Get(), 0);
        ovMix_ = ovOrig_;
        uint32_t ga = (uint32_t)(255 * std::min(1.0f, ovs_.k * 1.4f));
        for (int r = 0; r < bh; r++) {
            const uint32_t* sp = &ovs_.px[(size_t)(y0 - y + r) * ovs_.w + (x0 - x)];
            uint32_t* dp = &ovMix_[(size_t)r * bw];
            for (int c = 0; c < bw; c++) {
                uint32_t sv = sp[c], a = ((sv >> 24) * ga + 127) / 255;
                if (!a) continue;
                uint32_t dv = dp[c], ia = 255 - a, out = 0xFF000000u;
                for (int sh = 0; sh < 24; sh += 8) {
                    uint32_t sc = (((sv >> sh) & 255) * ga + 127) / 255, dc = (dv >> sh) & 255;
                    out |= std::min<uint32_t>(255, sc + (dc * ia + 127) / 255) << sh;
                }
                dp[c] = out;
            }
        }
        ctx_->UpdateSubresource(desk_.Get(), 0, &box, ovMix_.data(), bw * 4, 0);
        return true;
    }
    HRESULT WriteFrame(int64_t idx) {
        if (!vp_ || !vin_ || vout_.size() != pool_.size() || pool_.empty()) return E_FAIL;
        size_t i = poolIdx_++ % pool_.size();
        D3D11_BOX pbox{};
        bool popup = BlendPopup(pbox);
        D3D11_VIDEO_PROCESSOR_STREAM s{}; s.Enable = TRUE; s.pInputSurface = vin_.Get();
        HRESULT hr = vctx_->VideoProcessorBlt(vp_.Get(), vout_[i].Get(), 0, 1, &s);
        if (popup) ctx_->UpdateSubresource(desk_.Get(), 0, &pbox, ovOrig_.data(), (pbox.right - pbox.left) * 4, 0);
        if (FAILED(hr)) return hr;
        ComPtr<IMFMediaBuffer> buf;
        if (hw_) {
            if (FAILED(hr = MFCreateDXGISurfaceBuffer(__uuidof(ID3D11Texture2D), pool_[i].Get(), 0, FALSE, &buf))) return hr;
            ComPtr<IMF2DBuffer> b2; DWORD len = 0;
            if (SUCCEEDED(buf.As(&b2)) && SUCCEEDED(b2->GetContiguousLength(&len))) buf->SetCurrentLength(len);
        } else {
            if (!staging_) return E_FAIL;
            ctx_->CopyResource(staging_.Get(), pool_[i].Get());
            D3D11_MAPPED_SUBRESOURCE m;
            if (FAILED(hr = ctx_->Map(staging_.Get(), 0, D3D11_MAP_READ, 0, &m))) return hr;
            DWORD size = outW_ * outH_ * 3 / 2;
            if (SUCCEEDED(hr = MFCreateMemoryBuffer(size, &buf))) {
                BYTE* dst = nullptr;
                buf->Lock(&dst, nullptr, nullptr);
                const BYTE* src = (const BYTE*)m.pData;
                for (UINT y = 0; y < outH_; y++) memcpy(dst + (size_t)y * outW_, src + (size_t)y * m.RowPitch, outW_);
                const BYTE* uv = src + (size_t)m.RowPitch * outH_;
                for (UINT y = 0; y < outH_ / 2; y++) memcpy(dst + (size_t)outW_ * outH_ + (size_t)y * outW_, uv + (size_t)y * m.RowPitch, outW_);
                buf->Unlock();
                buf->SetCurrentLength(size);
            }
            ctx_->Unmap(staging_.Get(), 0);
            if (FAILED(hr)) return hr;
        }
        ComPtr<IMFSample> smp;
        MFCreateSample(&smp);
        smp->AddBuffer(buf.Get());
        LONGLONG dur = 10000000LL / cfg_.fps;
        smp->SetSampleTime(idx * dur);
        smp->SetSampleDuration(dur);
        return sw_->WriteSample(vStream_, smp.Get());
    }
    void WriteAudio(int64_t uptoFrames) {
        std::vector<int16_t> pcm;
        int64_t from = mixer_.Take(uptoFrames, pcm);
        if (pcm.empty()) return;
        ComPtr<IMFMediaBuffer> buf; ComPtr<IMFSample> smp;
        DWORD bytes = (DWORD)(pcm.size() * 2);
        if (FAILED(MFCreateMemoryBuffer(bytes, &buf))) return;
        BYTE* d = nullptr; buf->Lock(&d, nullptr, nullptr); memcpy(d, pcm.data(), bytes); buf->Unlock(); buf->SetCurrentLength(bytes);
        MFCreateSample(&smp); smp->AddBuffer(buf.Get());
        smp->SetSampleTime(from * 10000000LL / kRate);
        smp->SetSampleDuration((LONGLONG)(pcm.size() / 2) * 10000000LL / kRate);
        HRESULT hr = sw_->WriteSample(aStream_, smp.Get());
        if (FAILED(hr) && !audioWarned_) { audioWarned_ = true; L("audio write failed " + Hr(hr)); }
    }

    void StartGameAudio() {
        if (!cfg_.gameAudio && !cfg_.testAllAudio) return;
        if (gameAudioFails_ >= 3) return;                    // this PC can't do it - don't keep trying
        DWORD pid = 0;
        if (cfg_.testAllAudio) pid = GetCurrentProcessId();
        else {
            auto pids = GamePids();
            if (pids.empty()) return;
            GameWindow(pids, &pid);
            if (!pid) pid = pids.front();
        }
        game_.Stop();
        if (gameProc_) { CloseHandle(gameProc_); gameProc_ = nullptr; }
        if (game_.StartLoopback(pid, cfg_.testAllAudio)) {
            gamePid_ = pid; stats.gameAudioOn = true;
            if (!cfg_.testAllAudio) gameProc_ = OpenProcess(SYNCHRONIZE, FALSE, pid);
            L(cfg_.testAllAudio ? "Audio: all sounds except ANTI OCD (test)" : "Audio: game process " + std::to_string(pid));
        } else gameAudioFails_++;
    }

    bool useMonitor_ = false;     // record a whole monitor (the settings test, or window capture isn't possible)
    int64_t VideoBytes() {
        MF_SINK_WRITER_STATISTICS st{}; st.cb = sizeof(st);
        return sw_ && SUCCEEDED(sw_->GetStatistics(vStream_, &st)) ? (int64_t)st.qwByteCountProcessed : -1;
    }
    // Whole-monitor capture of monitor m (on the recording's graphics card)
    bool UseMonitor(HMONITOR m, const char* why) {
        ComPtr<IDXGIAdapter1> a; ComPtr<IDXGIOutput1> o;
        if (!FindOutput(m, a, o)) return false;
        DXGI_ADAPTER_DESC1 d1, d2;
        if (adapter_ && SUCCEEDED(adapter_->GetDesc1(&d1)) && SUCCEEDED(a->GetDesc1(&d2)) && memcmp(&d1.AdapterLuid, &d2.AdapterLuid, sizeof(LUID)) != 0) return false;
        win_.Close();
        output_ = o; mon_ = m; useMonitor_ = true; dupl_.Reset();
        L(std::string("Recording the whole monitor: ") + why);
        for (int i = 0; i < 20 && !Duplicate() && !stop_; i++) Sleep(250);
        return dupl_ != nullptr;
    }

    void Thread() {
        CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        MFStartup(MF_VERSION, MFSTARTUP_FULL);
        timeBeginPeriod(1);
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);
        std::string fail;
        auto finish = [&]() {
            game_.Stop(); mic_.Stop();
            if (gameProc_) { CloseHandle(gameProc_); gameProc_ = nullptr; }
            win_.Close();
            dupl_.Reset(); vin_.Reset(); vout_.clear(); vp_.Reset(); venum_.Reset(); pool_.clear(); staging_.Reset(); desk_.Reset();
            mgr_.Reset(); vctx_.Reset(); vdev_.Reset(); ctx_.Reset(); dev_.Reset(); output_.Reset(); adapter_.Reset();
            timeEndPeriod(1);
            MFShutdown();
            CoUninitialize();
            finished_ = true;
        };
        HWND gw = cfg_.window && IsWindow(cfg_.window) && !IsIconic(cfg_.window) ? cfg_.window : nullptr;
        do {
            // a game: wait until its window is there (a launcher may run first) - never record the desktop instead
            if (!cfg_.exeName.empty()) {
                stats.waiting = true;
                L("Waiting for the game's window...");
                while (!stop_) { auto pids = GamePids(); if ((gw = GameWindow(pids, nullptr))) break; Sleep(500); }
                stats.waiting = false;
                if (stop_) { finish(); return; }
            }
            HMONITOR m = cfg_.monitor;
            if (!m && gw) m = MonitorFromWindow(gw, MONITOR_DEFAULTTOPRIMARY);
            if (!m) { POINT p{0, 0}; m = MonitorFromPoint(p, MONITOR_DEFAULTTOPRIMARY); }
            if (!FindOutput(m, adapter_, output_)) { fail = "no monitor found to record"; break; }
            mon_ = m;
            if (!CreateDevice()) { fail = "the graphics card couldn't be used for recording"; break; }
            // the game's window - captured wherever it is
            if (gw && StartWindow(gw)) { for (int i = 0; i < 100 && !stop_ && !desk_; i++) WinGrab(10); }    // its first picture
            if (!win_.IsOpen()) {
                useMonitor_ = true;
                if (gw) L("Recording the whole monitor instead (window capture not possible)");
            }
            // the video's size comes from the monitor (a game that starts in a small window and then goes fullscreen
            // still fills the video; a game in a smaller window is scaled up to it)
            int W, H;
            {
                DXGI_OUTPUT_DESC od; output_->GetDesc(&od);
                W = od.DesktopCoordinates.right - od.DesktopCoordinates.left; H = od.DesktopCoordinates.bottom - od.DesktopCoordinates.top;
                if (od.Rotation == DXGI_MODE_ROTATION_ROTATE90 || od.Rotation == DXGI_MODE_ROTATION_ROTATE270) std::swap(W, H);
            }
            if (cfg_.outHeight <= 0 || cfg_.outHeight >= H) { outW_ = W & ~1; outH_ = H & ~1; }
            else { outH_ = cfg_.outHeight & ~1; outW_ = (UINT)std::lround((double)W * outH_ / H) & ~1; }
            if (!MakePool()) { fail = "the graphics card can't make video frames"; break; }
            if (desk_ && !MakeProcessor()) { fail = "the graphics card can't scale video"; break; }     // the pool is new
            if (useMonitor_ && !Duplicate()) {
                // the screen may be locked or switching modes - try for a few seconds
                for (int i = 0; i < 20 && !Duplicate() && !stop_; i++) Sleep(250);
                if (!dupl_) { fail = "Windows refused screen capture (Desktop Duplication)"; break; }
            }
            if (!desk_ && !MakeDesk(outW_, outH_, DXGI_FORMAT_B8G8R8A8_UNORM, "window")) { fail = "the graphics card can't make video frames"; break; }
            if (FAILED(MFCreateDXGIDeviceManager(&resetToken_, &mgr_)) || FAILED(mgr_->ResetDevice(dev_.Get(), resetToken_))) mgr_.Reset();
            // the chosen codec on the GPU; if the card/Windows can't, the next simpler one; last resort H.264 on the CPU
            int want = cfg_.codec < 0 ? CODEC_H264 : cfg_.codec;      // auto: H.264 - every player and site plays it
            bool ok = false;
            for (int c = want; c >= 0 && !ok && mgr_; c--) {
                ok = OpenWriter(true, c);
                if (!ok && c > 0) L(std::string(CodecName(c)) + " not possible - trying " + CodecName(c - 1));
            }
            if (!ok) { L("hardware encoder not available - using software H.264"); ok = OpenWriter(false, CODEC_H264); }
            if (!ok) { fail = "no H.264 encoder could be started"; break; }
        } while (false);

        if (!fail.empty()) {
            L("FAILED: " + fail);
            sw_.Reset(); DeleteFileW(cfg_.path.c_str());
            if (onFailed) onFailed(fail);
            finish();
            return;
        }

        // audio
        start_ = Qpc100ns(); pausedTotal_ = 0;
        mixer_.Reset(0);
        for (AudioSource* s : {&game_, &mic_}) {
            s->log = log; s->mixer = &mixer_;
            s->paused = [this] { return Paused(); };
            s->toTimeline = [this](int64_t q) { return Timeline(q); };
        }
        game_.label = cfg_.testAllAudio ? "System audio" : "Game audio"; game_.gain = cfg_.gameVol;
        mic_.label = "Microphone"; mic_.gain = cfg_.micVol;
        StartGameAudio();
        if (cfg_.mic && mic_.StartMic(cfg_.micId)) stats.micOn = true;

        // video loop: one frame every 1/fps on the recording's clock; the newest image each time
        const int64_t dur = 10000000LL / cfg_.fps;
        int64_t last = -1, lastCheck = 0;
        bool started = false, triedSoftware = hw_ == false, bitrateChecked = false;
        auto pollMs = [&](int64_t ms) { Poll((UINT)std::clamp<int64_t>(ms, 0, 50)); };
        while (!stop_) {
            if (Paused()) { pollMs(10); continue; }
            int64_t now = Timeline(Qpc100ns());
            int64_t idx = now / dur;
            if (idx <= last) { pollMs(((last + 1) * dur - now) / 10000); continue; }
            Poll(0);
            HRESULT hr = WriteFrame(idx);
            if (FAILED(hr)) {
                if (!started && hw_ && !triedSoftware) {
                    // some drivers accept the hardware encoder but fail on the first frame
                    L("encoder failed on the first frame " + Hr(hr) + " - trying a simpler one");
                    triedSoftware = true;
                    bool ok2 = false;
                    for (int c = codecUsed_ - 1; c >= 0 && !ok2; c--) ok2 = OpenWriter(true, c);   // a simpler codec on the GPU first
                    if (!ok2) ok2 = OpenWriter(false, CODEC_H264);
                    if (ok2) { start_ = Qpc100ns(); mixer_.Reset(0); last = -1; triedSoftware = !hw_; continue; }
                }
                L("frame write failed " + Hr(hr));
                if (!started) {
                    sw_.Reset(); DeleteFileW(cfg_.path.c_str());
                    if (onFailed) onFailed("the video encoder failed (" + Hr(hr) + ")");
                    finish(); return;
                }
                stats.dropped++;
            } else {
                stats.frames++;
                if (last >= 0 && idx > last + 1) stats.dropped += idx - last - 1;
                if (!started) { started = true; stats.hardware = hw_; if (onStarted) onStarted(); }
            }
            last = idx;
            // audio up to 250 ms ago (sources deliver a little late)
            WriteAudio(std::max<int64_t>(0, (now - 2500000) * kRate / 10000000));
            // after 4 s: is the encoder really making a usable picture? Some (AMD's AV1) accept "constant quality" and
            // then put almost nothing in the file. Then start over with a bitrate, which every encoder obeys.
            if (!bitrateChecked && now > 40000000) {
                bitrateChecked = true;
                int64_t b = VideoBytes();
                double kbps = b >= 0 ? b * 8.0 / (now / 1e7) / 1000.0 : -1;
                double floorKbps = outW_ * (double)outH_ * cfg_.fps * 0.015 / 1000.0;     // 1080p30: ~930 kbit/s
                L("Video so far: " + (kbps < 0 ? std::string("unknown") : std::to_string((int)kbps) + " kbit/s"));
                if (kbps >= 0 && kbps < floorKbps && rcUsed_ == 0) {
                    L("The encoder ignores constant quality (only " + std::to_string((int)kbps) + " kbit/s) - starting over with a bitrate");
                    cfg_.rc = 1;
                    if (cfg_.bitrateMbps < 4) cfg_.bitrateMbps = AutoMbps();
                    int c = codecUsed_; bool h = hw_;
                    sw_.Reset();
                    if (OpenWriter(h, c)) { start_ = Qpc100ns(); pausedTotal_ = 0; mixer_.Reset(0); last = -1; stats.frames = 0; stats.dropped = 0; continue; }
                    L("couldn't restart the encoder"); break;
                }
            }
            // every 2 s: keep following the game's window; reconnect game audio if the game restarted
            int64_t q = Qpc100ns();
            if (q - lastCheck > 20000000) {
                lastCheck = q;
                if (!cfg_.exeName.empty()) {
                    auto pids = GamePids();
                    HWND w = GameWindow(pids, nullptr);
                    ULONGLONG t = GetTickCount64();
                    if (!useMonitor_) {
                        bool gone = !win_.IsOpen() || !IsWindow(win_.hwnd);
                        bool bigger = false;
                        if (w && w != win_.hwnd && win_.IsOpen()) {     // a splash screen first, then the real window
                            RECT a{}, b{}; GetWindowRect(w, &a); GetWindowRect(win_.hwnd, &b);
                            bigger = (int64_t)(a.right - a.left) * (a.bottom - a.top) > (int64_t)(b.right - b.left) * (b.bottom - b.top) * 3 / 2;
                        }
                        if (w && (gone || bigger)) {
                            L(gone ? "the game's window came back" : "the game opened a bigger window - recording that one");
                            if (!StartWindow(w)) UseMonitor(MonitorFromWindow(w, MONITOR_DEFAULTTOPRIMARY), "window capture failed");
                        } else if (gone && win_.IsOpen()) {
                            L("the game's window closed - holding the last picture until it's back"); win_.Close();
                        } else if (win_.IsOpen() && win_.frames == 0 && t - winOpenedAt_ > 6000 && w && !IsIconic(w) && GetForegroundWindow() == w) {
                            // the game is in front, but no picture ever arrives (some exclusive-fullscreen games)
                            UseMonitor(MonitorFromWindow(w, MONITOR_DEFAULTTOPRIMARY), "the game's window gives no picture (exclusive fullscreen?)");
                        }
                    } else if (w) {           // whole-monitor capture: follow the game to another monitor
                        HMONITOR m = MonitorFromWindow(w, MONITOR_DEFAULTTONULL);
                        if (m && m != mon_ && UseMonitor(m, "the game moved to another monitor")) {}
                    }
                    bool gone = gameProc_ && WaitForSingleObject(gameProc_, 0) == WAIT_OBJECT_0;
                    if ((cfg_.gameAudio && !gameProc_ && !pids.empty()) || gone || (gameProc_ && !game_.Alive())) StartGameAudio();
                }
            }
        }
        // finish: the rest of the audio, then close the file
        int64_t endT = (last + 1) * dur;
        game_.Stop(); mic_.Stop();
        WriteAudio(endT * kRate / 10000000);
        int64_t vb = VideoBytes();
        HRESULT hr = sw_ ? sw_->Finalize() : E_FAIL;
        sw_.Reset();
        if (FAILED(hr)) L("Finalize failed " + Hr(hr));
        L("Stopped: " + std::to_string(stats.frames.load()) + " frames, " + std::to_string(stats.dropped.load()) + " dropped" +
          (vb > 0 && endT > 0 ? ", video " + std::to_string((int)(vb * 8.0 / (endT / 1e7) / 1000.0)) + " kbit/s" : std::string()));
        int64_t secs = endT / 10000000;
        std::wstring path = cfg_.path;
        bool any = stats.frames > 0;
        if (!any) DeleteFileW(path.c_str());
        finish();
        if (onFinished && any) onFinished(path, secs);
    }
};

} // namespace rec
