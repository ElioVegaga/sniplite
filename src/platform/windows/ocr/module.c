/* Optional PP-OCRv6 engine. Only scripts/windows/package.zig builds this
 * translation unit. The pinned 1.x source owns the model and worker state. */
#include <limits.h>
#include "engine.c"

/* Match the process heap used by the detector's non-zeroing allocations. */
void *mem_alloc(size_t n) {
    return HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, n);
}

void *mem_grow(void *p, size_t n) {
    return p ? HeapReAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, p, n) : mem_alloc(n);
}

void mem_free(void *p) {
    if (p) HeapFree(GetProcessHeap(), 0, p);
}

void str_free(Str *s) {
    mem_free(s->p);
    *s = (Str){0};
}

void str_addn(Str *s, const WCHAR *text, int n) {
    if (n <= 0 || n >= INT_MAX - s->n) return;
    int need = s->n + n + 1;
    if (need > s->cap) {
        int cap = need > INT_MAX / 2 ? need : MAXI(64, need * 2);
        WCHAR *p = mem_grow(s->p, (size_t)cap * sizeof *p);
        if (!p) return;
        s->p = p;
        s->cap = cap;
    }
    memcpy(s->p + s->n, text, (size_t)n * sizeof *text);
    s->n += n;
    s->p[s->n] = 0;
}

double now_ms(void) {
    return (double)GetTickCount64();
}

/* The host supplies a complete local directory. No packed payload or repair. */
bool ocr_packed(void) { return false; }
bool ocr_unpack(void) { return false; }
bool ocr_mend(void) { return false; }

static void release_string(char *text) {
    if (!text) return;
    OrtStatus *status = G.o.AllocatorFree(G.alloc, text);
    if (status) G.o.ReleaseStatus(status);
}

static void release_net(Net *net) {
    release_string(net->in);
    release_string(net->out);
    if (net->s) G.o.ReleaseSession(net->s);
}

/* Both session loaders and all line readers have joined on return, including
 * on partial initialization. The default allocator is borrowed from ORT. */
static void close_engine(void) {
    mem_free(G.dict_at);
    release_string(G.dict);
    release_net(&G.rec);
    release_net(&G.det);
    if (G.mem) G.o.ReleaseMemoryInfo(G.mem);
    if (G.env) G.o.ReleaseEnv(G.env);
    if (G.dll) FreeLibrary(G.dll);
    memset(&G, 0, sizeof G);
}

typedef void (__cdecl *emit_line)(void *, int, int, int, int, const char *, int);

/* Preload the verified VC runtime in dependency order. Loading ORT with a
 * broad directory search would also resolve system imports from that folder. */
static bool open_engine(const WCHAR *dir) {
    static const WCHAR *const names[] = {
        L"vcruntime140.dll", L"vcruntime140_1.dll", L"msvcp140.dll", L"msvcp140_1.dll"
    };
    HMODULE deps[COUNTOF(names)];
    WCHAR path[MAX_PATH * 2];
    int count = 0;
    for (; count < COUNTOF(names); ++count) {
        if (!find_file(dir, names[count], path, COUNTOF(path))) break;
        deps[count] = LoadLibraryExW(path, NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (!deps[count]) break;
    }
    bool loaded = count == COUNTOF(names) && ocr_load(dir, 0);
    while (count) FreeLibrary(deps[--count]);
    return loaded;
}

/* The host serializes calls. Each UTF-8 span is borrowed for one callback. */
__declspec(dllexport) int __cdecl snip_ocr_v1(const wchar_t *dir, const uint32_t *pixels,
                                            int width, int height, emit_line emit, void *ctx) {
    if (!dir || (unsigned)((dir[0] | 32) - 'a') >= 26 || dir[1] != ':' || dir[2] != '\\' ||
        !pixels || !emit || width <= 0 || height <= 0 || (int64_t)width * height > (1 << 28)) return 0;

    OcrOut out = {0};
    bool success = open_engine(dir) && ocr_run(pixels, width, width, height, 1.0f, &out);
    close_engine();
    if (success && out.n) {
        int longest = 0;
        for (int i = 0; i < out.n; ++i) longest = MAXI(longest, out.line[i].len);
        int capacity = longest <= INT_MAX / 3 ? 3 * longest : 0;
        char *buffer = capacity ? raw_alloc(capacity) : NULL;
        success = buffer != NULL;
        for (int i = 0; success && i < out.n; ++i) {
            const OcrLine *line = &out.line[i];
            int bytes = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, out.chars.p + line->text,
                                            line->len, buffer, capacity, NULL, NULL);
            if (bytes) {
                RECT r = line->rc;
                emit(ctx, r.left, r.top, r.right, r.bottom, buffer, bytes);
            } else success = false;
        }
        mem_free(buffer);
    }
    ocr_free(&out);
    return success;
}
