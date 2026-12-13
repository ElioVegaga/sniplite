/*
 * win_config.c
 *
 * Use sniplite's per-directory location marker, writer lock and INI encoding.
 * The Zig core owns parsing and merging. A failed read must never become an
 * empty document on the next save.
 */
#include "win_platform.h"
#include <stdlib.h>
#include <string.h>

enum { INI_MAX_BYTES = 1 << 20, LOCK_TIMEOUT_MS = 2500 };
enum { UTF8, UTF16_LE, UTF16_BE, ANSI };
typedef struct {
    BY_HANDLE_FILE_INFORMATION info;
    int encoding;
    bool exists;
} Revision;
static Revision source;

static void default_path(WCHAR *out, size_t cap)
{
    DWORD n = GetModuleFileNameW(NULL, out, (DWORD)cap);
    WCHAR *slash = n && n < (DWORD)cap ? wcsrchr(out, L'\\') : NULL;
    if (slash && (slash - out) + ARRAYSIZE(L"\\sniplite.ini") <= cap)
        lstrcpyW(slash + 1, L"sniplite.ini");
    else
        out[0] = 0;
}

/* The EXE and CLI in the same folder share the opt-in location. Portable copies
 * use their adjacent INI until the user explicitly selects another directory. */
static bool absolute_dir(const WCHAR *p)
{
    return (p[0] && p[1] == L':' && p[2] == L'\\') || (p[0] == L'\\' && p[1] == L'\\');
}

static bool location_file(const WCHAR *base, WCHAR *out, bool create)
{
    DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", out, MAX_PATH);
    if (!n || n + ARRAYSIZE(L"\\sniplite\\locations\\0000000000000000.path") > MAX_PATH)
        return false;
    const WCHAR *parts[] = {L"\\sniplite", L"\\locations"};
    for (size_t i = 0; i < ARRAYSIZE(parts); ++i) {
        lstrcatW(out, parts[i]);
        if (create && !CreateDirectoryW(out, NULL) && GetLastError() != ERROR_ALREADY_EXISTS)
            return false;
    }
    WCHAR key[MAX_PATH];
    lstrcpyW(key, base);
    CharUpperBuffW(key, lstrlenW(key));
    uint64_t hash = 14695981039346656037ull;
    for (const WCHAR *p = key; *p; ++p)
        hash = (hash ^ *p) * 1099511628211ull;
    wsprintfW(out + lstrlenW(out), L"\\%08X%08X.path", (DWORD)(hash >> 32), (DWORD)hash);
    return true;
}

static void ini_resolve(WCHAR *path, size_t cap)
{
    WCHAR file[MAX_PATH], dir[MAX_PATH];
    if (!*path || !location_file(path, file, false))
        return;
    HANDLE f = CreateFileW(file, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, 0, NULL);
    if (f == INVALID_HANDLE_VALUE)
        return;
    DWORD bytes = 0;
    bool ok = ReadFile(f, dir, sizeof dir, &bytes, NULL) && bytes >= 2 && bytes < sizeof dir && !(bytes & 1);
    CloseHandle(f);
    if (ok) dir[bytes / 2] = 0;
    if (ok && absolute_dir(dir) && lstrlenW(dir) == (int)(bytes / 2)) {
        int n = lstrlenW(dir);
        bool slash = dir[n - 1] != L'\\';
        if (n + (int)slash + ARRAYSIZE(L"sniplite.ini") <= cap) {
            lstrcpyW(path, dir);
            lstrcpyW(path + n, slash ? L"\\sniplite.ini" : L"sniplite.ini");
        }
    }
}

static void ini_path(WCHAR *out, size_t cap)
{
    default_path(out, cap);
    ini_resolve(out, cap);
}

static HANDLE lock_file(const WCHAR *path)
{
    const WCHAR *slash = wcsrchr(path, L'\\');
    if (!slash || slash - path >= MAX_PATH)
        return NULL;
    WCHAR dir[MAX_PATH], resolved[MAX_PATH * 2], name[64];
    int n = (int)(slash - path) + (slash == path + 2);
    memcpy(dir, path, (size_t)n * sizeof *dir);
    dir[n] = 0;
    HANDLE d = CreateFileW(dir, FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL,
                           OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, NULL);
    const WCHAR *key = dir;
    if (d != INVALID_HANDLE_VALUE) {
        DWORD length = GetFinalPathNameByHandleW(d, resolved, ARRAYSIZE(resolved), FILE_NAME_NORMALIZED);
        if (length && length < ARRAYSIZE(resolved))
            key = resolved;
        CloseHandle(d);
    }
    uint64_t hash = 14695981039346656037ull;
    for (const WCHAR *p = key; *p; p++) {
        WCHAR ch = *p;
        if (ch >= L'a' && ch <= L'z')
            ch -= L'a' - L'A';
        hash = (hash ^ ch) * 1099511628211ull;
    }
    wsprintfW(name, L"Global\\SnipLite.Ini.%08X%08X", (DWORD)(hash >> 32), (DWORD)hash);
    HANDLE lock = CreateMutexExW(NULL, name, 0, SYNCHRONIZE | MUTEX_MODIFY_STATE);
    if (lock) {
        DWORD result = WaitForSingleObject(lock, LOCK_TIMEOUT_MS);
        if (result == WAIT_OBJECT_0 || result == WAIT_ABANDONED)
            return lock;
        CloseHandle(lock);
    }
    return NULL;
}

/* Str is also used for best-effort UI text. Here a partial append must fail the update. */
static void unlock(HANDLE h)
{
    if (h) {
        ReleaseMutex(h);
        CloseHandle(h);
    }
}

static bool same_file(const Revision *before, HANDLE file) {
    BY_HANDLE_FILE_INFORMATION now;
    const BY_HANDLE_FILE_INFORMATION *old = &before->info;
    return file != INVALID_HANDLE_VALUE && GetFileInformationByHandle(file, &now) &&
           now.dwVolumeSerialNumber == old->dwVolumeSerialNumber &&
           now.nFileIndexHigh == old->nFileIndexHigh && now.nFileIndexLow == old->nFileIndexLow &&
           now.nFileSizeHigh == old->nFileSizeHigh && now.nFileSizeLow == old->nFileSizeLow &&
           CompareFileTime(&now.ftLastWriteTime, &old->ftLastWriteTime) == 0;
}

/* A sibling temporary file keeps the original intact across short writes.
 * A file created by another application must never be silently replaced. */
static bool publish(const WCHAR *path, const Revision *rev, const void *bytes, DWORD size) {
    WCHAR temp[MAX_PATH];
    int dir = (int)(wcsrchr(path, L'\\') - path) + 1;
    if ((size_t)dir > MAX_PATH - ARRAYSIZE(L"S0000000.tmp")) return false;
    memcpy(temp, path, dir * sizeof *path);
    HANDLE f = INVALID_HANDLE_VALUE;
    static LONG serial;
    for (int i = 0; i < 8; i++) {
        DWORD nonce = GetCurrentProcessId() * 16777619u + (DWORD)InterlockedIncrement(&serial);
        wsprintfW(temp + dir, L"S%07X.tmp", nonce & 0x0fffffffu);
        f = CreateFileW(temp, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
        if (f != INVALID_HANDLE_VALUE) break;
        if (GetLastError() != ERROR_FILE_EXISTS) return false;
    }
    if (f == INVALID_HANDLE_VALUE) return false;
    DWORD written;
    bool ok = WriteFile(f, bytes, size, &written, NULL) && written == size && FlushFileBuffers(f);
    CloseHandle(f);
    if (ok && rev && rev->exists) {
        HANDLE old = CreateFileW(path, FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_DELETE,
                                 NULL, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, NULL);
        ok = same_file(rev, old);
        if (old != INVALID_HANDLE_VALUE) CloseHandle(old);
    }
    if (ok) ok = MoveFileExW(temp, path, MOVEFILE_WRITE_THROUGH |
                             (rev && rev->exists ? MOVEFILE_REPLACE_EXISTING : 0));
    if (!ok) DeleteFileW(temp);
    return ok;
}

static char *decode(char *raw, size_t *size, int *encoding) {
    int n = (int)*size;
    WCHAR *wide = (WCHAR *)raw;
    bool le = n >= 2 && !memcmp(raw, "\xff\xfe", 2);
    if (le || (n >= 2 && !memcmp(raw, "\xfe\xff", 2))) {
        if (n & 1) return NULL;
        *encoding = le ? UTF16_LE : UTF16_BE;
        wide++;
        n = n / 2 - 1;
        if (!n) { *size = 0; return raw; }
        if (!le) for (int i = 0; i < n; i++) wide[i] = _byteswap_ushort(wide[i]);
    } else {
        if (!n || MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, raw, n, NULL, 0)) return raw;
        if (GetACP() == CP_UTF8 || (n >= 3 && !memcmp(raw,"\xef\xbb\xbf",3))) return NULL;
        *encoding = ANSI;
        wide = malloc((size_t)n * sizeof(*wide));
        if (!wide) return NULL;
        n = MultiByteToWideChar(CP_ACP, MB_ERR_INVALID_CHARS, raw, n, wide, n);
    }
    int len = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, wide, n, NULL, 0, NULL, NULL);
    char *utf8 = len > 0 && len <= INI_MAX_BYTES ? malloc(len) : NULL;
    if (utf8 && WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, wide, n, utf8, len, NULL, NULL) != len) {
        free(utf8);
        utf8 = NULL;
    }
    if (*encoding == ANSI) free(wide);
    *size = len;
    return utf8;
}

static char *read_ini(const WCHAR *path, size_t *size, Revision *rev) {
    *size = 0;
    *rev = (Revision){0};
    HANDLE f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, NULL, OPEN_EXISTING,
                           FILE_FLAG_OPEN_REPARSE_POINT, NULL);
    if (f == INVALID_HANDLE_VALUE) return GetLastError() == ERROR_FILE_NOT_FOUND ? malloc(1) : NULL;
    BY_HANDLE_FILE_INFORMATION *info = &rev->info;
    char *raw = NULL, *utf8 = NULL;
    rev->exists = true;
    if (GetFileInformationByHandle(f, info) && !info->nFileSizeHigh && info->nFileSizeLow <= INI_MAX_BYTES &&
        !(info->dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT))) {
        DWORD n;
        raw = malloc(info->nFileSizeLow + 1);
        if (raw && ReadFile(f, raw, info->nFileSizeLow, &n, NULL) && info->nFileSizeLow == n) {
            *size = n;
            utf8 = decode(raw, size, &rev->encoding);
        }
    }
    CloseHandle(f);
    if (raw != utf8) free(raw);
    return utf8;
}

static WCHAR active_path[MAX_PATH];

const WCHAR *win_config_name(void) {
    if (!active_path[0]) ini_path(active_path, ARRAYSIZE(active_path));
    return active_path;
}

char *snip_config_read(const char *path, size_t *size) {
    WCHAR file[MAX_PATH];
    if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path, -1, file, MAX_PATH)) return NULL;
    char *bytes = read_ini(file, size, &source);
    if (!bytes || source.exists) return bytes;
    /* Only look for a preview file when no sniplite.ini exists. No future
     * save targets the preview. Never let it override a 1.x directory. */
    WCHAR base[MAX_PATH];
    default_path(base, MAX_PATH);
    if (lstrcmpiW(file, base)) return bytes;
    WCHAR *leaf = wcsrchr(base, L'\\') + 1;
    if (leaf - base + ARRAYSIZE(L"sniplite-next.path") > MAX_PATH) return bytes;
    lstrcpyW(leaf, L"sniplite-next.path");
    HANDLE f = CreateFileW(base, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, NULL);
    lstrcpyW(leaf, L"sniplite-next.ini");
    if (f != INVALID_HANDLE_VALUE) {
        DWORD n;
        if (ReadFile(f, file, sizeof(file), &n, NULL) && n >= 8 && n < sizeof(file) && !(n & 1)) {
            file[n / 2] = 0;
            WCHAR *name = wcsrchr(file, L'\\');
            if (file[1] == L':' && file[2] == L'\\' && name && !lstrcmpiW(name + 1, leaf)) lstrcpyW(base, file);
        }
        CloseHandle(f);
    }
    Revision imported;
    size_t len;
    char *previous = read_ini(base, &len, &imported);
    if (previous && len >= 15 && !memcmp(previous, "[sniplite-next]", 15)) {
        free(bytes);
        *size = len;
        return previous;
    }
    free(previous);
    return bytes;
}

static bool save_as(const WCHAR *file, const char *text, int size, const Revision *rev) {
    if (size > INI_MAX_BYTES) return false;
    if (rev->encoding == UTF8) return publish(file, rev, text, size);
    int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text, size, NULL, 0);
    WCHAR *wide = n ? malloc((n + 1) * sizeof(WCHAR)) : NULL;
    if (!wide) return false;
    bool ok = false;
    wide[0] = 0xfeff;
    if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text, size, wide + 1, n) == n) {
        if (rev->encoding == ANSI) {
            BOOL lost = FALSE;
            int len = WideCharToMultiByte(CP_ACP, WC_NO_BEST_FIT_CHARS, wide + 1, n, NULL, 0, NULL, &lost);
            char *ansi = len > 0 && !lost && len <= INI_MAX_BYTES ? malloc(len) : NULL;
            if (ansi && WideCharToMultiByte(CP_ACP, WC_NO_BEST_FIT_CHARS, wide + 1, n, ansi, len, NULL, &lost) == len && !lost)
                ok = publish(file, rev, ansi, len);
            else if (lost) ok = publish(file, rev, text, size);
            free(ansi);
        } else if ((n + 1) * 2 <= INI_MAX_BYTES) {
            if (rev->encoding == UTF16_BE) for (int i = 0; i <= n; i++) wide[i] = _byteswap_ushort(wide[i]);
            ok = publish(file, rev, wide, (n + 1) * 2);
        }
    }
    free(wide);
    return ok;
}

bool snip_config_replace(const char *path, const char *utf8, size_t size) {
    WCHAR file[MAX_PATH];
    if (size > INI_MAX_BYTES || !MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path, -1, file, MAX_PATH) ||
        lstrcmpiW(file, win_config_name())) return false;
    HANDLE lock = lock_file(file);
    bool ok = lock && save_as(file, utf8, (int)size, &source);
    unlock(lock);
    return ok;
}

static bool prepare_location(const WCHAR *next) {
    size_t len;
    Revision to;
    char *bytes = read_ini(next, &len, &to);
    bool valid = bytes && snip_core_config_valid(bytes, len);
    free(bytes);
    if (!valid) return false;
    if (to.exists) return !(to.info.dwFileAttributes & FILE_ATTRIBUTE_READONLY);
    char *text = malloc(INI_MAX_BYTES);
    if (!text) return false;
    len = snip_core_config_snapshot(text, INI_MAX_BYTES);
    Revision target = { .encoding = source.encoding };
    bool ok = len && save_as(next, text, (int)len, &target);
    free(text);
    return ok;
}

bool win_use_config_directory(const WCHAR *dir) {
    WCHAR base[MAX_PATH], next[MAX_PATH], marker[MAX_PATH];
    int n = lstrlenW(dir);
    if (!absolute_dir(dir) || n + ARRAYSIZE(L"\\sniplite.ini") - (dir[n - 1] == L'\\') > MAX_PATH) return false;
    default_path(base, MAX_PATH);
    if (!base[0]) return false;
    lstrcpyW(next, dir);
    lstrcatW(next, dir[n - 1] == L'\\' ? L"sniplite.ini" : L"\\sniplite.ini");
    if (!lstrcmpiW(win_config_name(), next)) return true;
    HANDLE lock = lock_file(base);
    bool ok = lock && location_file(base, marker, true) && prepare_location(next);
    if (ok && !lstrcmpiW(base, next)) {
        ok = DeleteFileW(marker) || GetLastError() == ERROR_FILE_NOT_FOUND;
    } else if (ok) {
        Revision rev = {0};
        HANDLE f = CreateFileW(marker, FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_DELETE, NULL,
                               OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, NULL);
        if (f != INVALID_HANDLE_VALUE) {
            ok = rev.exists = GetFileInformationByHandle(f, &rev.info) && !(rev.info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT);
            CloseHandle(f);
        } else ok = GetLastError() == ERROR_FILE_NOT_FOUND;
        if (ok) ok = publish(marker, &rev, dir, n * sizeof(WCHAR));
    }
    unlock(lock);
    if (ok) {
        lstrcpyW(active_path, next);
        snip_core_reload_config();
        win_apply_preferences();
    }
    return ok;
}


/* Return the Windows per-user INI configuration path beside the executable. */
size_t win_config_path(void *ctx, char *out_path, size_t out_cap) {
    (void)ctx;
    if (!out_path || !out_cap || !*win_config_name()) return 0;
    int len = WideCharToMultiByte(CP_UTF8, 0, win_config_name(), -1, out_path, (int)out_cap, NULL, NULL);
    return len > 0 ? (size_t)len - 1 : 0;
}
