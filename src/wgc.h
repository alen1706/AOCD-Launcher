// Window capture for the built-in recorder: Windows.Graphics.Capture (Windows 10 1903+), the same thing OBS's
// "Window Capture (Windows 10)" uses. It records one window's own image - it doesn't matter which monitor the window is
// on, or whether something else covers it. MinGW only ships part of these interfaces, so the few we need are declared
// here by hand (ABI layout and IIDs as in the Windows SDK). Everything is loaded at run time: on a Windows without it,
// Open() simply fails and the recorder records the monitor instead.
#pragma once
#include <windows.h>
#include <inspectable.h>
#include <d3d11.h>
#include <dxgi.h>
#include <wrl/client.h>

namespace rec {
namespace wgc {
using Microsoft::WRL::ComPtr;

struct SizeInt32 { INT32 Width, Height; };
struct TimeSpan { INT64 Duration; };
struct EventToken { INT64 value; };

struct IGraphicsCaptureItemInterop : IUnknown {
    virtual HRESULT STDMETHODCALLTYPE CreateForWindow(HWND window, REFIID riid, void** result) = 0;
    virtual HRESULT STDMETHODCALLTYPE CreateForMonitor(HMONITOR monitor, REFIID riid, void** result) = 0;
};
struct IGraphicsCaptureItem : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE get_DisplayName(HSTRING* v) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_Size(SizeInt32* v) = 0;
    virtual HRESULT STDMETHODCALLTYPE add_Closed(IUnknown* handler, EventToken* token) = 0;
    virtual HRESULT STDMETHODCALLTYPE remove_Closed(EventToken token) = 0;
};
struct IDirect3D11CaptureFrame : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE get_Surface(IInspectable** v) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_SystemRelativeTime(TimeSpan* v) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_ContentSize(SizeInt32* v) = 0;
};
struct IDirect3D11CaptureFramePool : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE Recreate(IInspectable* device, INT32 pixelFormat, INT32 numberOfBuffers, SizeInt32 size) = 0;
    virtual HRESULT STDMETHODCALLTYPE TryGetNextFrame(IDirect3D11CaptureFrame** result) = 0;
    virtual HRESULT STDMETHODCALLTYPE add_FrameArrived(IUnknown* handler, EventToken* token) = 0;
    virtual HRESULT STDMETHODCALLTYPE remove_FrameArrived(EventToken token) = 0;
    virtual HRESULT STDMETHODCALLTYPE CreateCaptureSession(IGraphicsCaptureItem* item, IInspectable** result) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_DispatcherQueue(IInspectable** v) = 0;
};
struct IDirect3D11CaptureFramePoolStatics2 : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE CreateFreeThreaded(IInspectable* device, INT32 pixelFormat, INT32 numberOfBuffers, SizeInt32 size, IDirect3D11CaptureFramePool** result) = 0;
};
struct IGraphicsCaptureSession : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE StartCapture() = 0;
};
struct IGraphicsCaptureSession2 : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE get_IsCursorCaptureEnabled(unsigned char* v) = 0;
    virtual HRESULT STDMETHODCALLTYPE put_IsCursorCaptureEnabled(unsigned char v) = 0;
};
struct IGraphicsCaptureSession3 : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE get_IsBorderRequired(unsigned char* v) = 0;
    virtual HRESULT STDMETHODCALLTYPE put_IsBorderRequired(unsigned char v) = 0;
};
struct IGraphicsCaptureSessionStatics : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE IsSupported(unsigned char* result) = 0;
};
struct IClosable : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE Close() = 0;
};
struct IDirect3DDxgiInterfaceAccess : IUnknown {
    virtual HRESULT STDMETHODCALLTYPE GetInterface(REFIID iid, void** p) = 0;
};

static const GUID IID_ItemInterop  = {0x3628e81b, 0x3cac, 0x4c60, {0xb7, 0xf4, 0x23, 0xce, 0x0e, 0x0c, 0x33, 0x56}};
static const GUID IID_Item         = {0x79c3f95b, 0x31f7, 0x4ec2, {0xa4, 0x64, 0x63, 0x2e, 0xf5, 0xd3, 0x07, 0x60}};
static const GUID IID_Frame        = {0xfa50c623, 0x38da, 0x4b32, {0xac, 0xf3, 0xfa, 0x97, 0x34, 0xad, 0x80, 0x0e}};
static const GUID IID_PoolStatics2 = {0x589b103f, 0x6bbc, 0x5df5, {0xa9, 0x91, 0x02, 0xe2, 0x8b, 0x3b, 0x66, 0xd5}};
static const GUID IID_Session      = {0x814e42a9, 0xf70f, 0x4ad7, {0x93, 0x9b, 0xfd, 0xdc, 0xc6, 0xeb, 0x88, 0x0d}};
static const GUID IID_Session2     = {0x2c39ae40, 0x7d2e, 0x5044, {0x80, 0x4e, 0x8b, 0x67, 0x99, 0xd4, 0xcf, 0x9e}};
static const GUID IID_Session3     = {0xf2cdd966, 0x22ae, 0x5ea1, {0x95, 0x96, 0x3a, 0x28, 0x93, 0x44, 0xc3, 0xbe}};
static const GUID IID_SessionStat  = {0x2224a540, 0x5974, 0x49aa, {0xb2, 0x32, 0x08, 0x82, 0x53, 0x6f, 0x4c, 0xb5}};
static const GUID IID_Closable     = {0x30d5a829, 0x7fa4, 0x4026, {0x83, 0xbb, 0xd7, 0x5b, 0xae, 0x4e, 0xa9, 0x9e}};
static const GUID IID_DxgiAccess   = {0xa9b3d012, 0x3df2, 0x4ee3, {0xb8, 0xd1, 0x86, 0x95, 0xf4, 0x57, 0xd3, 0xc1}};
static const INT32 kBGRA8 = 87;      // DirectXPixelFormat::B8G8R8A8UIntNormalized

// The few functions from combase.dll / d3d11.dll, looked up once
struct Api {
    HRESULT (WINAPI* getFactory)(HSTRING, REFIID, void**) = nullptr;
    HRESULT (WINAPI* strRef)(PCWSTR, UINT32, HSTRING_HEADER*, HSTRING*) = nullptr;
    HRESULT (WINAPI* wrapDevice)(IDXGIDevice*, IInspectable**) = nullptr;
    bool ok = false;
    static Api& Get() {
        static Api a = [] {
            Api x;
            HMODULE cb = LoadLibraryW(L"combase.dll"), d3 = LoadLibraryW(L"d3d11.dll");
            if (cb) {
                x.getFactory = (decltype(x.getFactory))GetProcAddress(cb, "RoGetActivationFactory");
                x.strRef = (decltype(x.strRef))GetProcAddress(cb, "WindowsCreateStringReference");
            }
            if (d3) x.wrapDevice = (decltype(x.wrapDevice))GetProcAddress(d3, "CreateDirect3D11DeviceFromDXGIDevice");
            x.ok = x.getFactory && x.strRef && x.wrapDevice;
            return x;
        }();
        return a;
    }
    HRESULT Factory(const wchar_t* cls, REFIID iid, void** out) {
        HSTRING_HEADER hh; HSTRING s = nullptr;
        HRESULT hr = strRef(cls, (UINT32)wcslen(cls), &hh, &s);
        return FAILED(hr) ? hr : getFactory(s, iid, out);
    }
};

// One window being captured. Frames land in a texture the size of the window's picture.
class WindowCapture {
public:
    std::string error;          // why Open failed
    HWND hwnd = nullptr;

    bool Open(ID3D11Device* dev, HWND w) {
        Close();
        Api& api = Api::Get();
        if (!api.ok) { error = "Windows has no window capture (needs Windows 10 1903 or newer)"; return false; }
        HRESULT hr;
        ComPtr<IGraphicsCaptureSessionStatics> st;
        if (SUCCEEDED(api.Factory(L"Windows.Graphics.Capture.GraphicsCaptureSession", IID_SessionStat, (void**)st.GetAddressOf()))) {
            unsigned char sup = 0;
            if (SUCCEEDED(st->IsSupported(&sup)) && !sup) { error = "window capture isn't supported on this PC"; return false; }
        }
        ComPtr<IGraphicsCaptureItemInterop> interop;
        if (FAILED(hr = api.Factory(L"Windows.Graphics.Capture.GraphicsCaptureItem", IID_ItemInterop, (void**)interop.GetAddressOf()))) return Fail("capture item factory", hr);
        if (FAILED(hr = interop->CreateForWindow(w, IID_Item, (void**)item_.GetAddressOf()))) return Fail("capture of the game window", hr);
        ComPtr<IDXGIDevice> dx;
        if (FAILED(hr = dev->QueryInterface(__uuidof(IDXGIDevice), (void**)dx.GetAddressOf()))) return Fail("DXGI device", hr);
        if (FAILED(hr = api.wrapDevice(dx.Get(), wdev_.GetAddressOf()))) return Fail("WinRT device", hr);
        ComPtr<IDirect3D11CaptureFramePoolStatics2> ps;
        if (FAILED(hr = api.Factory(L"Windows.Graphics.Capture.Direct3D11CaptureFramePool", IID_PoolStatics2, (void**)ps.GetAddressOf()))) return Fail("frame pool factory", hr);
        if (FAILED(hr = item_->get_Size(&size_)) || size_.Width <= 0 || size_.Height <= 0) return Fail("window size", hr);
        if (FAILED(hr = ps->CreateFreeThreaded(wdev_.Get(), kBGRA8, 2, size_, pool_.GetAddressOf()))) return Fail("frame pool", hr);
        ComPtr<IInspectable> si;
        if (FAILED(hr = pool_->CreateCaptureSession(item_.Get(), si.GetAddressOf()))) return Fail("capture session", hr);
        if (FAILED(hr = si->QueryInterface(IID_Session, (void**)session_.GetAddressOf()))) return Fail("capture session", hr);
        ComPtr<IGraphicsCaptureSession3> s3;      // no yellow frame around the game (Windows 11)
        if (SUCCEEDED(si->QueryInterface(IID_Session3, (void**)s3.GetAddressOf()))) s3->put_IsBorderRequired(0);
        if (FAILED(hr = session_->StartCapture())) return Fail("start capture", hr);
        dev_ = dev; hwnd = w; frames = 0;
        return true;
    }
    void Close() {
        ComPtr<IClosable> c;
        if (session_ && SUCCEEDED(session_->QueryInterface(IID_Closable, (void**)c.GetAddressOf()))) c->Close();
        c.Reset();
        if (pool_ && SUCCEEDED(pool_->QueryInterface(IID_Closable, (void**)c.GetAddressOf()))) c->Close();
        session_.Reset(); pool_.Reset(); item_.Reset(); wdev_.Reset(); dev_.Reset(); hwnd = nullptr;
    }
    bool IsOpen() const { return pool_ != nullptr; }
    int64_t frames = 0;          // frames received since Open

    // Takes the newest frame, if there is one. tex/contentW/contentH: the picture (only the top-left contentW x contentH
    // of tex is the window; the rest is unused). Returns true if a new frame came. Call Done() after copying.
    bool Next(ComPtr<ID3D11Texture2D>& tex, UINT& contentW, UINT& contentH) {
        if (!pool_) return false;
        ComPtr<IDirect3D11CaptureFrame> f, newer;
        while (SUCCEEDED(pool_->TryGetNextFrame(newer.ReleaseAndGetAddressOf())) && newer) f = newer;   // skip to the newest
        if (!f) return false;
        SizeInt32 cs{};
        f->get_ContentSize(&cs);
        ComPtr<IInspectable> surf; ComPtr<IDirect3DDxgiInterfaceAccess> acc;
        if (FAILED(f->get_Surface(surf.GetAddressOf())) || FAILED(surf->QueryInterface(IID_DxgiAccess, (void**)acc.GetAddressOf()))) return false;
        if (FAILED(acc->GetInterface(__uuidof(ID3D11Texture2D), (void**)tex.ReleaseAndGetAddressOf()))) return false;
        D3D11_TEXTURE2D_DESC d; tex->GetDesc(&d);
        contentW = (UINT)std::max(2, std::min<INT32>(cs.Width, (INT32)d.Width)) & ~1u;
        contentH = (UINT)std::max(2, std::min<INT32>(cs.Height, (INT32)d.Height)) & ~1u;
        frame_ = f;
        // the window changed size: the pool follows (the next frames come in the new size)
        if (cs.Width > 0 && cs.Height > 0 && (cs.Width != size_.Width || cs.Height != size_.Height)) { size_ = cs; resize_ = true; }
        frames++;
        return true;
    }
    void Done() {
        frame_.Reset();
        if (resize_ && pool_) { resize_ = false; pool_->Recreate(wdev_.Get(), kBGRA8, 2, size_); }
    }
    ~WindowCapture() { Close(); }

private:
    ComPtr<IGraphicsCaptureItem> item_;
    ComPtr<IInspectable> wdev_;
    ComPtr<IDirect3D11CaptureFramePool> pool_;
    ComPtr<IGraphicsCaptureSession> session_;
    ComPtr<IDirect3D11CaptureFrame> frame_;
    ComPtr<ID3D11Device> dev_;
    SizeInt32 size_{};
    bool resize_ = false;
    bool Fail(const char* what, HRESULT hr) {
        char b[160]; snprintf(b, sizeof(b), "%s failed (0x%08lX)", what, (unsigned long)hr);
        error = b; Close(); return false;
    }
};

} // namespace wgc
} // namespace rec
