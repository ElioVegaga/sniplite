/* Chinese texts are ready at entry. Other languages are decompressed once
 * when first selected; old tables remain valid for windows still using them. */
#include "lang.h"
#include "ini.h"
#include <compressapi.h>
#include "lang_packed.h"

#define X(name, zh, tw, en, ja, ko, fr, de, es) L##zh,
static const WCHAR *const kChinese[S_COUNT] = {
#include "lang_text.h"
};
#undef X

static const struct {
    const WCHAR *code, *name;
    const BYTE *block;
    size_t size, bytes;
} kLang[LG_COUNT] = {
    {L"zh-CN", L"简体中文", NULL, 0, 0},
#define PACKED(code, name, id) {L##code, L##name, k##id, sizeof k##id, k##id##Bytes}
    PACKED("zh-TW", "繁體中文", Tw),
    PACKED("en", "English", En),
    PACKED("ja", "日本語", Ja),
    PACKED("ko", "한국어", Ko),
    PACKED("fr", "Français", Fr),
    PACKED("de", "Deutsch", De),
    PACKED("es", "Español", Es),
#undef PACKED
};

const WCHAR *const *g_tr = kChinese;
static int g_choice = LG_AUTO;

/* Cabinet is needed only while expanding a language. Use the system copy;
 * neither the Chinese startup path nor a cached language change loads it. */
static bool unpack_language(int lang, WCHAR *text)
{
    HMODULE dll = LoadLibraryExW(L"cabinet.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!dll)
        return false;
    __typeof__(&CreateDecompressor) create = (void *)GetProcAddress(dll, "CreateDecompressor");
    __typeof__(&Decompress) unpack = (void *)GetProcAddress(dll, "Decompress");
    __typeof__(&CloseDecompressor) close = (void *)GetProcAddress(dll, "CloseDecompressor");
    DECOMPRESSOR_HANDLE decoder;
    bool ok = false;
    if (create && unpack && close && create(COMPRESS_ALGORITHM_MSZIP, NULL, &decoder)) {
        size_t used;
        ok = unpack(decoder, (void *)kLang[lang].block, kLang[lang].size, text, kLang[lang].bytes, &used)
             && used == kLang[lang].bytes;
        close(decoder);
    }
    FreeLibrary(dll);
    return ok;
}

/* The table of a language. Made once and kept: a window may still hold a text of
 * the language that was in use before. */
static const WCHAR *const *table(int lang)
{
    static const WCHAR *const *made[LG_COUNT];
    if (!kLang[lang].block)
        return kChinese;
    if (!made[lang]) {
        size_t bytes = kLang[lang].bytes;
        const WCHAR **t = mem_alloc(S_COUNT * sizeof *t + bytes);
        if (!t)
            return kChinese;
        WCHAR *w = (WCHAR *)(t + S_COUNT);
        if (!unpack_language(lang, w)) {
            mem_free(t);
            return kChinese;
        }
        for (int s = 0; s < S_COUNT; s++, w += lstrlenW(w) + 1)
            t[s] = w;
        made[lang] = t;
    }
    return made[lang];
}

int lang_system(void)
{
    LANGID id = GetUserDefaultUILanguage();
    switch (PRIMARYLANGID(id)) {
    case LANG_CHINESE:
        switch (SUBLANGID(id)) {
        case SUBLANG_CHINESE_TRADITIONAL:
        case SUBLANG_CHINESE_HONGKONG:
        case SUBLANG_CHINESE_MACAU:
            return LG_ZH_TW;
        }
        return LG_ZH_CN;
    case LANG_JAPANESE:
        return LG_JA;
    case LANG_KOREAN:
        return LG_KO;
    case LANG_FRENCH:
        return LG_FR;
    case LANG_GERMAN:
        return LG_DE;
    case LANG_SPANISH:
        return LG_ES;
    }
    return LG_EN;
}

void lang_choose(int lang)
{
    g_choice = lang >= 0 && lang < LG_COUNT ? lang : LG_AUTO;
    g_tr = table(g_choice == LG_AUTO ? lang_system() : g_choice);
}

int lang_choice(void) { return g_choice; }
const WCHAR *lang_name(int lang) { return kLang[lang].name; }
const WCHAR *lang_code(int lang) { return kLang[lang].code; }
const WCHAR *lang_text(int lang, int s) { return table(lang)[s]; }

void lang_init(const WCHAR *path)
{
    WCHAR own[MAX_PATH], v[16];
    if (!path) {
        ini_path(own, COUNTOF(own));
        path = own;
    }
    int lang = LG_AUTO; /* also for a code this version does not know */
    Ini ini;
    if (ini_read(path, &ini)) {
        if (ini_get(&ini, L"lang", v, COUNTOF(v)))
            for (int i = 0; i < LG_COUNT; i++)
                if (arg_eq(v, kLang[i].code)) {
                    lang = i;
                    break;
                }
        ini_free(&ini);
    }
    lang_choose(lang);
}

#if !defined(CONSOLE) && !defined(SETUP)
const WCHAR *lang_save_filter(void)
{
    static WCHAR filter[160]; /* the longest is under 90 */
    int n = lstrlenW(lstrcpynW(filter, T(SAVE_FILTER), COUNTOF(filter) - 1));
    for (int i = 0; i < n; i++)
        if (filter[i] == L'|')
            filter[i] = 0;
    return filter;
}
#endif

#ifndef CONSOLE
/* ---- dialogs ------------------------------------------------------------------------
 * A dialog takes its font, and from the font its size on screen, out of its template.
 * The templates in the .rc name one font, so each is copied with the font of the
 * language in use written in its place.
 *
 * DLGTEMPLATEEX: a fixed head of 26 bytes; menu, class and title, each a string (the
 * first two may instead be 0xFFFF and a number); point size, weight, italic and
 * character set; the font name; then, on the next multiple of 4 bytes, the controls. */
static DLGTEMPLATE *dialog(HINSTANCE inst, int id)
{
    HRSRC r = FindResourceW(inst, MAKEINTRESOURCEW(id), (LPCWSTR)RT_DIALOG);
    HGLOBAL g = r ? LoadResource(inst, r) : NULL;
    const WORD *src = g ? LockResource(g) : NULL;
    size_t size = r ? SizeofResource(inst, r) : 0;
    if (!src || size < 32 || src[0] != 1 || src[1] != 0xFFFF || !(*(const DWORD *)(src + 6) & DS_SETFONT))
        return NULL;
    const WORD *p = src + 13;
    for (int k = 0; k < 2; k++) { /* menu, class */
        if (*p == 0xFFFF)
            p += 2;
        else
            while (*p++) {
            }
    }
    while (*p++) { /* title */
    }
    p += 3;
    size_t head = (size_t)((const BYTE *)p - (const BYTE *)src); /* everything before the font name */
    while (*p++) {
    }
    size_t ctl = ((size_t)((const BYTE *)p - (const BYTE *)src) + 3) & ~(size_t)3;
    size_t rest = size > ctl ? size - ctl : 0;

    const WCHAR *face = T(FONT);
    size_t name = ((size_t)lstrlenW(face) + 1) * sizeof(WCHAR);
    size_t ctl2 = (head + name + 3) & ~(size_t)3;
    BYTE *out = mem_alloc(ctl2 + rest);
    if (!out)
        return NULL;
    memcpy(out, src, head);
    out[head - 1] = DEFAULT_CHARSET; /* the template asks for the Chinese one */
    memcpy(out + head, face, name);
    memcpy(out + ctl2, (const BYTE *)src + ctl, rest);
    return (DLGTEMPLATE *)out;
}

INT_PTR lang_dialog_box(HINSTANCE inst, int id, HWND owner, DLGPROC proc)
{
    DLGTEMPLATE *t = dialog(inst, id);
    INT_PTR r = t ? DialogBoxIndirectParamW(inst, t, owner, proc, 0)
                  : DialogBoxParamW(inst, MAKEINTRESOURCEW(id), owner, proc, 0);
    mem_free(t);
    return r;
}

HWND lang_dialog_create(HINSTANCE inst, int id, HWND owner, DLGPROC proc)
{
    DLGTEMPLATE *t = dialog(inst, id);
    HWND h = t ? CreateDialogIndirectParamW(inst, t, owner, proc, 0)
               : CreateDialogParamW(inst, MAKEINTRESOURCEW(id), owner, proc, 0);
    mem_free(t);
    return h;
}
#endif
