/* The standalone uninstaller removes installed files. The native preflight
 * closes this copy of SnipLite and removes its numbered installer backups. */
#include "common.h"
#include "install.h"
#include "lang.h"
#include "settings.h"


static bool join(WCHAR *out, const WCHAR *a, const WCHAR *b)
{
    if (lstrlenW(a) + lstrlenW(b) + 2 > MAX_PATH)
        return false;
    wsprintfW(out, L"%s\\%s", a, b);
    return true;
}

static bool remove_file(const WCHAR *path)
{
    if (DeleteFileW(path))
        return true;
    DWORD err = GetLastError();
    return err == ERROR_FILE_NOT_FOUND || err == ERROR_PATH_NOT_FOUND;
}

static bool wait_end(HANDLE p)
{
    if (!p)
        return true;
    bool ended = WaitForSingleObject(p, 5000) == WAIT_OBJECT_0;
    CloseHandle(p);
    return ended;
}

/* Close a sniplite window (and with it its process) and wait for the process to end,
 * so its exe is no longer in use. One that runs as administrator never gets WM_CLOSE
 * from here: its background process is sent the `quit` command of sniplite.com instead,
 * which it lets in, and closes its helper windows itself. Such a helper's process is
 * returned, to be waited for after that. */
static HANDLE close_wait(HWND w, const WCHAR *exe, bool daemon, bool *closed)
{
    if (!w)
        return NULL;
    DWORD pid = 0;
    GetWindowThreadProcessId(w, &pid);
    HANDLE h = pid ? OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid) : NULL;
    WCHAR image[MAX_PATH];
    DWORD size = COUNTOF(image);
    if (!h || !QueryFullProcessImageNameW(h, 0, image, &size)) {
        if (h)
            CloseHandle(h);
        *closed &= !IsWindow(w);
        return NULL;
    }
    if (lstrcmpiW(image, exe)) {
        CloseHandle(h);
        return NULL;
    }
    if (!ipc_close(w)) {
        if (!daemon)
            return h;
        static const WCHAR quit[] = L"\x1F" L"quit"; /* no folder, then the command */
        COPYDATASTRUCT cd = {IPC_REQ, sizeof quit, (void *)quit};
        SendMessageTimeoutW(w, WM_COPYDATA, 0, (LPARAM)&cd, SMTO_ABORTIFHUNG, 5000, NULL);
    }
    *closed &= wait_end(h);
    return NULL;
}

static bool prepare_files(const WCHAR *dir, const WCHAR *exe)
{
    WCHAR p[MAX_PATH], q[MAX_PATH];
    if (!join(p, dir, SETUP_TXN) || GetFileAttributesW(p) != INVALID_FILE_ATTRIBUTES ||
        GetLastError() != ERROR_FILE_NOT_FOUND)
        return false;
    /* the helper windows first (they could write the settings file again), then the
     * background process and its pins */
    bool closed = true;
    HANDLE list = close_wait(ipc_find_dialog(SHORTCUTS_MARK), exe, false, &closed);
    HANDLE prefs = close_wait(ipc_find_dialog(SETTINGS_MARK), exe, false, &closed);
    close_wait(FindWindowW(DAEMON_CLASS, NULL), exe, true, &closed);
    closed &= wait_end(list);
    closed &= wait_end(prefs);
    if (!closed)
        return false;

    bool ok = true;
    WIN32_FIND_DATAW fd; /* sniplite.exe.old, sniplite.com.old, sniplite.exe.<n>.old */
    HANDLE fh = join(q, dir, L"sniplite*.old") ? FindFirstFileW(q, &fd) : INVALID_HANDLE_VALUE;
    if (fh != INVALID_HANDLE_VALUE) {
        do
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && old_install_image(fd.cFileName))
                ok &= join(p, dir, fd.cFileName) && remove_file(p);
        while (FindNextFileW(fh, &fd));
        ok &= GetLastError() == ERROR_NO_MORE_FILES;
        FindClose(fh);
    } else {
        ok &= GetLastError() == ERROR_FILE_NOT_FOUND;
    }
    return ok;
}

static bool registered_image(WCHAR *exe, WCHAR *dir)
{
    WCHAR location[MAX_PATH];
    DWORD bytes = sizeof location;
    if (RegGetValueW(HKEY_CURRENT_USER, SNIPLITE_INSTALL_KEY, L"InstallLocation",
                     RRF_RT_REG_SZ | RRF_SUBKEY_WOW6464KEY, NULL, location, &bytes) != ERROR_SUCCESS)
        return false;
    DWORD len = GetModuleFileNameW(NULL, exe, MAX_PATH);
    if (!len || len >= MAX_PATH)
        return false;
    lstrcpyW(dir, exe);
    WCHAR *name = wcsrchr(dir, L'\\');
    if (!name || lstrcmpiW(name + 1, L"sniplite.exe"))
        return false;
    *name = 0;
    int n = lstrlenW(location);
    while (n && location[n - 1] == L'\\') location[--n] = 0;
    return !lstrcmpiW(dir, location);
}

static void ready_name(DWORD pid, WCHAR *out)
{
    wsprintfW(out, L"Local\\SnipLite.Uninstall.Ready.%lu", pid);
}

/* The worker holds the installation mutex before invoking this preflight.
 * Release the original CLI image before the worker removes it. */
static bool release_caller(const WCHAR *arg, const WCHAR *exe)
{
    if (!arg || !*arg)
        return true; /* Windows Settings or direct uninstaller */
    DWORD pid = 0;
    while (*arg) {
        DWORD digit = (DWORD)(*arg++ - L'0');
        if (digit > 9 || pid > (MAXDWORD - digit) / 10)
            return false;
        pid = pid * 10 + digit;
    }
    if (!pid || pid == GetCurrentProcessId()) return false;
    HANDLE caller = OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!caller)
        return GetLastError() == ERROR_INVALID_PARAMETER;
    WCHAR image[MAX_PATH], name[80];
    DWORD n = COUNTOF(image);
    ready_name(pid, name);
    HANDLE ready = OpenEventW(EVENT_MODIFY_STATE, FALSE, name);
    bool ok = ready && QueryFullProcessImageNameW(caller, 0, image, &n) && !lstrcmpiW(exe, image) &&
              SetEvent(ready) && WaitForSingleObject(caller, 30000) == WAIT_OBJECT_0;
    if (ready) CloseHandle(ready);
    CloseHandle(caller);
    return ok;
}

int uninstall_prepare(const WCHAR *caller)
{
    WCHAR exe[MAX_PATH], dir[MAX_PATH];
    if (!registered_image(exe, dir))
        return EXIT_FAIL;
    bool ok = prepare_files(dir, exe) && release_caller(caller, exe);
    return ok ? EXIT_OK : EXIT_FAIL;
}

int uninstall_main(bool silent)
{
    WCHAR exe[MAX_PATH], dir[MAX_PATH], engine[MAX_PATH], cmd[MAX_PATH + 100], name[80];
    WCHAR product[39];
    DWORD size = sizeof product;
    if (!registered_image(exe, dir) || RegGetValueW(HKEY_CURRENT_USER, SNIPLITE_INSTALL_KEY, L"Instance",
            RRF_RT_REG_SZ | RRF_SUBKEY_WOW6464KEY, NULL, product, &size) != ERROR_SUCCESS || lstrlenW(product) != 38)
        return EXIT_FAIL;
    for (int i = 0; i < 38; ++i) {
        WCHAR c = product[i];
        if (i == 0 || i == 37 || i == 9 || i == 14 || i == 19 || i == 24) {
            if (c != (i == 0 ? L'{' : i == 37 ? L'}' : L'-')) return EXIT_FAIL;
        } else if (!((c >= L'0' && c <= L'9') || ((c | 32) >= L'a' && (c | 32) <= L'f'))) {
            return EXIT_FAIL;
        }
    }
    if (!silent &&
        MessageBoxW(NULL, T(UNINST_CONFIRM), T(UNINST_TITLE), MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) != IDYES)
        return EXIT_FAIL;
    DWORD pid = GetCurrentProcessId();
    ready_name(pid, name);
    HANDLE ready = CreateEventW(NULL, TRUE, FALSE, name);
    wsprintfW(name, L"Local\\SnipLite.Uninstall.Failed.%lu", pid);
    HANDLE failed = CreateEventW(NULL, TRUE, FALSE, name);
    bool ok = false;
    if (ready && failed && join(engine, dir, UNINSTALL_EXE)) {
        wsprintfW(cmd, L"\"%s\" /S /CALLERPID=%lu /INSTANCE=%s", engine, pid, product);
        STARTUPINFOW si = {sizeof si};
        PROCESS_INFORMATION pi;
        if (CreateProcessW(engine, cmd, NULL, NULL, FALSE, 0, NULL, dir, &si, &pi)) {
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);
            /* NSIS hands off from the installed image to its own temporary
             * worker. The first process exiting is not a completion signal. */
            HANDLE wait[] = {ready, failed};
            ok = WaitForMultipleObjects(2, wait, FALSE, 90000) == WAIT_OBJECT_0;
        }
    }
    if (ready) CloseHandle(ready);
    if (failed) CloseHandle(failed);
    if (!ok && !silent)
        MessageBoxW(NULL, T(UNINST_FAILED), T(UNINST_TITLE), MB_OK | MB_ICONERROR);
    return ok ? EXIT_OK : EXIT_FAIL;
}
