/* Windows Graphics Capture provides genuine scRGB when a driver's desktop
 * duplication interface cannot. Only active HDR outputs enter this fallback. */
#include "hdr.h"
#include <inspectable.h>
#include <winstring.h>

typedef struct {
    int w, h;
} CaptureSize;
/* WinRT metadata interfaces used here are missing from older MinGW headers. */
typedef struct CaptureItemInterop CaptureItemInterop;
typedef struct FramePoolFactory FramePoolFactory;
typedef struct FramePool FramePool;
typedef struct Session Session;
typedef struct Frame Frame;
typedef struct DxgiAccess DxgiAccess;
typedef struct CursorOptions CursorOptions;
typedef struct Closable Closable;
struct CaptureItemInterop {
    const struct {
        IUnknownVtbl base;
        void *for_window;
        HRESULT(WINAPI *for_monitor)(CaptureItemInterop *, HMONITOR, REFIID, void **);
    } *vt;
};
struct FramePoolFactory {
    const struct {
        IInspectableVtbl base;
        HRESULT(WINAPI *create)(FramePoolFactory *, IInspectable *, int, int, CaptureSize, FramePool **);
    } *vt;
};
struct FramePool {
    const struct {
        IInspectableVtbl base;
        HRESULT(WINAPI *recreate)(FramePool *, IInspectable *, int, int, CaptureSize);
        HRESULT(WINAPI *next)(FramePool *, Frame **);
        void *subscribe, *unsubscribe;
        HRESULT(WINAPI *session)(FramePool *, IInspectable *, Session **);
    } *vt;
};
struct Session {
    const struct {
        IInspectableVtbl base;
        HRESULT(WINAPI *start)(Session *);
    } *vt;
};
struct Frame {
    const struct {
        IInspectableVtbl base;
        HRESULT(WINAPI *surface)(Frame *, IInspectable **);
        void *time;
        HRESULT(WINAPI *size)(Frame *, CaptureSize *);
    } *vt;
};
struct DxgiAccess {
    const struct {
        IUnknownVtbl base;
        HRESULT(WINAPI *get)(DxgiAccess *, REFIID, void **);
    } *vt;
};
struct CursorOptions {
    const struct {
        IInspectableVtbl base;
        void *get;
        HRESULT(WINAPI *set)(CursorOptions *, BOOLEAN);
    } *vt;
};
struct Closable {
    const struct {
        IInspectableVtbl base;
        HRESULT(WINAPI *close)(Closable *);
    } *vt;
};

static const GUID iid_interop = {0x3628e81b, 0x3cac, 0x4c60, {0xb7, 0xf4, 0x23, 0xce, 0x0e, 0x0c, 0x33, 0x56}};
static const GUID iid_item = {0x79c3f95b, 0x31f7, 0x4ec2, {0xa4, 0x64, 0x63, 0x2e, 0xf5, 0xd3, 0x07, 0x60}};
static const GUID iid_pool = {0x589b103f, 0x6bbc, 0x5df5, {0xa9, 0x91, 0x02, 0xe2, 0x8b, 0x3b, 0x66, 0xd5}};
static const GUID iid_cursor = {0x2c39ae40, 0x7d2e, 0x5044, {0x80, 0x4e, 0x8b, 0x67, 0x99, 0xd4, 0xcf, 0x9e}};
static const GUID iid_access = {0xa9b3d012, 0x3df2, 0x4ee3, {0xb8, 0xd1, 0x86, 0x95, 0xf4, 0x57, 0xd3, 0xc1}};
static const GUID iid_close = {0x30d5a829, 0x7fa4, 0x4026, {0x83, 0xbb, 0xd7, 0x5b, 0xae, 0x4e, 0xa9, 0x9e}};
static const GUID iid_dxdevice = {0x54ec77fa, 0x1377, 0x44e6, {0x8c, 0x32, 0x88, 0xfd, 0x5f, 0x44, 0xc8, 0x4c}};
static const GUID iid_texture = {0x6f15aaf2, 0xd208, 0x4e89, {0x9a, 0xb4, 0x48, 0x95, 0x35, 0xd3, 0x4f, 0x9c}};
static void release(void *p)
{
    if (p)
        IUnknown_Release((IUnknown *)p);
}
static void close_object(void *p)
{
    Closable *c = NULL;
    if (p && SUCCEEDED(IUnknown_QueryInterface((IUnknown *)p, &iid_close, (void **)&c))) {
        c->vt->close(c);
        release(c);
    }
    release(p);
}

typedef struct {
    HRESULT(WINAPI *string)(PCWSTR, UINT32, HSTRING *);
    HRESULT(WINAPI *del)(HSTRING);
    HRESULT(WINAPI *factory)(HSTRING, REFIID, void **);
} Activation;

struct HdrWgc {
    HMODULE runtime, d3d;
    void(WINAPI *uninit)(void);
    ID3D11Device *dev;
    ID3D11DeviceContext *ctx;
    IInspectable *runtime_device;
    Session *session;
    FramePool *pool;
    Frame *frame;
    ID3D11Texture2D *texture, *stage;
    HMONITOR mon;
    RECT monitor, area;
    WCHAR name[CCHDEVICENAME];
    UINT white;
    HdrTransfer *transfer;
    bool confirmed_hdr;
    ULONGLONG checked, resize_deadline;
    uint32_t *clean;
};
void shot_wgc_close(HdrWgc *c)
{
    if (!c)
        return;
    release(c->texture);
    close_object(c->frame);
    close_object(c->session);
    close_object(c->pool);
    release(c->runtime_device);
    release(c->stage);
    release(c->ctx);
    release(c->dev);
    mem_free(c->clean);
    mem_free(c->transfer);
    if (c->uninit)
        c->uninit();
    if (c->d3d)
        FreeLibrary(c->d3d);
    if (c->runtime)
        FreeLibrary(c->runtime);
    mem_free(c);
}
static HRESULT activate(const Activation *a, PCWSTR name, REFIID iid, void **out)
{
    HSTRING s = NULL;
    HRESULT hr = a->string(name, lstrlenW(name), &s);
    if (SUCCEEDED(hr)) {
        hr = a->factory(s, iid, out);
        a->del(s);
    }
    return hr;
}
/* GraphicsCapture can finish internal work on the MTA after Close returns.
 * Hold one process-lifetime MTA usage cookie only if we reach a usable WGC
 * session. Individual sessions, devices and capture threads still close normally. */
static INIT_ONCE mta_once = INIT_ONCE_STATIC_INIT;
static void *mta_cookie;
static BOOL CALLBACK keep_capture_mta(PINIT_ONCE once, void *runtime, void **context)
{
    HRESULT (WINAPI *increment)(void **) = (void *)GetProcAddress((HMODULE)runtime, "CoIncrementMTAUsage");
    return increment && SUCCEEDED(increment(&mta_cookie));
}

HdrWgc *shot_wgc_open(HMONITOR mon, bool confirmed_hdr)
{
    MONITORINFOEXW mi = {.cbSize = sizeof mi};
    if (!mon || !GetMonitorInfoW(mon, (MONITORINFO *)&mi))
        return NULL;
    UINT white = shot_active_hdr_white(mi.szDevice, confirmed_hdr);
    if (!white)
        return NULL;
    HdrWgc *c = mem_alloc(sizeof *c);
    if (!c)
        return NULL;
    c->confirmed_hdr = confirmed_hdr;
    c->mon = mon;
    c->monitor = mi.rcMonitor;
    c->white = white;
    c->checked = GetTickCount64();
    lstrcpynW(c->name, mi.szDevice, COUNTOF(c->name));
    c->runtime = LoadLibraryExW(L"combase.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
    c->d3d = LoadLibraryExW(L"d3d11.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
    HRESULT hr = E_NOINTERFACE;
    CaptureItemInterop *interop = NULL;
    FramePoolFactory *factory = NULL;
    CursorOptions *cursor = NULL;
    IInspectable *item = NULL, *rtdev = NULL;
    IDXGIDevice *dx = NULL;
    if (!c->runtime || !c->d3d)
        goto done;
    HRESULT(WINAPI * init)(UINT) = (void *)GetProcAddress(c->runtime, "RoInitialize");
    void(WINAPI * uninit)(void) = (void *)GetProcAddress(c->runtime, "RoUninitialize");
    Activation a = {(void *)GetProcAddress(c->runtime, "WindowsCreateString"),
                    (void *)GetProcAddress(c->runtime, "WindowsDeleteString"),
                    (void *)GetProcAddress(c->runtime, "RoGetActivationFactory")};
    PFN_D3D11_CREATE_DEVICE create = (void *)GetProcAddress(c->d3d, "D3D11CreateDevice");
    HRESULT(WINAPI * wrap)(IDXGIDevice *, IInspectable **) =
        (void *)GetProcAddress(c->d3d, "CreateDirect3D11DeviceFromDXGIDevice");
    if (!init || !uninit || !a.string || !a.del || !a.factory || !create || !wrap)
        goto done;
    hr = init(1); /* Capture runs in an MTA. */
    if (SUCCEEDED(hr))
        c->uninit = uninit;
    else if (hr != RPC_E_CHANGED_MODE)
        goto done;
    hr = activate(&a, L"Windows.Graphics.Capture.GraphicsCaptureItem", &iid_interop, (void **)&interop);
    if (SUCCEEDED(hr))
        hr = interop->vt->for_monitor(interop, mon, &iid_item, (void **)&item);
    if (SUCCEEDED(hr))
        hr = activate(&a, L"Windows.Graphics.Capture.Direct3D11CaptureFramePool", &iid_pool, (void **)&factory);
    if (FAILED(hr))
        goto done;
    hr = create(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, D3D11_CREATE_DEVICE_BGRA_SUPPORT, NULL, 0, D3D11_SDK_VERSION,
                &c->dev, NULL, &c->ctx);
    if (FAILED(hr))
        hr = create(NULL, D3D_DRIVER_TYPE_WARP, NULL, D3D11_CREATE_DEVICE_BGRA_SUPPORT, NULL, 0, D3D11_SDK_VERSION,
                    &c->dev, NULL, &c->ctx);
    if (SUCCEEDED(hr))
        hr = ID3D11Device_QueryInterface(c->dev, &iid_dxdevice, (void **)&dx);
    if (SUCCEEDED(hr))
        hr = wrap(dx, &rtdev);
    CaptureSize size = {mi.rcMonitor.right - mi.rcMonitor.left, mi.rcMonitor.bottom - mi.rcMonitor.top};
    if (SUCCEEDED(hr))
        hr = factory->vt->create(factory, rtdev, DXGI_FORMAT_R16G16B16A16_FLOAT, 2, size, &c->pool);
    if (SUCCEEDED(hr))
        hr = c->pool->vt->session(c->pool, item, &c->session);
    if (SUCCEEDED(hr))
        hr = IUnknown_QueryInterface((IUnknown *)c->session, &iid_cursor, (void **)&cursor);
    if (SUCCEEDED(hr))
        hr = cursor->vt->set(cursor, FALSE); /* the recorder composites its own optional cursor */
    if (SUCCEEDED(hr) && !InitOnceExecuteOnce(&mta_once, keep_capture_mta, c->runtime, NULL))
        hr = E_FAIL;
    if (SUCCEEDED(hr))
        hr = c->session->vt->start(c->session);
    if (SUCCEEDED(hr)) {
        c->runtime_device = rtdev;
        rtdev = NULL;
    }
done:
    release(cursor);
    release(rtdev);
    release(dx);
    release(factory);
    release(item);
    release(interop);
    if (FAILED(hr)) {
        shot_wgc_close(c);
        return NULL;
    }
    return c;
}

static HRESULT take_frame(HdrWgc *c, Frame *frame)
{
    CaptureSize size = {0};
    IInspectable *surface = NULL;
    DxgiAccess *access = NULL;
    ID3D11Texture2D *tex = NULL;
    HRESULT hr = frame->vt->size(frame, &size);
    if (SUCCEEDED(hr) &&
        (size.w != c->monitor.right - c->monitor.left || size.h != c->monitor.bottom - c->monitor.top)) {
        close_object(frame);
        return S_FALSE; /* discard a queued frame from the former display mode */
    }
    if (SUCCEEDED(hr))
        hr = frame->vt->surface(frame, &surface);
    if (SUCCEEDED(hr))
        hr = IInspectable_QueryInterface(surface, &iid_access, (void **)&access);
    if (SUCCEEDED(hr))
        hr = access->vt->get(access, &iid_texture, (void **)&tex);
    release(access);
    release(surface);
    if (SUCCEEDED(hr)) {
        D3D11_TEXTURE2D_DESC d;
        ID3D11Texture2D_GetDesc(tex, &d);
        if (d.Format != DXGI_FORMAT_R16G16B16A16_FLOAT || d.Width < (UINT)size.w || d.Height < (UINT)size.h)
            hr = DXGI_ERROR_UNSUPPORTED;
    }
    if (FAILED(hr)) {
        release(tex);
        close_object(frame);
        return hr;
    }
    release(c->texture);
    close_object(c->frame);
    c->frame = frame;
    c->texture = tex;
    return S_OK;
}

bool shot_wgc_read(HdrWgc *c, Img *img, const RECT *area, UINT first_wait, bool repeat_on_resize)
{
    MONITORINFOEXW mi = {.cbSize = sizeof mi};
    RECT visible;
    if (!c || !GetMonitorInfoW(c->mon, (MONITORINFO *)&mi) || lstrcmpiW(c->name, mi.szDevice) ||
        !IntersectRect(&visible, area, &mi.rcMonitor) || !EqualRect(&visible, area))
        return false;
    if (!EqualRect(&mi.rcMonitor, &c->monitor)) {
        release(c->texture);
        c->texture = NULL;
        close_object(c->frame);
        c->frame = NULL;
        CaptureSize size = {mi.rcMonitor.right - mi.rcMonitor.left, mi.rcMonitor.bottom - mi.rcMonitor.top};
        if (FAILED(c->pool->vt->recreate(c->pool, c->runtime_device, DXGI_FORMAT_R16G16B16A16_FLOAT, 2, size)))
            return false;
        c->monitor = mi.rcMonitor;
        c->checked = 0;
        c->resize_deadline = GetTickCount64() + 1000;
    }
    UINT w = img->w, h = img->h;
    if ((LONG)w != area->right - area->left || (LONG)h != area->bottom - area->top)
        return false;
    bool changed = !EqualRect(area, &c->area);
    ULONGLONG now = GetTickCount64();
    if (now - c->checked >= 500) {
        UINT white = shot_active_hdr_white(c->name, c->confirmed_hdr);
        if (!white)
            return false;
        changed |= white != c->white;
        c->white = white;
        c->checked = now;
    }
    /* During a resize the pool can be briefly empty. Only a running recorder
     * may repeat the last clean pixels of the same, still-visible region. */
    bool repeat = repeat_on_resize && c->resize_deadline && now < c->resize_deadline &&
                  c->clean && EqualRect(area, &c->area);
    ULONGLONG deadline = now + (repeat ? 0 : first_wait);
    for (int received = 0; received < 2;) {
        Frame *frame = NULL;
        if (FAILED(c->pool->vt->next(c->pool, &frame)))
            return false;
        if (frame) {
            HRESULT hr = take_frame(c, frame);
            if (FAILED(hr))
                return false;
            if (hr == S_OK) {
                c->resize_deadline = 0;
                changed = true;
                received++;
            } else if (GetTickCount64() >= deadline)
                break;
        } else if (!c->frame && GetTickCount64() < deadline) {
            Sleep(2);
        } else
            break;
    }
    if (!c->frame) {
        if (repeat) memcpy(img->px, c->clean, (size_t)w * h * 4);
        return repeat;
    }
    if (!c->stage || c->area.right - c->area.left != (int)w || c->area.bottom - c->area.top != (int)h) {
        release(c->stage);
        c->stage = NULL;
        mem_free(c->clean);
        c->clean = mem_alloc((size_t)w * h * 4);
        if (!c->clean)
            return false;
        D3D11_TEXTURE2D_DESC d = {.Width = w,
                                  .Height = h,
                                  .MipLevels = 1,
                                  .ArraySize = 1,
                                  .Format = DXGI_FORMAT_R16G16B16A16_FLOAT,
                                  .SampleDesc = {1, 0},
                                  .Usage = D3D11_USAGE_STAGING,
                                  .CPUAccessFlags = D3D11_CPU_ACCESS_READ};
        if (FAILED(ID3D11Device_CreateTexture2D(c->dev, &d, NULL, &c->stage)))
            return false;
        changed = true;
    }
    if (changed) {
        UINT x = area->left - mi.rcMonitor.left, y = area->top - mi.rcMonitor.top;
        D3D11_BOX box = {x, y, 0, x + w, y + h, 1};
        ID3D11DeviceContext_CopySubresourceRegion(c->ctx, (ID3D11Resource *)c->stage, 0, 0, 0, 0,
                                                  (ID3D11Resource *)c->texture, 0, &box);
        D3D11_MAPPED_SUBRESOURCE map;
        if (FAILED(ID3D11DeviceContext_Map(c->ctx, (ID3D11Resource *)c->stage, 0, D3D11_MAP_READ, 0, &map)))
            return false;
        bool ok = shot_scrgb_to_bgra(&c->transfer, c->clean, w, map.pData, map.RowPitch, w, h, c->white);
        ID3D11DeviceContext_Unmap(c->ctx, (ID3D11Resource *)c->stage, 0);
        if (!ok)
            return false;
        c->area = *area;
    }
    memcpy(img->px, c->clean, (size_t)w * h * 4);
    return true;
}
/* A synchronous command may arrive as WM_COPYDATA on the UI STA. WinRT capture
 * must run independently of that call and of the UI's WIC apartment. Reuse the
 * monitor session while the picker/scroll UI is active, then release it. */
static struct {
    SRWLOCK lock;
    HANDLE thread, wake, done;
    HMONITOR monitor;
    RECT area;
    Img *destination;
    bool hdr, ok;
} snapshots;

static DWORD WINAPI snapshot_worker(void *unused)
{
    HdrWgc *capture = NULL;
    while (WaitForSingleObject(snapshots.wake, 500) == WAIT_OBJECT_0) {
        if (capture && capture->mon != snapshots.monitor) {
            shot_wgc_close(capture);
            capture = NULL;
        }
        if (!capture)
            capture = shot_wgc_open(snapshots.monitor, snapshots.hdr);
        snapshots.ok = shot_wgc_read(capture, snapshots.destination, &snapshots.area, 250, false);
        if (!snapshots.ok) {
            shot_wgc_close(capture);
            capture = NULL;
        }
        SetEvent(snapshots.done);
    }
    shot_wgc_close(capture);
    return 0;
}

static void close_snapshot_handles(void)
{
    if (snapshots.thread)
        CloseHandle(snapshots.thread);
    if (snapshots.wake)
        CloseHandle(snapshots.wake);
    if (snapshots.done)
        CloseHandle(snapshots.done);
    snapshots.thread = snapshots.wake = snapshots.done = NULL;
}

bool shot_wgc_snapshot(Img *img, const RECT *area)
{
    HMONITOR monitor = MonitorFromRect(area, MONITOR_DEFAULTTONULL);
    if (!monitor)
        return false;
    bool ok = false;
    AcquireSRWLockExclusive(&snapshots.lock);
    snapshots.hdr = shot_has_hdr(area);
    snapshots.monitor = monitor;
    snapshots.area = *area;
    snapshots.destination = img;
    for (int attempt = 0; attempt < 2; attempt++) {
        if (!snapshots.thread) {
            snapshots.wake = CreateEventW(NULL, FALSE, FALSE, NULL);
            snapshots.done = CreateEventW(NULL, FALSE, FALSE, NULL);
            if (snapshots.wake && snapshots.done)
                snapshots.thread = CreateThread(NULL, 0, snapshot_worker, NULL, 0, NULL);
            if (!snapshots.thread) {
                close_snapshot_handles();
                break;
            }
        }
        SetEvent(snapshots.wake);
        HANDLE wait[] = {snapshots.done, snapshots.thread};
        if (WaitForMultipleObjects(2, wait, FALSE, INFINITE) == WAIT_OBJECT_0) {
            ok = snapshots.ok;
            break;
        }
        /* The idle thread ended just as this caller requested a frame. */
        close_snapshot_handles();
    }
    ReleaseSRWLockExclusive(&snapshots.lock);
    return ok;
}
