/*
 * win_update.c
 *
 * Portable copies replace their executable. Installed copies update as a unit.
 */

#include "win_cli.h"
#include <bcrypt.h>
#include <winhttp.h>
#include <stdlib.h>
#include <string.h>

#define REPO L"/MrTangLuyao/sniplite"
#define INSTALLER "sniplite_win_setup_amd64.exe"
#define ARP L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\SnipLite"

typedef struct {
    HWND owner;
    char tag[24], location[256];
    DWORD size, error;
    BYTE *image;
    HANDLE guard;
    wchar_t setup[MAX_PATH];
    LONG complete;
    bool automatic;
} update_job_t;

static update_job_t job;
static HANDLE restart_thread;

static bool write_image(const wchar_t *path, const BYTE *image, DWORD size) {
    HANDLE f = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE) return false;
    DWORD wrote;
    bool ok = WriteFile(f, image, size, &wrote, NULL) && wrote == size && FlushFileBuffers(f);
    CloseHandle(f);
    if (!ok) DeleteFileW(path);
    return ok;
}

/* Setup waits for our PID. A portable replacement resumes only after
 * shutdown has released the single-instance mutex. */
static bool launch(const wchar_t *exe, wchar_t *cmd, const wchar_t *dir, bool wait) {
    STARTUPINFOW si = { .cb = sizeof(si) };
    PROCESS_INFORMATION pi;
    if (!CreateProcessW(exe, cmd, NULL, NULL, FALSE, cmd ? 0 : CREATE_SUSPENDED, NULL, dir, &si, &pi)) return false;
    if (cmd) CloseHandle(pi.hThread);
    else restart_thread = pi.hThread;
    DWORD code;
    bool ok = !wait || (WaitForSingleObject(pi.hProcess, 120000) == WAIT_OBJECT_0 &&
                       GetExitCodeProcess(pi.hProcess, &code) && !code);
    CloseHandle(pi.hProcess);
    return ok;
}

#define REG_CAP (MAX_PATH + 64)
static bool reg_text(HKEY key, const wchar_t *name, wchar_t out[REG_CAP]) {
    DWORD bytes = REG_CAP * sizeof(wchar_t);
    return RegGetValueW(key, NULL, name, RRF_RT_REG_SZ, NULL, out, &bytes) == ERROR_SUCCESS &&
           bytes == (lstrlenW(out) + 1) * sizeof(wchar_t);
}

/* The installed and extractable editions share an image. Never infer the
 * edition from the filename alone or from another copy's registration. */
static int installed(wchar_t dir[MAX_PATH]) {
    wchar_t app[MAX_PATH], path[MAX_PATH], value[REG_CAP];
    DWORD n = GetModuleFileNameW(NULL, app, MAX_PATH);
    if (!n || n >= MAX_PATH) return -1;
    wchar_t *leaf = wcsrchr(app, L'\\');
    if (!leaf || lstrcmpiW(leaf + 1, L"sniplite.exe")) return 0;
    if (leaf - app >= MAX_PATH - 32) return -1;
    lstrcpynW(dir, app, (int)(leaf - app) + 1);
    wsprintfW(path, L"%s\\sniplite-uninstall.exe", dir);
    DWORD attr = GetFileAttributesW(path);
    int portable = attr == INVALID_FILE_ATTRIBUTES && GetLastError() == ERROR_FILE_NOT_FOUND ? 0 : -1;
    HKEY key;
    LONG rc = RegOpenKeyExW(HKEY_CURRENT_USER, ARP, 0, KEY_QUERY_VALUE | KEY_WOW64_64KEY, &key);
    if (rc != ERROR_SUCCESS) return rc == ERROR_FILE_NOT_FOUND ? portable : -1;
    int result = -1;
    if (reg_text(key, L"InstallLocation", value)) {
        if (lstrcmpiW(value, dir)) result = portable;
        else if (leaf - app > 3 && leaf - app < 200 && dir[1] == L':' && dir[2] == L'\\' &&
                 !(attr & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) &&
                 !(GetFileAttributesW(dir) & FILE_ATTRIBUTE_REPARSE_POINT) &&
                 !(GetFileAttributesW(app) & FILE_ATTRIBUTE_REPARSE_POINT) &&
                 reg_text(key, L"DisplayIcon", value) && !lstrcmpiW(value, app)) {
            /* Upgrades from 1.x keep their per-installation GUID. */
            wchar_t expected[REG_CAP];
            int len = wsprintfW(expected, L"\"%s\"", path);
            if (reg_text(key, L"Instance", value) && lstrlenW(value) == 38)
                wsprintfW(expected + len, L" /INSTANCE=%s", value);
            if (reg_text(key, L"UninstallString", value) && !lstrcmpiW(value, expected)) result = 1;
        }
    }
    RegCloseKey(key);
    return result;
}

/* Verify the on-disk bytes under the same read lock held through process
 * creation. The downloaded image already passed the release SHA-256 check. */
static bool stage(update_job_t *j) {
    DWORD n = GetTempPathW(MAX_PATH, j->setup);
    if (!n || n >= MAX_PATH - 32) return false;
    wsprintfW(j->setup + n, L"sniplite.%08x%08x.exe", GetCurrentProcessId(), GetTickCount());
    if (!write_image(j->setup, j->image, j->size)) return false;
    HANDLE f = CreateFileW(j->setup, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, NULL);
    if (f == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER size;
    bool ok = GetFileSizeEx(f, &size) && size.QuadPart == j->size;
    BYTE bytes[4096];
    for (DWORD pos = 0; ok && pos < j->size; pos += sizeof(bytes)) {
        DWORD chunk = min(sizeof(bytes), j->size - pos), read;
        ok = ReadFile(f, bytes, chunk, &read, NULL) && read == chunk && !memcmp(bytes, j->image + pos, chunk);
    }
    if (ok) {
        j->guard = f;
        return true;
    }
    CloseHandle(f);
    DeleteFileW(j->setup);
    return false;
}

/* An empty buffer requests only the first Location header. Never follow
 * redirects for metadata, and never allow an asset to downgrade to HTTP. */
static bool get(HINTERNET session, const wchar_t *host, const wchar_t *path,
                BYTE *buffer, DWORD limit, DWORD *length, char location[256]) {
    bool ok = false;
    HINTERNET c = WinHttpConnect(session, host, INTERNET_DEFAULT_HTTPS_PORT, 0);
    if (!c) return false;
    HINTERNET r = WinHttpOpenRequest(c, L"GET", path, NULL, NULL, NULL, WINHTTP_FLAG_SECURE);
    if (r) {
        DWORD policy = location ? WINHTTP_OPTION_REDIRECT_POLICY_NEVER : WINHTTP_OPTION_REDIRECT_POLICY_DISALLOW_HTTPS_TO_HTTP;
        DWORD status = 0, n = sizeof(status);
        if (WinHttpSetOption(r, WINHTTP_OPTION_REDIRECT_POLICY, &policy, sizeof(policy)) &&
            WinHttpSendRequest(r, NULL, 0, NULL, 0, 0, 0) && WinHttpReceiveResponse(r, NULL) &&
            WinHttpQueryHeaders(r, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, NULL, &status, &n, NULL)) {
            if (location && status >= 300 && status < 400) {
                wchar_t url[256];
                n = sizeof(url);
                ok = WinHttpQueryHeaders(r, WINHTTP_QUERY_LOCATION, NULL, url, &n, NULL) &&
                     win_utf8(url, location, 256) > 0;
            } else if (!location && status == 200) {
                DWORD total = 0, got = 0;
                BYTE extra;
                while (WinHttpReadData(r, total == limit ? &extra : buffer + total,
                                       total == limit ? 1 : limit - total, &got)) {
                    if (!got) {
                        *length = total;
                        ok = total != 0;
                        break;
                    }
                    if (got > limit - total) break;
                    total += got;
                }
            }
        }
        WinHttpCloseHandle(r);
    }
    WinHttpCloseHandle(c);
    return ok;
}

bool win_ocr_download(BYTE *data, DWORD max, DWORD *size) {
    HINTERNET session = WinHttpOpen(L"sniplite", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, NULL, NULL, 0);
    if (!session) return false;
    WinHttpSetTimeouts(session, 10000, 10000, 10000, 30000);
    bool ok = get(session, L"github.com", REPO L"/releases/download/ocr-2/sniplite_ocr.zip", data, max, size, NULL);
    WinHttpCloseHandle(session);
    return ok;
}

static DWORD download(HINTERNET session, update_job_t *j) {
    wchar_t path[160], tag[24];
    const char *asset = win_ocr_packed() ? "sniplite-ocr.exe" : "sniplite.exe";
    wchar_t dir[MAX_PATH];
    int setup = installed(dir);
    if (setup < 0) return SNIP_UPDATE_INSTALL_ERROR;
    if (setup) asset = INSTALLER;
    if (!win_wide(j->tag, tag, 24)) return SNIP_UPDATE_INVALID;
    wsprintfW(path, L"/repos" REPO L"/releases/tags/%s", tag);
    DWORD n = 0;
    BYTE expected[32], actual[32];
    BYTE *json = malloc(256 * 1024);
    if (!json) return SNIP_UPDATE_INSTALL_ERROR;
    bool ok = get(session, L"api.github.com", path, json, 256 * 1024, &n, NULL);
    if (ok) j->size = snip_update_asset(json, n, j->tag, asset, expected);
    free(json);
    if (!ok) return SNIP_UPDATE_NETWORK;
    if (!j->size) return SNIP_UPDATE_INVALID;

    wsprintfW(path, REPO L"/releases/download/%s/%S", tag, asset);
    j->image = malloc(j->size);
    if (!j->image || !get(session, L"github.com", path, j->image, j->size, &n, NULL)) return SNIP_UPDATE_NETWORK;
    if (n != j->size || memcmp(j->image, "MZ", 2) ||
        BCryptHash(BCRYPT_SHA256_ALG_HANDLE, NULL, 0, j->image, n, actual, sizeof(actual)) ||
        memcmp(expected, actual, sizeof(actual))) return SNIP_UPDATE_INVALID;
    if (setup && !stage(j)) return SNIP_UPDATE_INSTALL_ERROR;
    return 0;
}

static void transfer(update_job_t *j) {
    HINTERNET session = WinHttpOpen(L"sniplite", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, NULL, NULL, 0);
    j->error = SNIP_UPDATE_NETWORK;
    if (session) {
        WinHttpSetTimeouts(session, 8000, 8000, 15000, 15000);
        if (*j->tag) j->error = download(session, j);
        else if (get(session, L"github.com", REPO L"/releases/latest", NULL, 0, NULL, j->location)) j->error = 0;
        WinHttpCloseHandle(session);
    }
}

static DWORD WINAPI worker(void *arg) {
    update_job_t *j = arg;
    transfer(j);
    HWND owner = j->owner;
    InterlockedExchange(&j->complete, 1);
    PostMessageW(owner, WM_UPDATE_READY, 0, 0);
    return 0;
}

/* Keep the previous executable until the new process has been created. */
static bool replace_image(const BYTE *image, DWORD size) {
    wchar_t app[MAX_PATH], tmp[MAX_PATH], backup[MAX_PATH];
    DWORD n = GetModuleFileNameW(NULL, app, MAX_PATH);
    if (!n || n >= MAX_PATH - 19) return false;
    wsprintfW(tmp, L"%s.%08x.tmp", app, GetCurrentProcessId());
    wsprintfW(backup, L"%s.%08x.previous", app, GetCurrentProcessId());
    if (!write_image(tmp, image, size)) return false;
    if (MoveFileW(app, backup)) {
        if (MoveFileW(tmp, app)) {
            if (launch(app, NULL, NULL, false)) return true;
            MoveFileExW(backup, app, MOVEFILE_REPLACE_EXISTING);
        } else {
            /* A concurrent writer may have claimed the name. Keep both files. */
            MoveFileW(backup, app);
        }
    }
    DeleteFileW(tmp);
    return false;
}

static bool busy(win_context_t *win) {
    return win->pin_count || win_ocr_visible() || win->ocr_downloading || win->ocr_job || snip_core_is_capturing() || win_record_state() || win_long_active();
}

static bool install_update(bool wait) {
    wchar_t dir[MAX_PATH];
    if (installed(dir) != (job.guard != NULL)) return false;
    if (job.guard) {
        wchar_t cmd[MAX_PATH * 2 + 48];
        // The console waits for setup. Only the GUI asks setup to wait for
        // its parent process, which releases the mutex as it shuts down.
        int n = wsprintfW(cmd, L"\"%s\" /update \"/D=%s\"", job.setup, dir);
        if (!wait) wsprintfW(cmd+n, L" /parent=%u", GetCurrentProcessId());
        return launch(job.setup, cmd, dir, wait);
    }
    return replace_image(job.image, job.size);
}

static void cleanup(void) {
    if (job.guard) {
        CloseHandle(job.guard);
        job.guard = NULL;
        if (job.error || !job.owner) DeleteFileW(job.setup);
    }
    free(job.image);
    job.image = NULL;
}

/* The 1.x console never starts a daemon for update and only installs
 * registered copies. Setup checks busy editors before touching files. */
DWORD win_update_cli(bool install, char tag[24], bool *done) {
    wchar_t dir[MAX_PATH];
    int setup = installed(dir);
    if (!setup) return 0;
    if (setup < 0) return SNIP_UPDATE_INSTALL_ERROR;
    transfer(&job);
    if (job.error) return job.error;
    DWORD state = snip_update_check(job.location, tag);
    if (install && state == SNIP_UPDATE_AVAILABLE) {
        memcpy(job.tag, tag, sizeof(job.tag));
        transfer(&job);
        if (!job.error && job.guard) *done = install_update(true);
        cleanup();
        if (!*done) return SNIP_UPDATE_INSTALL_ERROR;
    }
    return state;
}

void win_update_start(win_context_t *win, win_update_request_t request) {
    bool install = request == WIN_UPDATE_INSTALL;
    if (!snip_update_begin(install, job.tag)) return;
    if (install && busy(win)) {
        snip_update_end(SNIP_UPDATE_BUSY, NULL);
    } else {
        job.automatic = request == WIN_UPDATE_AUTO;
        job.owner = win->daemon_hwnd;
        HANDLE thread = CreateThread(NULL, 0, worker, &job, 0, NULL);
        if (thread) CloseHandle(thread);
        else snip_update_end(SNIP_UPDATE_NETWORK, NULL);
    }
    if (win->prefs_hwnd) InvalidateRect(win->prefs_hwnd, NULL, FALSE);
}

void win_update_finish(win_context_t *win) {
    if (!InterlockedExchange(&job.complete, 0)) return;
    if (!job.error && *job.tag) {
        if (busy(win)) job.error = SNIP_UPDATE_BUSY;
        else if (!install_update(false)) job.error = SNIP_UPDATE_INSTALL_ERROR;
        else PostQuitMessage(0);
    }
    cleanup();
    DWORD status = snip_update_end(job.error, job.error || *job.tag ? NULL : job.location);
    if (job.automatic && status == SNIP_UPDATE_AVAILABLE && snip_update_auto())
        win_tray_update(snip_update_available_tag());
    if (win->prefs_hwnd) InvalidateRect(win->prefs_hwnd, NULL, FALSE);
}

void win_update_resume(void) {
    if (restart_thread) {
        ResumeThread(restart_thread);
        CloseHandle(restart_thread);
    }
}
