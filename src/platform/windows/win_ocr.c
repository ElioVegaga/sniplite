/*
 * win_ocr.c
 *
 * Local Windows.Media.Ocr recognition on a worker thread. The daemon owns
 * delivery so clipboard and result-window callbacks stay on the UI thread.
 */

#define COBJMACROS
#define WIDL_using_Windows_Storage_Streams
#include "win_platform.h"
#include <roapi.h>
#include <winstring.h>
#include <initguid.h>
#include <asyncinfo.h>
#include <robuffer.h>
#include <stdlib.h>
#include <math.h>
#include <string.h>

/* Zig's MinGW headers include the WinRT base interfaces, but not these projections. */
static const GUID kBufferFactory = {
    0x71af914d, 0xc10f, 0x484b, { 0xbc, 0x50, 0x14, 0xbc, 0x62, 0x3b, 0x3a, 0x27 }
};
static const GUID kBitmapStatics = {
    0xdf0385db, 0x672f, 0x4a9d, { 0x80, 0x6e, 0xc2, 0x44, 0x2f, 0x34, 0x3e, 0x86 }
};
static const GUID kOcrStatics = {
    0x5bffa85a, 0x3384, 0x3540, { 0x99, 0x40, 0x69, 0x91, 0x20, 0xd4, 0x28, 0xa8 }
};

typedef IInspectable object_t;
typedef struct { float x, y, w, h; } word_rect_t;

/* Typed WinRT vtable prefixes, in the order declared in the Windows metadata. */
typedef struct {
    IInspectableVtbl base;
    HRESULT (STDMETHODCALLTYPE *create)(object_t *, UINT32, object_t **);
} buffer_factory_t;

typedef struct {
    IInspectableVtbl base;
    void *get_capacity, *get_length;
    HRESULT (STDMETHODCALLTYPE *put_length)(object_t *, UINT32);
} buffer_t;

typedef struct {
    IInspectableVtbl base;
    void *copy, *convert, *convert_alpha, *from_buffer;
    HRESULT (STDMETHODCALLTYPE *from_buffer_alpha)(object_t *, object_t *, int, int, int, int, object_t **);
} bitmap_statics_t;

typedef struct {
    IInspectableVtbl base;
    HRESULT (STDMETHODCALLTYPE *max_dimension)(object_t *, UINT32 *);
    void *languages, *supported, *from_language;
    HRESULT (STDMETHODCALLTYPE *from_profile)(object_t *, object_t **);
} ocr_statics_t;

typedef struct {
    IInspectableVtbl base;
    HRESULT (STDMETHODCALLTYPE *recognize_async)(object_t *, object_t *, object_t **);
} ocr_engine_t;

typedef struct {
    IInspectableVtbl base;
    void *put_completed, *get_completed;
    HRESULT (STDMETHODCALLTYPE *get_results)(object_t *, object_t **);
} operation_t;

typedef struct {
    IInspectableVtbl base;
    HRESULT (STDMETHODCALLTYPE *get_at)(object_t *, UINT32, object_t **);
    HRESULT (STDMETHODCALLTYPE *size)(object_t *, UINT32 *);
} vector_view_t;

typedef struct {
    IInspectableVtbl base;
    HRESULT (STDMETHODCALLTYPE *lines)(object_t *, object_t **);
    HRESULT (STDMETHODCALLTYPE *text_angle)(object_t *, object_t **);
} ocr_result_t;

typedef struct {
    IInspectableVtbl base;
    HRESULT (STDMETHODCALLTYPE *value)(object_t *, double *);
} angle_ref_t;

typedef struct {
    IInspectableVtbl base;
    HRESULT (STDMETHODCALLTYPE *words)(object_t *, object_t **);
    HRESULT (STDMETHODCALLTYPE *text)(object_t *, HSTRING *);
} ocr_line_t;

typedef struct {
    IInspectableVtbl base;
    HRESULT (STDMETHODCALLTYPE *bounds)(object_t *, word_rect_t *);
} ocr_word_t;

#define METHODS(obj, type) ((const type *)((obj)->lpVtbl))

typedef struct win_ocr_job {
    HWND daemon;
    snip_ocr_callback_t callback;
    void *user_data;
    uint32_t *pixels;
    int32_t width, height;
    bool table;
    char *text;
    size_t length;
    LONG done;
    HRESULT status;
#ifdef SNIP_OFFLINE_OCR
    HANDLE mapping;
    void *view;
#endif
} win_ocr_job_t;

static void release_pixels(win_ocr_job_t *job) {
#ifdef SNIP_OFFLINE_OCR
    if (job->mapping) {
        if (job->view) UnmapViewOfFile(job->view);
        CloseHandle(job->mapping);
        job->mapping = NULL;
        job->view = NULL;
        job->pixels = NULL;
        return;
    }
#endif
    free(job->pixels);
    job->pixels = NULL;
}

static void release_object(object_t *obj) {
    if (obj) IInspectable_Release(obj);
}

/* Acquire a WinRT class factory lazily on the worker's MTA. */
static HRESULT factory(const wchar_t *name, REFIID iid, object_t **out) {
    HSTRING id = NULL;
    HRESULT hr = WindowsCreateString(name, (UINT32)wcslen(name), &id);
    if (SUCCEEDED(hr)) {
        hr = RoGetActivationFactory(id, iid, (void **)out);
        WindowsDeleteString(id);
    }
    return hr;
}

/* Pack a top-down BGRA selection into an opaque SoftwareBitmap. */
static HRESULT create_bitmap(win_ocr_job_t *job, object_t **bitmap) {
    object_t *buffers = NULL, *buffer = NULL, *bitmaps = NULL;
    IBufferByteAccess *access = NULL;
    BYTE *dst = NULL;
    UINT32 size = (UINT32)job->width * (UINT32)job->height * 4;
    HRESULT hr = factory(L"Windows.Storage.Streams.Buffer", &kBufferFactory, &buffers);
    if (SUCCEEDED(hr)) hr = METHODS(buffers, buffer_factory_t)->create(buffers, size, &buffer);
    if (SUCCEEDED(hr)) hr = METHODS(buffer, buffer_t)->put_length(buffer, size);
    if (SUCCEEDED(hr)) hr = IInspectable_QueryInterface(buffer, &IID_IBufferByteAccess, (void **)&access);
    if (SUCCEEDED(hr)) hr = IBufferByteAccess_Buffer(access, &dst);
    if (SUCCEEDED(hr)) {
        memcpy(dst, job->pixels, size);
        release_pixels(job);
        hr = factory(L"Windows.Graphics.Imaging.SoftwareBitmap", &kBitmapStatics, &bitmaps);
    }
    if (SUCCEEDED(hr)) {
        enum { bgra8 = 87, ignore_alpha = 2 };
        hr = METHODS(bitmaps, bitmap_statics_t)->from_buffer_alpha(
            bitmaps, buffer, bgra8, job->width, job->height, ignore_alpha, bitmap);
    }
    if (access) IBufferByteAccess_Release(access);
    release_object(bitmaps);
    release_object(buffer);
    release_object(buffers);
    return hr;
}

/* Reconstruct each line's extent from the words returned by Windows.Media.Ocr. */
static bool line_bounds(object_t *line, snip_rect_t *rect) {
    object_t *words = NULL;
    UINT32 count = 0;
    if (FAILED(METHODS(line, ocr_line_t)->words(line, &words))) return false;
    HRESULT hr = METHODS(words, vector_view_t)->size(words, &count);
    for (UINT32 i = 0; SUCCEEDED(hr) && i < count; i++) {
        object_t *word = NULL;
        word_rect_t r;
        hr = METHODS(words, vector_view_t)->get_at(words, i, &word);
        if (SUCCEEDED(hr)) hr = METHODS(word, ocr_word_t)->bounds(word, &r);
        release_object(word);
        if (FAILED(hr)) break;
        if (!i || r.x < rect->left) rect->left = (int32_t)r.x;
        if (!i || r.y < rect->top) rect->top = (int32_t)r.y;
        if (!i || r.x + r.w > rect->right) rect->right = (int32_t)(r.x + r.w);
        if (!i || r.y + r.h > rect->bottom) rect->bottom = (int32_t)(r.y + r.h);
    }
    release_object(words);
    return SUCCEEDED(hr) && count > 0;
}

/* Windows separates individual Han glyphs with spaces, even inside a word. */
static bool is_han(wchar_t c) {
    return (c >= 0x3400 && c <= 0x9fff) || (c >= 0xf900 && c <= 0xfaff);
}

static char *line_text(HSTRING str, size_t *len) {
    UINT32 count = 0;
    const wchar_t *wide = WindowsGetStringRawBuffer(str, &count);
    if (count > (UINT32)(INT_MAX / 3)) return NULL;
    int cap = (int)count * 3;
    char *text = (char *)malloc((size_t)cap + 1);
    if (!text) return NULL;
    int start = 0, bytes = 0;
    for (int i = 1; i + 1 < (int)count; i++) {
        if (wide[i] != L' ' || !is_han(wide[i - 1]) || !is_han(wide[i + 1])) continue;
        bytes += WideCharToMultiByte(CP_UTF8, 0, wide + start, i - start, text + bytes, cap - bytes, NULL, NULL);
        start = i + 1;
    }
    if (start < (int)count) {
        bytes += WideCharToMultiByte(CP_UTF8, 0, wide + start, (int)count - start, text + bytes, cap - bytes, NULL, NULL);
    }
    text[bytes] = 0;
    *len = (size_t)bytes;
    return text;
}

/* On sparse tables Windows can infer a tilt from a diagonal pair of cells.
 * Compare row alignment before and after mapping the recognized centers back
 * to the image. Preserve already aligned rows in a genuinely tilted capture. */
static int alignment(const snip_rect_t *boxes, UINT32 count) {
    int score = 0;
    for (UINT32 i = 0; i < count; ++i) {
        snip_rect_t a = boxes[i];
        int best = 0;
        for (UINT32 j = 0; j < count; ++j) {
            snip_rect_t b = boxes[j];
            if (a.left < b.right && a.right > b.left) continue;
            int height = min(a.bottom - a.top, b.bottom - b.top);
            int delta = abs(a.top + a.bottom - b.top - b.bottom);
            if (delta < height) {
                int weight = 100 - 100 * delta / height;
                if (weight > best) best = weight;
            }
        }
        score += best;
    }
    return score;
}

static void align_table(object_t *result, snip_rect_t *boxes, UINT32 count, int width, int height) {
    object_t *angle = NULL;
    if (count < 4 || FAILED(METHODS(result, ocr_result_t)->text_angle(result, &angle)) || !angle) return;
    double degrees = 0;
    HRESULT hr = METHODS(angle, angle_ref_t)->value(angle, &degrees);
    release_object(angle);
    if (FAILED(hr) || !isfinite(degrees) || fabs(degrees) < 0.1 || fabs(degrees) >= 45) return;
    snip_rect_t *mapped = malloc(count * sizeof(*mapped));
    if (!mapped) return;
    double radians = degrees * (3.141592653589793 / 180);
    double s = sin(radians), c = cos(radians);
    for (UINT32 i = 0; i < count; ++i) {
        snip_rect_t r = boxes[i];
        double x = (r.left + r.right - width) * 0.5, y = (r.top + r.bottom - height) * 0.5;
        int dx = (int)round((c - 1) * x - s * y);
        int dy = (int)round(s * x + (c - 1) * y);
        mapped[i] = (snip_rect_t){r.left + dx, r.top + dy, r.right + dx, r.bottom + dy};
    }
    if (alignment(mapped, count) > alignment(boxes, count))
        memcpy(boxes, mapped, count * sizeof(*mapped));
    free(mapped);
}

/* Both engines use the same table layout and Win32 line endings. */
static HRESULT format_lines(win_ocr_job_t *job, char **texts, size_t *lens, snip_rect_t *rects,
                            UINT32 count, size_t total, bool table) {
    HRESULT hr = S_OK;
    size_t cap = total + (table ? (size_t)count * 64 : 0);
    job->text = (char *)malloc(cap);
    if (!job->text) hr = E_OUTOFMEMORY;
    else if (table) {
        job->length = snip_core_format_ocr_table(rects, (const char *const *)texts, lens, count, job->text, cap);
    }
    if (job->text && !job->length) {
        for (UINT32 i = 0; i < count; i++) {
            if (!lens[i]) continue;
            if (job->length) {
                job->text[job->length++] = '\r';
                job->text[job->length++] = '\n';
            }
            memcpy(job->text + job->length, texts[i], lens[i]);
            job->length += lens[i];
        }
        job->text[job->length] = 0;
    } else if (job->length) {
        /* The shared formatter emits LF. Win32 multiline edits expect CRLF. */
        size_t end = job->length;
        for (size_t i = 0; i < job->length; i++) end += job->text[i] == '\n';
        size_t i = job->length;
        job->length = end;
        job->text[end] = 0;
        while (i) {
            char c = job->text[--i];
            job->text[--end] = c;
            if (c == '\n') job->text[--end] = '\r';
        }
    }
    return hr;
}

#ifdef SNIP_OFFLINE_OCR
/* The module lends UTF-8 spans for one callback. Its detector caps the
 * number of boxes at 4000. This scratch lives only on the OCR worker. */
typedef struct {
    UINT32 count;
    bool failed;
    size_t total;
    char *texts[4000];
    size_t lens[4000];
    snip_rect_t rects[4000];
} offline_lines_t;

static void __cdecl collect_line(void *ctx, int left, int top, int right, int bottom,
                                 const char *text, int bytes) {
    offline_lines_t *lines = ctx;
    if (lines->failed || bytes <= 0) return;
    UINT32 i = lines->count;
    if (i == ARRAYSIZE(lines->texts) || !(lines->texts[i] = malloc((size_t)bytes))) {
        lines->failed = true;
        return;
    }
    memcpy(lines->texts[i], text, bytes);
    lines->lens[i] = bytes;
    lines->rects[i] = (snip_rect_t){left, top, right, bottom};
    lines->total += (size_t)bytes + 2;
    lines->count++;
}

static HRESULT offline_recognize(win_ocr_job_t *job) {
    offline_lines_t *lines = calloc(1, sizeof(*lines));
    if (!lines) return E_OUTOFMEMORY;
    HRESULT hr = E_FAIL;
    if (win_ocr_offline(job->pixels, job->width, job->height, collect_line, lines) && !lines->failed) {
        bool table = job->table && lines->count > 1 && lines->count <= 1024;
        hr = lines->count ? format_lines(job, lines->texts, lines->lens, lines->rects, lines->count,
                                         lines->total + 1, table) : S_FALSE;
    }
    for (UINT32 i = 0; i < lines->count; ++i) free(lines->texts[i]);
    free(lines);
    return hr;
}

/* The inference runtime retains a large heap after the last session exits.
 * Run it in a short-lived copy of this EXE. One unnamed mapping holds the
 * pixels and, on success, the UTF-8 result. No image is written to disk. */
typedef struct {
    DWORD width, height, table, length;
} exchange_t;

static size_t exchange_size(int width, int height) {
    size_t bytes = (size_t)width * height * 4;
    return max(bytes, 65536) + sizeof(exchange_t);
}

int win_ocr_child(const char *handle) {
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
    char *end;
    ULONG id = strtoul(handle, &end, 10);
    if (!id || *end) return 1;
    HANDLE map = (HANDLE)(uintptr_t)id;
    void *pixels = MapViewOfFile(map, FILE_MAP_WRITE, 0, 0, 0);
    if (!pixels) return 1;
    MEMORY_BASIC_INFORMATION region;
    int code = 1;
    if (VirtualQuery(pixels, &region, sizeof(region)) && region.RegionSize >= 65536 + sizeof(exchange_t)) {
        exchange_t *info = pixels;
        int w = info->width, h = info->height;
        if (w > 0 && h > 0 && (int64_t)w * h <= (1 << 28) && exchange_size(w, h) <= region.RegionSize) {
            win_ocr_job_t job = {.pixels = (uint32_t *)(info + 1), .width = w, .height = h, .table = !!info->table};
            if (SUCCEEDED(offline_recognize(&job)) && job.length <= exchange_size(w, h) - sizeof(*info)) {
                if (job.length) memcpy(info + 1, job.text, job.length);
                info->length = (DWORD)job.length;
                code = 0;
            }
            free(job.text);
        }
    }
    UnmapViewOfFile(pixels);
    CloseHandle(map);
    return code;
}

static HRESULT run_offline(win_ocr_job_t *job) {
    wchar_t app[MAX_PATH], command[MAX_PATH + 32];
    DWORD n = GetModuleFileNameW(NULL, app, MAX_PATH);
    if (!n || n >= MAX_PATH || !job->mapping) return E_FAIL;
    wsprintfW(command, L"\"%s\" --ocr-worker=%lu", app, (DWORD)(uintptr_t)job->mapping);
    STARTUPINFOEXW si = {.StartupInfo.cb = sizeof(si)};
    PROCESS_INFORMATION pi;
    SIZE_T bytes = 0;
    InitializeProcThreadAttributeList(NULL, 1, 0, &bytes);
    si.lpAttributeList = malloc(bytes);
    if (!si.lpAttributeList) return E_OUTOFMEMORY;
    bool started = false;
    if (InitializeProcThreadAttributeList(si.lpAttributeList, 1, 0, &bytes)) {
        started = UpdateProcThreadAttribute(si.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
                     &job->mapping, sizeof(HANDLE), NULL, NULL) &&
                  CreateProcessW(app, command, NULL, NULL, TRUE, EXTENDED_STARTUPINFO_PRESENT,
                                 NULL, NULL, &si.StartupInfo, &pi);
        DeleteProcThreadAttributeList(si.lpAttributeList);
    }
    free(si.lpAttributeList);
    if (!started) return E_FAIL;
    CloseHandle(pi.hThread);
    DWORD code = 1;
    if (WaitForSingleObject(pi.hProcess, 30000) == WAIT_OBJECT_0)
        GetExitCodeProcess(pi.hProcess, &code);
    else {
        TerminateProcess(pi.hProcess, 1);
        if (WaitForSingleObject(pi.hProcess, 2000) != WAIT_OBJECT_0) {
            /* Do not hand a buffer still mapped by a stalled worker to WinRT. */
            CloseHandle(pi.hProcess);
            return HRESULT_FROM_WIN32(ERROR_TIMEOUT);
        }
    }
    CloseHandle(pi.hProcess);
    if (code != 0) return E_FAIL;
    const exchange_t *info = job->view;
    if (info->length > exchange_size(job->width, job->height) - sizeof(*info)) return E_FAIL;
    if (!info->length) return S_FALSE;
    job->text = malloc((size_t)info->length + 1);
    if (!job->text) return E_OUTOFMEMORY;
    job->length = info->length;
    memcpy(job->text, info + 1, job->length);
    job->text[job->length] = 0;
    return S_OK;
}
#endif

/* Keep UTF-8 text and optional geometry alive until all table columns are resolved. */
static HRESULT read_lines(win_ocr_job_t *job, object_t *result) {
    object_t *lines = NULL;
    UINT32 count = 0;
    HRESULT hr = METHODS(result, ocr_result_t)->lines(result, &lines);
    if (SUCCEEDED(hr)) hr = METHODS(lines, vector_view_t)->size(lines, &count);
    if (FAILED(hr) || !count) {
        release_object(lines);
        return FAILED(hr) ? hr : S_FALSE;
    }

    char **texts = (char **)calloc(count, sizeof(char *));
    size_t *lens = (size_t *)calloc(count, sizeof(size_t));
    snip_rect_t *rects = (snip_rect_t *)calloc(count, sizeof(snip_rect_t));
    if (!texts || !lens || !rects) hr = E_OUTOFMEMORY;

    bool table = job->table && count > 1 && count <= 1024;
    size_t total = 1;
    for (UINT32 i = 0; SUCCEEDED(hr) && i < count; i++) {
        object_t *line = NULL;
        HSTRING str = NULL;
        hr = METHODS(lines, vector_view_t)->get_at(lines, i, &line);
        if (SUCCEEDED(hr)) hr = METHODS(line, ocr_line_t)->text(line, &str);
        if (SUCCEEDED(hr)) {
            texts[i] = line_text(str, &lens[i]);
            if (texts[i]) {
                total += lens[i] + 2;
                if (table && !line_bounds(line, &rects[i])) table = false;
            } else hr = E_OUTOFMEMORY;
        }
        WindowsDeleteString(str);
        release_object(line);
    }
    release_object(lines);
    if (SUCCEEDED(hr) && table) align_table(result, rects, count, job->width, job->height);

    if (SUCCEEDED(hr)) hr = format_lines(job, texts, lens, rects, count, total, table);
    if (texts) for (UINT32 i = 0; i < count; i++) free(texts[i]);
    free(texts);
    free(lens);
    free(rects);
    return hr;
}

/* The WinRT operation runs off the UI thread and cannot block future captures. */
static HRESULT recognize(win_ocr_job_t *job) {
    object_t *statics = NULL, *engine = NULL, *bitmap = NULL, *op = NULL, *result = NULL;
    IAsyncInfo *info = NULL;
    UINT32 limit = 0;
    HRESULT hr = factory(L"Windows.Media.Ocr.OcrEngine", &kOcrStatics, &statics);
    if (SUCCEEDED(hr)) hr = METHODS(statics, ocr_statics_t)->max_dimension(statics, &limit);
    if (SUCCEEDED(hr) && (UINT32)max(job->width, job->height) > limit) hr = E_BOUNDS;
    if (SUCCEEDED(hr)) hr = METHODS(statics, ocr_statics_t)->from_profile(statics, &engine);
    if (SUCCEEDED(hr) && !engine) hr = HRESULT_FROM_WIN32(ERROR_NOT_SUPPORTED);
    if (SUCCEEDED(hr)) hr = create_bitmap(job, &bitmap);
    if (SUCCEEDED(hr)) hr = METHODS(engine, ocr_engine_t)->recognize_async(engine, bitmap, &op);
    if (SUCCEEDED(hr)) hr = IInspectable_QueryInterface(op, &IID_IAsyncInfo, (void **)&info);
    if (SUCCEEDED(hr)) {
        ULONGLONG start = GetTickCount64();
        AsyncStatus status = Started;
        while (SUCCEEDED(hr = IAsyncInfo_get_Status(info, &status)) && status == Started) {
            if (GetTickCount64() - start > 30000) {
                IAsyncInfo_Cancel(info);
                hr = HRESULT_FROM_WIN32(ERROR_TIMEOUT);
                break;
            }
            Sleep(8);
        }
        if (SUCCEEDED(hr)) hr = METHODS(op, operation_t)->get_results(op, &result);
        if (SUCCEEDED(hr)) hr = read_lines(job, result);
    }
    if (info) IAsyncInfo_Release(info);
    release_object(result);
    release_object(op);
    release_object(bitmap);
    release_object(engine);
    release_object(statics);
    return hr;
}

static void CALLBACK ocr_worker(PTP_CALLBACK_INSTANCE instance, void *context) {
    (void)instance;
    win_ocr_job_t *job = (win_ocr_job_t *)context;
    HWND daemon = job->daemon;
#ifdef SNIP_OFFLINE_OCR
    job->status = run_offline(job);
    if (FAILED(job->status) && job->status != HRESULT_FROM_WIN32(ERROR_TIMEOUT))
#endif
    {
        job->status = RoInitialize(RO_INIT_MULTITHREADED);
        if (SUCCEEDED(job->status)) {
            job->status = recognize(job);
            RoUninitialize();
        }
    }
    release_pixels(job);
    InterlockedExchange(&job->done, 1);
    PostMessageW(daemon, WM_OCR_READY, 0, 0);
}

/* Copy before returning: the Zig selection is released immediately after dispatch. */
bool win_ocr_recognize_async(void *ctx,
                             const uint32_t *px,
                             int32_t w,
                             int32_t h,
                             int32_t stride,
                             snip_ocr_callback_t callback,
                             void *user_data) {
    win_context_t *win = (win_context_t *)ctx;
    if (!win || !px || !callback || w <= 0 || h <= 0 || stride < w || win->ocr_job) return false;
    if ((uint32_t)w > UINT32_MAX / 4 / (uint32_t)h) return false;
    win_ocr_job_t *job = (win_ocr_job_t *)calloc(1, sizeof(*job));
    if (!job) return false;
    job->daemon = win->daemon_hwnd;
    job->callback = callback;
    job->user_data = user_data;
    job->table = snip_core_settings().ocr_table;
    job->width = w;
    job->height = h;
#ifdef SNIP_OFFLINE_OCR
    SECURITY_ATTRIBUTES sa = {sizeof(sa), NULL, TRUE};
    size_t size = exchange_size(w, h);
    if (size > MAXDWORD) {
        free(job);
        return false;
    }
    job->mapping = CreateFileMappingW(INVALID_HANDLE_VALUE, &sa, PAGE_READWRITE, 0, (DWORD)size, NULL);
    if (job->mapping) {
        exchange_t *info = MapViewOfFile(job->mapping, FILE_MAP_WRITE, 0, 0, size);
        if (info) {
            *info = (exchange_t){w, h, job->table, 0};
            job->view = info;
            job->pixels = (uint32_t *)(info + 1);
        }
    }
#else
    job->pixels = (uint32_t *)malloc((size_t)w * (size_t)h * 4);
#endif
    if (job->pixels) {
        for (int32_t y = 0; y < h; y++) {
            memcpy(job->pixels + (size_t)y * w, px + (size_t)y * stride, (size_t)w * 4);
        }
        if (TrySubmitThreadpoolCallback(ocr_worker, job, NULL)) {
            win->ocr_job = job;
            return true;
        }
    }
    release_pixels(job);
    free(job);
    return false;
}

/* Never treat an external window message as a pointer to a recognition result. */
void win_ocr_complete(win_context_t *win) {
    win_ocr_job_t *job = win->ocr_job;
    if (!job || !InterlockedCompareExchange(&job->done, 0, 1)) return;
    win->ocr_job = NULL;
    bool ok = SUCCEEDED(job->status) && job->length != 0;
    bool panel = snip_core_ocr_pending();
    job->callback(ok ? job->text : "", job->length, ok, job->user_data);
    if (!ok && !panel) {
        win_label_t text;
        const char *message = "No text was recognized.";
        if (job->status == E_BOUNDS) message = "Image too large. Select a smaller region.";
        else if (FAILED(job->status)) message = "Check the installed Windows OCR language packs.";
        MessageBoxW(NULL, win_label(text, message), L"sniplite", MB_OK | MB_ICONINFORMATION | MB_TOPMOST);
    }
    free(job->text);
    free(job);
}
