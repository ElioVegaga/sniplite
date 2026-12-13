/*
 * PP-OCRv6 worker for the optional macOS module. Both models and the UTF-8
 * dictionary are the ones used in sniplite 1.x. Neither the application nor
 * the worker needs an OCR service, an interpreter or a language pack.
 *
 * A request consists of two little-endian uint32_t dimensions and packed
 * BGRA8 pixels. Return one UTF-8 JSON line of [left,top,right,bottom,text]
 * tuples. EOF ends the session. An incomplete frame fails the process.
 */
#ifdef __APPLE__
#define _DARWIN_C_SOURCE
#else
#define _POSIX_C_SOURCE 200809L
#define _XOPEN_SOURCE 700
#endif
#include <limits.h>
#include <math.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <onnxruntime_c_api.h>
#ifdef __APPLE__
#include <mach-o/dyld.h>
#endif
#if defined(__aarch64__)
#include <arm_neon.h>
#endif

#define MINI(a, b) ((a) < (b) ? (a) : (b))
#define MAXI(a, b) ((a) > (b) ? (a) : (b))
#define CLAMPI(x, a, b) MINI(MAXI((x), (a)), (b))

typedef struct {
    OrtSession *s;
    char *in, *out;
} Net;

typedef struct {
    char *p;
    int n, cap;
} Str;

typedef struct {
    int left, top, right, bottom;
} Rect;

typedef struct {
    Rect rc;
    float score;
    int text, len, row;
} OcrLine;

typedef struct {
    OcrLine *line;
    int n;
    Str chars;
} OcrOut;

static const OrtApi *ort;
static struct {
    OrtEnv *env;
    OrtMemoryInfo *mem;
    OrtAllocator *alloc;
    Net det, rec;
    char *dict;
    int *dict_at;
    int ndict, workers;
} G;

static bool fail(const char *why)
{
    fprintf(stderr, "sniplite-ocr: %s\n", why);
    return false;
}

static bool ok(OrtStatus *status)
{
    if (!status) return true;
    fail(ort->GetErrorMessage(status));
    ort->ReleaseStatus(status);
    return false;
}

static bool append(Str *s, const char *text, int len)
{
    if (len < 0 || len > INT_MAX / 2 - s->n) return false;
    if (s->n + len > s->cap) {
        int capacity = MAXI(128, 2 * (s->n + len));
        char *p = realloc(s->p, (size_t)capacity);
        if (!p) return false;
        s->p = p;
        s->cap = capacity;
    }
    if (len) memcpy(s->p + s->n, text, (size_t)len);
    s->n += len;
    return true;
}

static void ocr_free(OcrOut *out)
{
    free(out->line);
    free(out->chars.p);
    *out = (OcrOut){0};
}

/* Resolve every model relative to the verified executable, independently of
 * the app's working directory. The process never creates files there. */
static bool model_directory(void)
{
    char path[PATH_MAX], resolved[PATH_MAX];
#ifdef __APPLE__
    uint32_t size = sizeof path;
    if (_NSGetExecutablePath(path, &size)) return false;
#else
    ssize_t n = readlink("/proc/self/exe", path, sizeof path);
    if (n <= 0 || (size_t)n >= sizeof path) return false;
    path[n] = 0;
#endif
    if (!realpath(path, resolved)) return false;
    char *sep = strrchr(resolved, '/');
    if (!sep) return false;
    *sep = 0;
    return chdir(resolved) == 0;
}

static void net_close(Net *net)
{
    if (net->in) ok(ort->AllocatorFree(G.alloc, net->in));
    if (net->out) ok(ort->AllocatorFree(G.alloc, net->out));
    if (net->s) ort->ReleaseSession(net->s);
}

static void close_engine(void)
{
    free(G.dict_at);
    if (G.dict) ok(ort->AllocatorFree(G.alloc, G.dict));
    net_close(&G.rec);
    net_close(&G.det);
    if (G.mem) ort->ReleaseMemoryInfo(G.mem);
    if (G.env) ort->ReleaseEnv(G.env);
}

static bool net_open(Net *net, const char *model, int threads)
{
    OrtSessionOptions *options = NULL;
    if (!ok(ort->CreateSessionOptions(&options))) return false;
    bool good = ok(ort->DisableMemPattern(options)) &&
                ok(ort->SetIntraOpNumThreads(options, threads)) &&
                ok(ort->SetSessionGraphOptimizationLevel(options, ORT_ENABLE_ALL)) &&
                ok(ort->CreateSession(G.env, model, options, &net->s)) &&
                ok(ort->SessionGetInputName(net->s, 0, G.alloc, &net->in)) &&
                ok(ort->SessionGetOutputName(net->s, 0, G.alloc, &net->out));
    ort->ReleaseSessionOptions(options);
    return good;
}

static void *open_rec(void *arg)
{
    bool *opened = arg;
    *opened = net_open(&G.rec, "PP-OCRv6_rec_tiny.onnx", MINI(G.workers, 4));
    return NULL;
}

static bool open_engine(void)
{
    if (!model_directory()) return fail("cannot locate the OCR module");
    ort = OrtGetApiBase()->GetApi(ORT_API_VERSION);
    if (!ort || !ok(ort->CreateEnv(ORT_LOGGING_LEVEL_ERROR, "sniplite", &G.env)) ||
        !ok(ort->GetAllocatorWithDefaultOptions(&G.alloc)) ||
        !ok(ort->CreateCpuMemoryInfo(OrtArenaAllocator, OrtMemTypeDefault, &G.mem)))
        return false;
    long cores = sysconf(_SC_NPROCESSORS_ONLN);
    G.workers = (int)CLAMPI(cores, 1, 6);
    pthread_t rec;
    bool loaded = false;
    bool parallel = pthread_create(&rec, NULL, open_rec, &loaded) == 0;
    bool detector = net_open(&G.det, "PP-OCRv6_det_tiny.onnx", G.workers);
    if (parallel) pthread_join(rec, NULL);
    else open_rec(&loaded);
    if (!detector || !loaded) return false;

    OrtModelMetadata *meta = NULL;
    if (!ok(ort->SessionGetModelMetadata(G.rec.s, &meta))) return false;
    bool found = ok(ort->ModelMetadataLookupCustomMetadataMap(meta, G.alloc, "character", &G.dict));
    ort->ReleaseModelMetadata(meta);
    if (!found || !G.dict) return fail("missing model dictionary");
    int count = 1, len = 0;
    for (; G.dict[len]; ++len) count += G.dict[len] == '\n';
    G.dict_at = malloc(((size_t)count + 1) * sizeof(int));
    if (!G.dict_at) return fail("out of memory");
    G.dict_at[G.ndict++] = 0;
    for (int i = 0; i < len; ++i)
        if (G.dict[i] == '\n') G.dict_at[G.ndict++] = i + 1;
    G.dict_at[G.ndict] = len + 1;
    return true;
}

#include "pipeline.inc"

static void json_text(const char *s, int n)
{
    putchar('"');
    for (int i = 0; i < n; ++i) {
        unsigned char c = (unsigned char)s[i];
        if (c == '"' || c == '\\') putchar('\\');
        if (c < 32) printf("\\u%04x", (unsigned)c);
        else putchar(c);
    }
    putchar('"');
}

static bool process(const uint32_t *pixels, int w, int h)
{
    OcrOut result = {0};
    if (!ocr_run(pixels, w, w, h, 1.0f, &result)) return false;
    putchar('[');
    for (int i = 0; i < result.n; i++) {
        const OcrLine *line = &result.line[i];
        const Rect *r = &line->rc;
        if (i) putchar(',');
        printf("[%d,%d,%d,%d,", r->left, r->top, r->right, r->bottom);
        json_text(result.chars.p + line->text, line->len);
        putchar(']');
    }
    puts("]");
    ocr_free(&result);
    return fflush(stdout) == 0 && !ferror(stdout);
}

static int serve(void)
{
    uint32_t size[2];
    for (;;) {
        size_t n = fread(size, 1, sizeof size, stdin);
        if (!n && feof(stdin)) return 0;
        if (n != sizeof size || !size[0] || !size[1] || (uint64_t)size[0] * size[1] > (1u << 28))
            return 1;
        if (!ort && !open_engine()) return 1;
        size_t count = (size_t)size[0] * size[1];
        uint32_t *pixels = malloc(count * sizeof *pixels);
        if (!pixels) return 1;
        bool good = fread(pixels, sizeof *pixels, count, stdin) == count &&
                    process(pixels, (int)size[0], (int)size[1]);
        free(pixels);
        if (!good) return 1;
    }
}

int main(void)
{
    int status = serve();
    /* Release sessions before the runtime's static C++ objects are torn down. */
    if (ort) close_engine();
    return status;
}
