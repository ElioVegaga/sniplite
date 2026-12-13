/*
 * win_offline.c
 *
 * Load the optional local engine on the OCR worker only. A portable EXE
 * carries the same files as the installer in a normal, extractable ZIP.
 */

#include "win_platform.h"
#include <bcrypt.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    const wchar_t *name;
    DWORD offset, packed, size;
    BYTE digest[32];
} ocr_file_t;

#include "ocr_manifest.h"

extern bool snip_inflate(const BYTE *src, size_t len, BYTE *dst, size_t capacity);

static bool verified(const BYTE *bytes, DWORD size, const BYTE digest[32]) {
    BYTE actual[32];
    return !BCryptHash(BCRYPT_SHA256_ALG_HANDLE, NULL, 0, (BYTE *)bytes, size, actual, sizeof(actual)) &&
           !memcmp(actual, digest, sizeof(actual));
}

/* Map only local, regular files. Deny writes and renames through the last
 * call into the engine so verification and loading use the same files. */
static const BYTE *map_input(const wchar_t *path, DWORD limit, DWORD *size, HANDLE *file) {
    *file = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING,
                        FILE_FLAG_OPEN_REPARSE_POINT, NULL);
    if (*file == INVALID_HANDLE_VALUE) return NULL;
    BY_HANDLE_FILE_INFORMATION info;
    if (!GetFileInformationByHandle(*file, &info) ||
        (info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) ||
        info.nFileSizeHigh || !info.nFileSizeLow || info.nFileSizeLow > limit) return NULL;
    *size = info.nFileSizeLow;
    HANDLE map = CreateFileMappingW(*file, NULL, PAGE_READONLY, 0, 0, NULL);
    if (!map) return NULL;
    const BYTE *data = MapViewOfFile(map, FILE_MAP_READ, 0, 0, 0);
    CloseHandle(map);
    return data;
}

/* Locate the appended archive using its end record. Only the bytes covered
 * by the compiled digest can be decompressed. Never extract the EXE itself. */
static const BYTE *payload(const BYTE *image, DWORD size) {
    if (size < PACK_LENGTH + 22) return NULL;
    const BYTE *end = image + size - 22;
    DWORD offset, length;
    if (memcmp(end, "PK\005\006", 4) || end[20] || end[21]) return NULL;
    memcpy(&length, end + 12, 4);
    memcpy(&offset, end + 16, 4);
    if (offset < PACK_LENGTH || (uint64_t)offset + length > size - 22) return NULL;
    const BYTE *start = end - offset - length;
    return verified(start, PACK_LENGTH, packed_hash) ? start : NULL;
}

static bool write_part(const wchar_t *path, const BYTE *archive, const ocr_file_t *part) {
    BYTE *raw = malloc(part->size);
    if (!raw) return false;
    bool ok = false;
    if (snip_inflate(archive + part->offset, part->packed, raw, part->size) &&
        verified(raw, part->size, part->digest)) {
        HANDLE f = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
        if (f != INVALID_HANDLE_VALUE) {
            DWORD n;
            ok = WriteFile(f, raw, part->size, &n, NULL) && n == part->size;
            CloseHandle(f);
            if (!ok) DeleteFileW(path);
        }
    }
    free(raw);
    return ok;
}

/* Publish the complete directory at once. Never overwrite an existing OCR
 * folder, including one belonging to another version of sniplite. */
static bool unpack(const wchar_t *app, const wchar_t *directory) {
    DWORD size;
    HANDLE file;
    const BYTE *image = map_input(app, 16 * 1024 * 1024, &size, &file);
    const BYTE *archive = image ? payload(image, size) : NULL;
    bool ok = false;
    if (archive) {
        wchar_t temp[MAX_PATH], path[MAX_PATH];
        wsprintfW(temp, L"%s.%08x", directory, GetCurrentProcessId());
        if (CreateDirectoryW(temp, NULL)) {
            size_t i = 0;
            for (; i < ARRAYSIZE(files); ++i) {
                wsprintfW(path, L"%s\\%s", temp, files[i].name);
                if (!write_part(path, archive, &files[i])) break;
            }
            ok = i == ARRAYSIZE(files) && MoveFileW(temp, directory);
            if (!ok) {
                while (i) {
                    wsprintfW(path, L"%s\\%s", temp, files[--i].name);
                    DeleteFileW(path);
                }
                RemoveDirectoryW(temp);
            }
        }
    }
    if (image) UnmapViewOfFile(image);
    if (file != INVALID_HANDLE_VALUE) CloseHandle(file);
    return ok;
}

static bool lock_package(const wchar_t *dir, HANDLE *locks) {
    locks[0] = CreateFileW(dir, FILE_READ_ATTRIBUTES, FILE_SHARE_READ, NULL, OPEN_EXISTING,
                           FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, NULL);
    BY_HANDLE_FILE_INFORMATION info;
    if (locks[0] == INVALID_HANDLE_VALUE || !GetFileInformationByHandle(locks[0], &info) ||
        (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) || !(info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))
        return false;
    for (size_t i = 0; i < ARRAYSIZE(files); ++i) {
        wchar_t path[MAX_PATH];
        wsprintfW(path, L"%s\\%s", dir, files[i].name);
        DWORD n;
        const BYTE *p = map_input(path, files[i].size, &n, &locks[i + 1]);
        if (!p) return false;
        bool valid = n == files[i].size && verified(p, n, files[i].digest);
        UnmapViewOfFile(p);
        if (!valid) return false;
    }
    return true;
}

static bool run_engine(const wchar_t *dir, const uint32_t *px, int w, int h, win_ocr_line_t emit, void *ctx) {
    HANDLE locks[ARRAYSIZE(files) + 1] = {0};
    bool ok = false;
    if (lock_package(dir, locks)) {
        wchar_t path[MAX_PATH];
        wsprintfW(path, L"%s\\%s", dir, files[0].name);
        HMODULE engine = LoadLibraryExW(path, NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (engine) {
            typedef int (__cdecl *recognize_t)(const wchar_t *, const uint32_t *, int, int, win_ocr_line_t, void *);
            recognize_t recognize = (recognize_t)(void *)GetProcAddress(engine, "snip_ocr_v1");
            ok = recognize && recognize(dir, px, w, h, emit, ctx);
            FreeLibrary(engine);
        }
    }
    for (size_t i = 0; i < ARRAYSIZE(locks); ++i)
        if (locks[i] && locks[i] != INVALID_HANDLE_VALUE) CloseHandle(locks[i]);
    return ok;
}

bool win_ocr_offline(const uint32_t *px, int w, int h, win_ocr_line_t emit, void *ctx) {
    wchar_t app[MAX_PATH], dir[MAX_PATH];
    DWORD n = GetModuleFileNameW(NULL, app, MAX_PATH);
    if (!n || n >= MAX_PATH || app[1] != L':') return false;
    lstrcpyW(dir, app);
    wchar_t *leaf = wcsrchr(dir, L'\\');
    if (!leaf) return false;
    ++leaf;
    if (leaf - dir + ARRAYSIZE(PACK_FOLDER) + 10 + 48 >= MAX_PATH) return false;
    lstrcpyW(leaf, L"ocr");
    if (GetFileAttributesW(dir) != INVALID_FILE_ATTRIBUTES && run_engine(dir, px, w, h, emit, ctx)) return true;
    lstrcpyW(leaf, PACK_FOLDER);
    if (GetFileAttributesW(dir) == INVALID_FILE_ATTRIBUTES && !unpack(app, dir)) return false;
    return run_engine(dir, px, w, h, emit, ctx);
}
