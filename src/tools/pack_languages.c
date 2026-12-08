/* Build tool only. Each language is a sequence of null-terminated UTF-16 strings. */
#include <windows.h>
#include <compressapi.h>
#include <stdio.h>
#include <stdlib.h>

#define X(key, zh, tw, en, ja, ko, fr, de, es) {L##tw, L##en, L##ja, L##ko, L##fr, L##de, L##es},
static const WCHAR *const app[][7] = {
#include "lang_text.h"
};
#define SETUP
static const WCHAR *const setup[][7] = {
#include "lang_text.h"
};
#undef X

static int emit(const WCHAR *const rows[][7], size_t count)
{
    static const char *const names[] = {"Tw", "En", "Ja", "Ko", "Fr", "De", "Es"};
    COMPRESSOR_HANDLE compressor;
    if (!CreateCompressor(COMPRESS_ALGORITHM_MSZIP, NULL, &compressor)) return 0;
    for (size_t i = 0; i < ARRAYSIZE(names); i++) {
        size_t bytes = 0;
        for (size_t j = 0; j < count; j++) bytes += (wcslen(rows[j][i]) + 1) * sizeof(WCHAR);
        BYTE *raw = malloc(bytes);
        if (!raw) return 0;
        BYTE *next = raw;
        for (size_t j = 0; j < count; j++) {
            size_t n = (wcslen(rows[j][i]) + 1) * sizeof(WCHAR);
            memcpy(next, rows[j][i], n);
            next += n;
        }
        size_t capacity, used;
        if (Compress(compressor, raw, bytes, NULL, 0, &capacity) || GetLastError() != ERROR_INSUFFICIENT_BUFFER)
            return 0;
        BYTE *out = malloc(capacity);
        if (!out || !Compress(compressor, raw, bytes, out, capacity, &used)) return 0;
        printf("enum { k%sBytes = %zu };\nstatic const BYTE k%s[] = {\n", names[i], bytes, names[i]);
        for (size_t b = 0; b < used; b++) printf("0x%02x,%s", out[b], b % 16 == 15 ? "\n" : "");
        puts("};");
        free(out);
        free(raw);
    }
    CloseCompressor(compressor);
    return !ferror(stdout);
}

int main(void)
{
    puts("#ifdef SETUP");
    if (!emit(setup, ARRAYSIZE(setup))) return 1;
    puts("#else");
    if (!emit(app, ARRAYSIZE(app))) return 1;
    puts("#endif");
    return fflush(stdout) != 0;
}
