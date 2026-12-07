/* `sniplite.exe --uninstall [/S]`: removes exactly what the installer and the app
 * created, by name: the Start menu folder, the Startup shortcut, the program files
 * and sniplite.ini next to this exe. Never deletes anything recursively; the folder
 * itself is only removed when it is empty. The running exe is deleted by a small
 * hidden cmd.exe after this process exits. */
#include "ocr.h"
#include "common.h"
#include "install.h"
#include "lang.h"
#include "settings.h"
#include <shlobj.h>

typedef HRESULT(WINAPI *PFN_SHGetFolderPathW)(HWND, int, HANDLE, DWORD, LPWSTR);

static bool join(WCHAR *out, const WCHAR *a, const WCHAR *b)
{
    if (lstrlenW(a) + lstrlenW(b) + 2 > MAX_PATH)
        return false;
    wsprintfW(out, L"%s\\%s", a, b);
    return true;
}

static bool special(PFN_SHGetFolderPathW get, int csidl, const WCHAR *name, WCHAR *out)
{
    WCHAR base[MAX_PATH];
    return get && SUCCEEDED(get(NULL, csidl, NULL, 0, base)) && join(out, base, name);
}

static bool remove_file(const WCHAR *path)
{
    if (DeleteFileW(path))
        return true;
    DWORD err = GetLastError();
    return err == ERROR_FILE_NOT_FOUND || err == ERROR_PATH_NOT_FOUND;
}

static bool cleanup_self(const WCHAR *exe, const WCHAR *dir)
{
    WCHAR sys[MAX_PATH], command[MAX_PATH], shell[MAX_PATH], moved[MAX_PATH];
    UINT length = GetSystemDirectoryW(sys, MAX_PATH);
    if (!length || length >= MAX_PATH || !join(shell, sys, L"cmd.exe") ||
        lstrlenW(exe) + 16 > MAX_PATH)
        return false;
    /* Free the install destination before handing cleanup off. A new install
     * starting after this process leaves must never have its fresh exe deleted. */
    wsprintfW(moved, L"%s.%lu.old", exe, GetTickCount());
    if (!SetEnvironmentVariableW(L"SNIPLITE_REMOVE_EXE", moved) || !SetEnvironmentVariableW(L"SNIPLITE_REMOVE_DIR", dir) ||
        !MoveFileExW(exe, moved, MOVEFILE_WRITE_THROUGH))
        return false;
    /* Paths are arguments expanded once from this process's environment. Keep
     * delayed expansion off so percent signs and exclamation marks stay literal. */
    lstrcpyW(command, L"cmd.exe /d /v:off /c ping -n 3 127.0.0.1 >nul & del /f /q \"%SNIPLITE_REMOVE_EXE%\" & rmdir \"%SNIPLITE_REMOVE_DIR%\"");
    STARTUPINFOW si = {sizeof si};
    PROCESS_INFORMATION pi;
    bool started = CreateProcessW(shell, command, NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, sys, &si, &pi) != 0;
    if (started) {
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    } else
        MoveFileExW(moved, exe, MOVEFILE_WRITE_THROUGH);
    return started;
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

static bool uninstall_files(const WCHAR *dir, const WCHAR *exe)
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

    HMODULE sh = LoadLibraryW(L"shell32.dll");
    PFN_SHGetFolderPathW get = sh ? (PFN_SHGetFolderPathW)(void *)GetProcAddress(sh, "SHGetFolderPathW") : NULL;
    bool ok = true;
    if (special(get, CSIDL_PROGRAMS, MENU_FOLDER, p)) {
        ok &= join(q, p, MENU_APP_LNK) && remove_file(q);
        for (int i = 0; i < LG_COUNT; i++) { /* named in the language it was installed in */
            WCHAR name[UNINSTALL_LNK_MAX];
            uninstall_lnk(i, name);
            ok &= join(q, p, name) && remove_file(q);
        }
        RemoveDirectoryW(p); /* only succeeds when empty */
    } else
        ok = false;
    if (special(get, CSIDL_STARTUP, STARTUP_LNK, p))
        ok &= remove_file(p);
    else
        ok = false;
    if (sh)
        FreeLibrary(sh);

    bool removed = ocr_remove();
    for (int i = 0; i < 19 && !removed; i++) { /* an OCR helper can still hold the DLLs briefly */
        Sleep(100);
        removed = ocr_remove();
    }
    ok &= removed;
    static const WCHAR *files[] = {L"sniplite.com", L"sniplite.ini", L"sniplite.exe.new", L"sniplite.com.new",
                                    L"sniplite.exe.rollback", L"sniplite.com.rollback", SETUP_TXN L".new"};
    for (int i = 0; i < COUNTOF(files); i++)
        ok &= join(p, dir, files[i]) && remove_file(p);
    WIN32_FIND_DATAW fd; /* sniplite.exe.old, sniplite.com.old, sniplite.exe.<n>.old */
    HANDLE fh = join(q, dir, L"sniplite.*.old") ? FindFirstFileW(q, &fd) : INVALID_HANDLE_VALUE;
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
    return ok && cleanup_self(exe, dir);
}

int uninstall_main(bool silent)
{
    WCHAR exe[MAX_PATH], dir[MAX_PATH];
    DWORD n = GetModuleFileNameW(NULL, exe, MAX_PATH);
    if (!n || n >= MAX_PATH)
        return EXIT_FAIL;
    lstrcpyW(dir, exe);
    WCHAR *sl = wcsrchr(dir, L'\\');
    if (!sl)
        return EXIT_FAIL;
    *sl = 0;
    if (!silent &&
        MessageBoxW(NULL, T(UNINST_CONFIRM), T(UNINST_TITLE), MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) != IDYES)
        return EXIT_FAIL;
    HANDLE mutex = install_lock();
    bool ok = mutex && uninstall_files(dir, exe);
    if (mutex)
        install_unlock(mutex);
    if (!ok && !silent)
        MessageBoxW(NULL, T(UNINST_FAILED), T(UNINST_TITLE), MB_OK | MB_ICONERROR);
    return ok ? EXIT_OK : EXIT_FAIL;
}
