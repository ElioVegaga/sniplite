#pragma once
#include <windows.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#define COUNTOF(a) ((int)ARRAYSIZE(a))
#define MINI(a, b) ((a) < (b) ? (a) : (b))
#define MAXI(a, b) ((a) > (b) ? (a) : (b))
#define CLAMPI(x, lo, hi) MINI(MAXI(x, lo), hi)

typedef struct { WCHAR *p; int n, cap; } Str;
void *mem_alloc(size_t n);
void *mem_grow(void *p, size_t n);
void mem_free(void *p);
void str_free(Str *s);
void str_addn(Str *s, const WCHAR *text, int n);

typedef struct {
    RECT rc;       /* where the line is in the picture */
    float score;   /* how sure the model is, 0..1 */
    int text, len; /* its characters: chars.p[text .. text + len) */
    int row;       /* lines side by side share a row; rows count from the top */
} OcrLine;

typedef struct {
    OcrLine *line; /* in reading order */
    int n;
    Str chars;
} OcrOut;

void ocr_free(OcrOut *o);

static inline bool ocr_text_append(Str *s, const WCHAR *text, int length)
{
    int before = s->n;
    str_addn(s, text, length);
    return s->n - before == length;
}
