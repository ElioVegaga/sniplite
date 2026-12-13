/*
 * win_offline.c
 *
 * Load the optional local engine on the OCR worker only. A portable EXE
 * can carry the original OCR-2 files in a normal, extractable ZIP.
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

#include "ocr/manifest.h"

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

static bool lock_dir(const wchar_t *dir, HANDLE *locks) {
    locks[0] = CreateFileW(dir, FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING,
                           FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, NULL);
    BY_HANDLE_FILE_INFORMATION info;
    if (locks[0] == INVALID_HANDLE_VALUE || !GetFileInformationByHandle(locks[0], &info) ||
        (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) || !(info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))
        return false;
    return true;
}

static bool valid_part(const wchar_t *path, const ocr_file_t *part, HANDLE *lock) {
    DWORD n;
    const BYTE *p = map_input(path, part->size, &n, lock);
    if (!p) return false;
    bool valid = n == part->size && verified(p, n, part->digest);
    UnmapViewOfFile(p);
    return valid;
}

/* An old installation may contain user files or only part of OCR-2.
 * Publish missing files by rename only after checking every existing name.
 * Never replace an unknown binary or follow a directory junction. */
static bool complete_folder(const wchar_t *temp, const wchar_t *dir) {
    HANDLE lock;
    bool ok = lock_dir(dir, &lock);
    unsigned missing = 0;
    wchar_t src[MAX_PATH], dst[MAX_PATH];
    for (size_t i = 0; ok && i < ARRAYSIZE(files); ++i) {
        wsprintfW(dst, L"%s\\%s", dir, files[i].name);
        HANDLE file;
        if (!valid_part(dst, &files[i], &file)) {
            if (file == INVALID_HANDLE_VALUE && GetLastError() == ERROR_FILE_NOT_FOUND)
                missing |= 1u << i;
            else ok = false;
        }
        if (file != INVALID_HANDLE_VALUE) CloseHandle(file);
    }
    for (size_t i = 0; ok && i < ARRAYSIZE(files); ++i) {
        if (!(missing & (1u << i))) continue;
        wsprintfW(src, L"%s\\%s", temp, files[i].name);
        wsprintfW(dst, L"%s\\%s", dir, files[i].name);
        ok = MoveFileW(src, dst) != 0;
    }
    if (lock != INVALID_HANDLE_VALUE) CloseHandle(lock);
    return ok;
}

static bool unpack(const BYTE *image, DWORD size, const wchar_t *directory) {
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
                if (i == ARRAYSIZE(files)) ok = complete_folder(temp, directory);
                while (i) {
                    wsprintfW(path, L"%s\\%s", temp, files[--i].name);
                    DeleteFileW(path);
                }
                RemoveDirectoryW(temp);
            }
        }
    }
    return ok;
}

static bool lock_package(const wchar_t *dir, HANDLE *locks) {
    if (!lock_dir(dir, locks)) return false;
    for (size_t i = 0; i < ARRAYSIZE(files); ++i) {
        wchar_t path[MAX_PATH];
        wsprintfW(path, L"%s\\%s", dir, files[i].name);
        if (!valid_part(path, &files[i], &locks[i + 1])) return false;
    }
    return true;
}

static bool paths(wchar_t *app, wchar_t *dir) {
    DWORD n = GetModuleFileNameW(NULL, app, MAX_PATH);
    if (!n || n >= MAX_PATH || app[1] != L':') return false;
    lstrcpyW(dir, app);
    wchar_t *leaf = wcsrchr(dir, L'\\');
    if (!leaf || leaf - dir + ARRAYSIZE(L"\\ocr.00000000\\ThirdPartyNotices-onnxruntime.txt") > MAX_PATH) return false;
    lstrcpyW(leaf + 1, L"ocr");
    return true;
}

/* A renamed portable bundle keeps its edition. Only the verified ZIP
 * prefix can supply files to the worker. */
bool win_ocr_packed(void) {
    wchar_t app[MAX_PATH], dir[MAX_PATH];
    if (!paths(app, dir)) return false;
    WIN32_FILE_ATTRIBUTE_DATA info;
    if (!GetFileAttributesExW(app, GetFileExInfoStandard, &info) ||
        info.nFileSizeHigh || info.nFileSizeLow <= PACK_LENGTH) return false;
    HANDLE f = CreateFileW(app, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, NULL,
                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE) return false;
    DWORD sig, read;
    bool packed = SetFilePointer(f, -22, NULL, FILE_END) != INVALID_SET_FILE_POINTER &&
                  ReadFile(f, &sig, sizeof(sig), &read, NULL) && read == sizeof(sig) && sig == 0x06054b50;
    CloseHandle(f);
    return packed;
}

bool win_ocr_installed(void) {
    wchar_t app[MAX_PATH], dir[MAX_PATH], path[MAX_PATH];
    if (!paths(app, dir)) return false;
    for (size_t i = 0; i < ARRAYSIZE(files); ++i) {
        WIN32_FILE_ATTRIBUTE_DATA info;
        wsprintfW(path, L"%s\\%s", dir, files[i].name);
        if (!GetFileAttributesExW(path, GetFileExInfoStandard, &info) ||
            info.nFileSizeHigh || info.nFileSizeLow != files[i].size) return false;
    }
    return true;
}

extern int __cdecl snip_ocr_v1(const wchar_t *, const uint32_t *, int, int, win_ocr_line_t, void *);

bool win_ocr_offline(const uint32_t *px, int w, int h, win_ocr_line_t emit, void *ctx) {
    /* Only the isolated, serial worker enters this function. Keep all
     * verified files open until that process exits. */
    static HANDLE locks[ARRAYSIZE(files) + 1];
    static wchar_t dir[MAX_PATH];
    static bool loaded;
    if (!loaded) {
        wchar_t app[MAX_PATH];
        if (!paths(app, dir)) return false;
        if (!win_ocr_installed()) {
            if (!win_ocr_packed()) return false;
            DWORD size = 0;
            HANDLE file;
            const BYTE *image = map_input(app, 16 * 1024 * 1024, &size, &file);
            bool ok = unpack(image, size, dir);
            if (image) UnmapViewOfFile(image);
            if (file != INVALID_HANDLE_VALUE) CloseHandle(file);
            if (!ok) return false;
        }
        if (!lock_package(dir, locks)) return false;
        loaded = true;
    }
    return snip_ocr_v1(dir, px, w, h, emit, ctx);
}

static LONG completion;

static void CALLBACK install_module(PTP_CALLBACK_INSTANCE instance, void *ctx) {
    (void)instance;
    DWORD max = 12 * 1024 * 1024, size = 0;
    BYTE *data = malloc(max);
    wchar_t app[MAX_PATH], dir[MAX_PATH];
    bool ok = data && paths(app, dir) && win_ocr_download(data, max, &size) && unpack(data, size, dir);
    free(data);
    InterlockedExchange(&completion, ok ? 1 : 3);
    PostMessageW((HWND)ctx, WM_OCR_INSTALLED, 0, 0);
}

void win_ocr_refresh(win_context_t *win) {
    LONG result = InterlockedExchange(&completion, 0);
    if (result) win->ocr_downloading = false;
    snip_core_ocr_state(win->ocr_downloading ? 2 : win_ocr_packed() ? 4 :
                        win_ocr_installed() ? 1 : result == 3 ? 3 : 0);
    if (win->prefs_hwnd) InvalidateRect(win->prefs_hwnd, NULL, FALSE);
}

void win_ocr_manage(win_context_t *win, bool install) {
    if (win->ocr_job || win->ocr_downloading || win_ocr_packed()) return;
    if (install && !win_ocr_installed()) {
        win->ocr_downloading = TrySubmitThreadpoolCallback(install_module, win->daemon_hwnd, NULL);
        if (!win->ocr_downloading) InterlockedExchange(&completion, 3);
    } else if (!install) {
        wchar_t app[MAX_PATH], dir[MAX_PATH], path[MAX_PATH];
        win_ocr_stop();
        if (!paths(app, dir)) return;
        HANDLE lock;
        if (!lock_dir(dir, &lock)) {
            if (lock != INVALID_HANDLE_VALUE) CloseHandle(lock);
            return;
        }
        /* Never recurse into an existing user directory or remove extra files. */
        for (size_t i = 0; i < ARRAYSIZE(files); ++i) {
            wsprintfW(path, L"%s\\%s", dir, files[i].name);
            if (!DeleteFileW(path) && GetLastError() != ERROR_FILE_NOT_FOUND) {
                win_label_t msg;
                win_notice_anchor();
                win_notice(win_label(msg, "OCR unavailable"), 2200);
                break;
            }
        }
        CloseHandle(lock);
        RemoveDirectoryW(dir);
    }
    win_ocr_refresh(win);
}
