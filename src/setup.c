/* sniplite_win_setup_amd64.exe: the installer.
 *
 * Per-user installation. Copies the app, CLI and standard uninstaller that are
 * embedded as resources into the install folder, adds a Start menu folder (sniplite and
 * its uninstaller), optionally the Startup shortcut, then starts sniplite. The new files
 * are written first (*.new); only then is a running sniplite closed and all files
 * swapped together. An interrupted swap is rolled back before the next install.
 * Replaced files still in use are kept as *.old for sniplite's next start to clean up.
 *
 * The install folder: the one given with /D=, else where sniplite is installed already
 * (the folder its Start menu shortcut points into), else %LOCALAPPDATA%\Programs\sniplite.
 * A first install may choose another folder in the window; an installation is replaced
 * where it is (to move it, uninstall it first).
 *
 *   sniplite_win_setup_amd64.exe            window: the folder, and two checkboxes: start with
 *                                           Windows, and the text recognition module (off unless
 *                                           ticked: sniplite then downloads it, in its preferences)
 *   sniplite_win_setup_amd64.exe /S         silent; a fresh install turns start with Windows on
 *   sniplite_win_setup_amd64.exe /update    silent, keeps the current choice
 *   ... "/D=C:\some folder\sniplite"        into that folder (a whole path; not a drive by itself)
 * Exit code 0 = installed, 1 = failed or cancelled.
 *
 * The window speaks the language sniplite is set to (an installed sniplite.ini),
 * else the language of Windows. */
#include "common.h"
#include "install.h"
#include "ini.h"
#include "resource.h"
#include <shlobj.h>
#include <shobjidl.h>

enum { WARN_LINKS = 1, WARN_START = 2 };

static struct {
    WCHAR dir[MAX_PATH], exe[MAX_PATH], uninstaller[MAX_PATH];
    HFONT title_font;
    WCHAR instance[39];
    unsigned warnings;
    bool done;
} I;

static bool exists(const WCHAR *p) { return GetFileAttributesW(p) != INVALID_FILE_ATTRIBUTES; }

static bool join(WCHAR *out, const WCHAR *a, const WCHAR *b)
{
    if (lstrlenW(a) + lstrlenW(b) + 2 > MAX_PATH)
        return false;
    wsprintfW(out, L"%s\\%s", a, b);
    return true;
}

static bool special(int csidl, const WCHAR *name, WCHAR *out)
{
    WCHAR base[MAX_PATH];
    return SUCCEEDED(SHGetFolderPathW(NULL, csidl, NULL, 0, base)) && join(out, base, name);
}

static bool make_link(const WCHAR *lnk, const WCHAR *target, const WCHAR *args)
{
    IShellLinkW *sl = NULL;
    IPersistFile *pf = NULL;
    bool ok = false;
    if (SUCCEEDED(CoCreateInstance(&CLSID_ShellLink, NULL, CLSCTX_INPROC_SERVER, &IID_IShellLinkW, (void **)&sl))) {
        if (SUCCEEDED(IShellLinkW_SetPath(sl, target)) && (!args || SUCCEEDED(IShellLinkW_SetArguments(sl, args))) &&
            SUCCEEDED(IShellLinkW_SetWorkingDirectory(sl, I.dir)) && SUCCEEDED(IShellLinkW_SetIconLocation(sl, I.exe, 0)) &&
            SUCCEEDED(IShellLinkW_QueryInterface(sl, &IID_IPersistFile, (void **)&pf))) {
            ok = SUCCEEDED(IPersistFile_Save(pf, lnk, TRUE));
            IPersistFile_Release(pf);
        }
        IShellLinkW_Release(sl);
    }
    return ok;
}

static bool autostart_on(void)
{
    WCHAR p[MAX_PATH];
    return special(CSIDL_STARTUP, STARTUP_LNK, p) && exists(p);
}

/* I.dir and I.exe from a path: made whole, without a last backslash. Not a drive by
 * itself: "C:" would even mean the folder the installer was started in. */
static bool set_dir(const WCHAR *dir)
{
    WCHAR full[MAX_PATH];
    int given = lstrlenW(dir);
    while (given > 0 && (dir[given - 1] == L'\\' || dir[given - 1] == L'/'))
        given--;
    DWORD n = given > 0 && dir[given - 1] != L':' ? GetFullPathNameW(dir, MAX_PATH, full, NULL) : 0;
    if (!n || n >= MAX_PATH)
        return false;
    while (n > 0 && full[n - 1] == L'\\')
        full[--n] = 0;
    if (!join(I.exe, full, L"sniplite.exe") || !join(I.uninstaller, full, UNINSTALL_EXE))
        return false;
    lstrcpyW(I.dir, full);
    return true;
}

/* Where sniplite is installed: the folder its Start menu shortcut points into, if the
 * program is still there. The shortcut is read as it is, nothing is searched for. */
static bool installed_dir(WCHAR *dir)
{
    WCHAR menu[MAX_PATH], lnk[MAX_PATH], exe[MAX_PATH] = L"";
    IShellLinkW *sl = NULL;
    IPersistFile *pf = NULL;
    if (!special(CSIDL_PROGRAMS, MENU_FOLDER, menu) || !join(lnk, menu, MENU_APP_LNK) || !exists(lnk))
        return false;
    if (SUCCEEDED(CoCreateInstance(&CLSID_ShellLink, NULL, CLSCTX_INPROC_SERVER, &IID_IShellLinkW, (void **)&sl))) {
        if (SUCCEEDED(IShellLinkW_QueryInterface(sl, &IID_IPersistFile, (void **)&pf))) {
            if (FAILED(IPersistFile_Load(pf, lnk, STGM_READ)) || IShellLinkW_GetPath(sl, exe, MAX_PATH, NULL, SLGP_RAWPATH) != S_OK)
                exe[0] = 0;
            IPersistFile_Release(pf);
        }
        IShellLinkW_Release(sl);
    }
    WCHAR *name = wcsrchr(exe, L'\\');
    if (!name || lstrcmpiW(name + 1, L"sniplite.exe") || !exists(exe))
        return false;
    *name = 0;
    lstrcpyW(dir, exe);
    return true;
}

/* The folder picker of Windows. The program gets a folder of its own in what was picked,
 * unless a folder named sniplite was picked. */
static bool browse(HWND owner)
{
    IFileOpenDialog *d = NULL;
    IShellItem *item = NULL;
    WCHAR *path = NULL;
    bool ok = false;
    if (FAILED(CoCreateInstance(&CLSID_FileOpenDialog, NULL, CLSCTX_INPROC_SERVER, &IID_IFileOpenDialog, (void **)&d)))
        return false;
    DWORD opt = 0;
    IFileOpenDialog_GetOptions(d, &opt);
    IFileOpenDialog_SetOptions(d, opt | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM);
    if (SUCCEEDED(IFileOpenDialog_Show(d, owner)) && SUCCEEDED(IFileOpenDialog_GetResult(d, &item))) {
        if (SUCCEEDED(IShellItem_GetDisplayName(item, SIGDN_FILESYSPATH, &path))) {
            WCHAR dir[MAX_PATH + 16];
            int n = lstrlenW(path);
            if (n > 0 && n < MAX_PATH) {
                lstrcpyW(dir, path);
                while (n > 0 && dir[n - 1] == L'\\')
                    dir[--n] = 0;
                const WCHAR *last = wcsrchr(dir, L'\\');
                if (lstrcmpiW(last ? last + 1 : dir, L"sniplite"))
                    lstrcatW(dir, L"\\sniplite");
                ok = set_dir(dir);
            }
            CoTaskMemFree(path);
        }
        IShellItem_Release(item);
    }
    IFileOpenDialog_Release(d);
    return ok;
}

/* Close the background process (and its pins). Helper processes started from the
 * installed exe (preferences, save dialog) may keep running: their exe is moved aside.
 * One that runs as administrator never gets WM_CLOSE from here, but takes the commands
 * of sniplite.com: left running, it would go on as the old version until a restart. */
static bool stop_running(void)
{
    HWND d = FindWindowW(DAEMON_CLASS, NULL);
    if (!d)
        return true;
    DWORD pid = 0;
    GetWindowThreadProcessId(d, &pid);
    HANDLE p = pid ? OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid) : NULL;
    if (!p)
        return !IsWindow(d);
    WCHAR target[MAX_PATH];
    DWORD chars = COUNTOF(target);
    if (!QueryFullProcessImageNameW(p, 0, target, &chars)) {
        CloseHandle(p);
        return !IsWindow(d);
    }
    if (lstrcmpiW(target, I.exe)) {
        CloseHandle(p);
        return true;
    }
    if (!PostMessageW(d, WM_CLOSE, 0, 0)) {
        static const WCHAR quit[] = L"\x1F" L"quit"; /* no folder, then the command */
        COPYDATASTRUCT cd = {IPC_REQ, sizeof quit, (void *)quit};
        SendMessageTimeoutW(d, WM_COPYDATA, 0, (LPARAM)&cd, SMTO_ABORTIFHUNG, 5000, NULL);
    }
    bool exited = WaitForSingleObject(p, 5000) == WAIT_OBJECT_0;
    CloseHandle(p);
    return exited;
}

/* Keep the first two indices compatible with the original two-file journal. */
static const struct {
    int id;
    const WCHAR *name;
} kFiles[] = {{IDR_APP_EXE, L"sniplite.exe"}, {IDR_APP_COM, L"sniplite.com"}, {IDR_UNINSTALL_EXE, UNINSTALL_EXE}};
static bool paths(int i, WCHAR *path, WCHAR *tmp, WCHAR *old)
{
    if (!join(path, I.dir, kFiles[i].name) || lstrlenW(path) + COUNTOF(L".rollback") > MAX_PATH)
        return false;
    wsprintfW(tmp, L"%s.new", path);
    wsprintfW(old, L"%s.rollback", path);
    return true;
}

/* A virus scanner often holds a freshly written exe for a moment: retry for ~2 s. */
static bool move_retry(const WCHAR *from, const WCHAR *to, DWORD flags)
{
    for (int k = 0; k < 20; k++) {
        if (MoveFileExW(from, to, flags))
            return true;
        if (GetFileAttributesW(from) == INVALID_FILE_ATTRIBUTES)
            return false;
        Sleep(100);
    }
    return false;
}

/* Step 1: write <name>.new next to the current file. Nothing in use is touched. */
static bool write_new(int i)
{
    HRSRC r = FindResourceW(NULL, MAKEINTRESOURCEW(kFiles[i].id), (LPCWSTR)RT_RCDATA);
    HGLOBAL g = r ? LoadResource(NULL, r) : NULL;
    const void *data = g ? LockResource(g) : NULL;
    DWORD size = r ? SizeofResource(NULL, r) : 0;
    WCHAR path[MAX_PATH], tmp[MAX_PATH], old[MAX_PATH];
    if (!data || !size || !paths(i, path, tmp, old))
        return false;
    HANDLE f = CreateFileW(tmp, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE)
        return false;
    DWORD w = 0;
    bool ok = WriteFile(f, data, size, &w, NULL) && w == size && FlushFileBuffers(f);
    if (!CloseHandle(f) || !ok) {
        DeleteFileW(tmp);
        return false;
    }
    return true;
}

static bool remove_file(const WCHAR *path)
{
    if (DeleteFileW(path))
        return true;
    DWORD e = GetLastError();
    return e == ERROR_FILE_NOT_FOUND || e == ERROR_PATH_NOT_FOUND;
}

/* Backups are private to a swap while the journal exists. Once committed, an old
 * helper that still has one mapped may defer its removal until the next app start. */
static bool retire_backup(const WCHAR *path, const WCHAR *old)
{
    if (remove_file(old))
        return true;
    if (lstrlenW(path) + 16 > MAX_PATH)
        return false;
    WCHAR aside[MAX_PATH];
    wsprintfW(aside, L"%s.%lu.old", path, GetTickCount());
    return MoveFileExW(old, aside, MOVEFILE_WRITE_THROUGH) != 0;
}

static bool swap(int i, BYTE had)
{
    WCHAR path[MAX_PATH], tmp[MAX_PATH], old[MAX_PATH];
    return paths(i, path, tmp, old) &&
           (!(had & (1u << i)) || move_retry(path, old, MOVEFILE_WRITE_THROUGH)) &&
           move_retry(tmp, path, MOVEFILE_WRITE_THROUGH);
}

/* Use the single per-user Apps entry for discovery and uninstall, including
 * when the user has deleted a Start menu shortcut or the main executable. */
static LSTATUS registered_dir(WCHAR *dir)
{
    HKEY key;
    LSTATUS rc = RegOpenKeyExW(HKEY_CURRENT_USER, SNIPLITE_INSTALL_KEY, 0, KEY_READ | KEY_WOW64_64KEY, &key);
    if (rc != ERROR_SUCCESS)
        return rc;
    DWORD bytes = MAX_PATH * sizeof(WCHAR);
    rc = RegGetValueW(key, NULL, L"InstallLocation", RRF_RT_REG_SZ, NULL, dir, &bytes);
    RegCloseKey(key);
    return rc == ERROR_FILE_NOT_FOUND || (rc == ERROR_SUCCESS && !*dir) ? ERROR_INVALID_DATA : rc;
}

static bool set_string(HKEY key, const WCHAR *name, const WCHAR *text)
{
    return RegSetValueExW(key, name, 0, REG_SZ, (const BYTE *)text,
                          (lstrlenW(text) + 1) * sizeof(WCHAR)) == ERROR_SUCCESS;
}

static bool register_uninstaller(const WCHAR *instance)
{
    HKEY key;
    DWORD disposition;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, SNIPLITE_INSTALL_KEY, 0, NULL, 0, KEY_SET_VALUE | KEY_WOW64_64KEY,
                        NULL, &key, &disposition) != ERROR_SUCCESS)
        return false;
    WCHAR cmd[MAX_PATH + 64];
    wsprintfW(cmd, L"\"%s\" /INSTANCE=%s", I.uninstaller, instance);
    bool ok = set_string(key, L"InstallLocation", I.dir) && set_string(key, L"Instance", instance) &&
              set_string(key, L"UninstallString", cmd);
    lstrcatW(cmd, L" /S");
    DWORD one = 1;
    ok = ok && set_string(key, L"QuietUninstallString", cmd) && set_string(key, L"DisplayIcon", I.exe) &&
         set_string(key, L"Publisher", L"MrTangLuyao") &&
         RegSetValueExW(key, L"NoModify", 0, REG_DWORD, (BYTE *)&one, sizeof one) == ERROR_SUCCESS &&
         RegSetValueExW(key, L"NoRepair", 0, REG_DWORD, (BYTE *)&one, sizeof one) == ERROR_SUCCESS &&
         set_string(key, L"DisplayName", L"SnipLite");
    RegCloseKey(key);
    if (!ok && disposition == REG_CREATED_NEW_KEY)
        RegDeleteKeyExW(HKEY_CURRENT_USER, SNIPLITE_INSTALL_KEY, KEY_WOW64_64KEY, 0);
    return ok;
}

/* Roll back every file independently. Keep the journal when a scanner or an
 * open file prevents recovery so a retry still knows which originals to keep. */
static bool rollback(const WCHAR *journal, BYTE had, int count, const GUID *previous)
{
    bool ok = true;
    for (int i = count; i-- > 0;) {
        WCHAR path[MAX_PATH], tmp[MAX_PATH], old[MAX_PATH];
        if (!paths(i, path, tmp, old)) {
            ok = false;
            continue;
        }
        if (had & (1u << i)) {
            DWORD attrs = GetFileAttributesW(old);
            if (attrs != INVALID_FILE_ATTRIBUTES)
                ok &= !(attrs & FILE_ATTRIBUTE_DIRECTORY) &&
                      move_retry(old, path, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
            else
                ok &= GetLastError() == ERROR_FILE_NOT_FOUND && exists(path);
        } else {
            ok &= remove_file(path);
        }
    }
    if (ok && previous && !IsEqualGUID(previous, &GUID_NULL)) {
        WCHAR old[39];
        ok = StringFromGUID2(previous, old, COUNTOF(old)) && register_uninstaller(old);
    } else if (ok && previous) {
        WCHAR dir[MAX_PATH];
        LSTATUS result = registered_dir(dir);
        if (result == ERROR_SUCCESS && !lstrcmpiW(dir, I.dir))
            result = RegDeleteKeyExW(HKEY_CURRENT_USER, SNIPLITE_INSTALL_KEY, KEY_WOW64_64KEY, 0);
        ok = result == ERROR_SUCCESS || result == ERROR_FILE_NOT_FOUND;
    }
    return ok && remove_file(journal);
}

static bool recover(const WCHAR *journal)
{
    HANDLE f = CreateFileW(journal, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE)
        return GetLastError() == ERROR_FILE_NOT_FOUND;
    BYTE marker[2 + sizeof(GUID) + 1];
    DWORD got;
    bool read = ReadFile(f, marker, sizeof marker, &got, NULL);
    CloseHandle(f);
    if (!read)
        return false;
    if (got == 2 && marker[0] == 'S' && marker[1] < 4)
        return rollback(journal, marker[1], 2, NULL);
    if (got != 2 + sizeof(GUID) || marker[0] != 'U' || marker[1] >= (1u << COUNTOF(kFiles)))
        return false;
    GUID previous;
    CopyMemory(&previous, marker + 2, sizeof previous);
    return rollback(journal, marker[1], COUNTOF(kFiles), &previous);
}

static bool begin_swap(const WCHAR *journal, BYTE *had, const GUID *previous)
{
    *had = 0;
    for (int i = 0; i < COUNTOF(kFiles); i++) {
        WCHAR path[MAX_PATH], tmp[MAX_PATH], old[MAX_PATH];
        if (!paths(i, path, tmp, old) || !retire_backup(path, old))
            return false;
        DWORD attrs = GetFileAttributesW(path);
        if (attrs != INVALID_FILE_ATTRIBUTES) {
            if (attrs & FILE_ATTRIBUTE_DIRECTORY)
                return false;
            *had |= 1u << i;
        } else if (GetLastError() != ERROR_FILE_NOT_FOUND) {
            return false;
        }
    }
    WCHAR tmp[MAX_PATH];
    if (lstrlenW(journal) + COUNTOF(L".new") > MAX_PATH)
        return false;
    wsprintfW(tmp, L"%s.new", journal);
    HANDLE f = CreateFileW(tmp, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE)
        return false;
    BYTE marker[2 + sizeof(GUID)] = {'U', *had};
    CopyMemory(marker + 2, previous, sizeof *previous);
    DWORD wrote;
    bool ok = WriteFile(f, marker, sizeof marker, &wrote, NULL) && wrote == sizeof marker && FlushFileBuffers(f);
    if (CloseHandle(f) && ok && MoveFileExW(tmp, journal, MOVEFILE_WRITE_THROUGH))
        return true;
    DeleteFileW(tmp);
    return false;
}

static void delete_new(void)
{
    WCHAR path[MAX_PATH], tmp[MAX_PATH], old[MAX_PATH];
    for (int i = 0; i < COUNTOF(kFiles); i++)
        if (paths(i, path, tmp, old))
            DeleteFileW(tmp);
}

typedef struct {
    WCHAR menu[MAX_PATH], path[3][MAX_PATH], selected[UNINSTALL_LNK_MAX];
} InstallLinks;

static bool link_temp(const WCHAR *link, WCHAR *tmp)
{
    if (!*link || lstrlenW(link) + COUNTOF(L".tmp.lnk") > MAX_PATH)
        return false;
    wsprintfW(tmp, L"%s.tmp.lnk", link);
    return true;
}

static void discard_links(const InstallLinks *links)
{
    WCHAR tmp[MAX_PATH];
    for (int i = 0; i < COUNTOF(links->path); i++)
        if (link_temp(links->path[i], tmp))
            remove_file(tmp);
}

static bool prepare_links(InstallLinks *links, int autostart)
{
    if (!special(CSIDL_PROGRAMS, MENU_FOLDER, links->menu) ||
        (!CreateDirectoryW(links->menu, NULL) && GetLastError() != ERROR_ALREADY_EXISTS))
        return false;
    lstrcpynW(links->selected, T(UNINST_TITLE), UNINSTALL_LNK_MAX - 4);
    lstrcatW(links->selected, L".lnk");
    if (!join(links->path[0], links->menu, MENU_APP_LNK) || !join(links->path[1], links->menu, links->selected) ||
        (autostart >= 0 && !special(CSIDL_STARTUP, STARTUP_LNK, links->path[2])))
        return false;
    WCHAR tmp[MAX_PATH];
    WCHAR args[56];
    wsprintfW(args, L"/INSTANCE=%s", I.instance);
    return link_temp(links->path[0], tmp) && make_link(tmp, I.exe, NULL) &&
           link_temp(links->path[1], tmp) && make_link(tmp, I.uninstaller, args) &&
           (autostart <= 0 || (link_temp(links->path[2], tmp) && make_link(tmp, I.exe, NULL)));
}

static bool install_links(const InstallLinks *links, int autostart)
{
    WCHAR tmp[MAX_PATH], link[MAX_PATH], name[UNINSTALL_LNK_MAX];
    for (int i = 0; i < 2 + (autostart > 0); i++)
        if (!link_temp(links->path[i], tmp) || !move_retry(tmp, links->path[i], MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
            return false;
    bool ok = autostart != 0 || remove_file(links->path[2]);
    for (int i = 0; i < LG_COUNT; i++) {
        uninstall_lnk(i, name);
        if (lstrcmpiW(name, links->selected))
            ok &= join(link, links->menu, name) && remove_file(link);
    }
    return ok;
}

static bool install_locked(int autostart, bool ocr)
{
    I.warnings = 0;
    int e = SHCreateDirectoryExW(NULL, I.dir, NULL);
    if (e != ERROR_SUCCESS && e != ERROR_ALREADY_EXISTS && e != ERROR_FILE_EXISTS)
        return false;
    WCHAR journal[MAX_PATH];
    if (!join(journal, I.dir, SETUP_TXN) || !recover(journal))
        return false;
    WCHAR registered[MAX_PATH];
    LSTATUS rc = registered_dir(registered);
    GUID previous = {0}, next;
    if (rc == ERROR_FILE_NOT_FOUND) {
        if (exists(I.uninstaller)) /* A pre-existing foreign file must survive first install. */
            return false;
    } else {
        WCHAR instance[39];
        DWORD bytes = sizeof instance;
        if (rc != ERROR_SUCCESS || lstrcmpiW(registered, I.dir) ||
            RegGetValueW(HKEY_CURRENT_USER, SNIPLITE_INSTALL_KEY, L"Instance", RRF_RT_REG_SZ | RRF_SUBKEY_WOW6464KEY,
                         NULL, instance, &bytes) != ERROR_SUCCESS || lstrlenW(instance) != 38 || instance[0] != L'{' ||
            FAILED(CLSIDFromString(instance, &previous)) || IsEqualGUID(&previous, &GUID_NULL))
            return false;
    }
    if (FAILED(CoCreateGuid(&next)) || !StringFromGUID2(&next, I.instance, COUNTOF(I.instance)))
        return false;
    for (int i = 0; i < COUNTOF(kFiles); i++)
        if (!write_new(i)) { /* e.g. disk full: sniplite keeps running untouched */
            delete_new();
            return false;
        }
    InstallLinks links = {0};
    if (!prepare_links(&links, autostart) || !stop_running()) {
        delete_new();
        discard_links(&links);
        return false;
    }
    BYTE had;
    bool begun = begin_swap(journal, &had, &previous);
    bool committed = begun && swap(2, had) && swap(1, had) && swap(0, had) &&
                     register_uninstaller(I.instance) && remove_file(journal);
    bool recoverable = committed || !begun || rollback(journal, had, COUNTOF(kFiles), &previous);
    delete_new();
    if (!recoverable) {
        discard_links(&links);
        return false;
    }
    if (committed)
        for (int i = 0; i < COUNTOF(kFiles); i++) {
            WCHAR path[MAX_PATH], tmp[MAX_PATH], old[MAX_PATH];
            if (paths(i, path, tmp, old))
                retire_backup(path, old);
        }
    /* DisplayVersion is advisory. Only advertise it after the transaction commits. */
    if (committed) {
        HKEY key;
        if (RegOpenKeyExW(HKEY_CURRENT_USER, SNIPLITE_INSTALL_KEY, 0, KEY_SET_VALUE | KEY_WOW64_64KEY, &key) == ERROR_SUCCESS) {
            set_string(key, L"DisplayVersion", SNIPLITE_VERSION);
            RegCloseKey(key);
        }
    }
    /* The files are committed. A failed shortcut replacement keeps its existing link
     * and must not make a completed upgrade look as though it was rolled back. */
    if (committed && !install_links(&links, autostart))
        I.warnings |= WARN_LINKS;
    discard_links(&links);
    /* Start sniplite again: the new version, or the old one if the swap failed.
     * Break away from a terminal's job (`sniplite update --install`) like the CLI does. */
    if (committed || exists(I.exe)) {
        WCHAR cmd[MAX_PATH + 40];
        wsprintfW(cmd, L"\"%s\" start", I.exe);
        STARTUPINFOW si = {sizeof si};
        PROCESS_INFORMATION pi;
        bool started = CreateProcessW(I.exe, cmd, NULL, NULL, FALSE, CREATE_BREAKAWAY_FROM_JOB, NULL, I.dir, &si, &pi) ||
                       CreateProcessW(I.exe, cmd, NULL, NULL, FALSE, 0, NULL, I.dir, &si, &pi);
        if (started) {
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);
        } else if (committed)
            I.warnings |= WARN_START;
        if (committed && started && ocr) {
            wsprintfW(cmd, L"\"%s\" --settings ocr-install", I.exe);
            if (CreateProcessW(I.exe, cmd, NULL, NULL, FALSE, CREATE_BREAKAWAY_FROM_JOB, NULL, I.dir, &si, &pi) ||
                CreateProcessW(I.exe, cmd, NULL, NULL, FALSE, 0, NULL, I.dir, &si, &pi)) {
                CloseHandle(pi.hThread);
                CloseHandle(pi.hProcess);
            }
        }
    }
    return committed;
}

/* autostart: 1 on, 0 off, -1 leave as it is. ocr: have sniplite download its text
 * recognition module (its preferences open on that page and begin). */
static bool install(int autostart, bool ocr)
{
    HANDLE mutex = install_lock();
    if (!mutex)
        return false;
    bool ok = install_locked(autostart, ocr);
    install_unlock(mutex);
    return ok;
}

static void warn_install(HWND owner)
{
    if (!I.warnings)
        return;
    static const WCHAR *const links[LG_COUNT] = {
        L"SnipLite 已安装，但部分快捷方式无法更新。",
        L"SnipLite 已安裝，但部分捷徑無法更新。",
        L"SnipLite was installed, but some shortcuts could not be updated.",
        L"SnipLite はインストールされましたが、一部のショートカットを更新できませんでした。",
        L"SnipLite를 설치했지만 일부 바로 가기를 업데이트하지 못했습니다.",
        L"SnipLite a été installé, mais certains raccourcis n’ont pas pu être mis à jour.",
        L"SnipLite wurde installiert, aber einige Verknüpfungen konnten nicht aktualisiert werden.",
        L"SnipLite se instaló, pero no se pudieron actualizar algunos accesos directos.",
    };
    static const WCHAR *const start[LG_COUNT] = {
        L"请从安装目录手动启动 SnipLite。",
        L"請從安裝目錄手動啟動 SnipLite。",
        L"Start SnipLite manually from the installation folder.",
        L"インストール先のフォルダーから SnipLite を手動で起動してください。",
        L"설치 폴더에서 SnipLite를 직접 실행하세요.",
        L"Lancez SnipLite manuellement depuis le dossier d’installation.",
        L"Starten Sie SnipLite manuell aus dem Installationsordner.",
        L"Inicia SnipLite manualmente desde la carpeta de instalación.",
    };
    int lang = lang_choice();
    if (lang == LG_AUTO)
        lang = lang_system();
    if ((unsigned)lang >= LG_COUNT)
        lang = LG_EN;
    bool link_issue = (I.warnings & WARN_LINKS) != 0, start_issue = (I.warnings & WARN_START) != 0;
    WCHAR message[256];
    int length = wsprintfW(message, L"%s%s%s", link_issue ? links[lang] : L"",
                           link_issue && start_issue ? L"\r\n" : L"", start_issue ? start[lang] : L"");
    if (owner) {
        MessageBoxW(owner, message, T(S_CAPTION), MB_OK | MB_ICONWARNING);
        return;
    }
    HANDLE err = GetStdHandle(STD_ERROR_HANDLE);
    if (!err || err == INVALID_HANDLE_VALUE)
        return;
    DWORD mode, written;
    if (GetConsoleMode(err, &mode)) {
        WriteConsoleW(err, message, length, &written, NULL);
        WriteConsoleW(err, L"\r\n", 2, &written, NULL);
    } else {
        char utf8[768];
        int n = WideCharToMultiByte(CP_UTF8, 0, message, length, utf8, sizeof utf8, NULL, NULL);
        if (n > 0) {
            WriteFile(err, utf8, n, &written, NULL);
            WriteFile(err, "\r\n", 2, &written, NULL);
        }
    }
}

static void show_path(HWND h)
{
    WCHAR t[MAX_PATH + 64];
    wsprintfW(t, T(S_PATH), I.dir);
    SetDlgItemTextW(h, IDC_S_PATH, t);
}

static INT_PTR CALLBACK dlg_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    (void)lp;
    switch (m) {
    case WM_INITDIALOG: {
        HINSTANCE inst = GetModuleHandleW(NULL);
        SendMessageW(h, WM_SETICON, ICON_BIG,
                     (LPARAM)LoadImageW(inst, MAKEINTRESOURCEW(IDI_APP), IMAGE_ICON, GetSystemMetrics(SM_CXICON),
                                        GetSystemMetrics(SM_CYICON), 0));
        SendMessageW(h, WM_SETICON, ICON_SMALL,
                     (LPARAM)LoadImageW(inst, MAKEINTRESOURCEW(IDI_APP), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON),
                                        GetSystemMetrics(SM_CYSMICON), 0));
        LOGFONTW lf;
        GetObjectW((HFONT)SendMessageW(h, WM_GETFONT, 0, 0), sizeof lf, &lf);
        lf.lfWeight = FW_SEMIBOLD;
        lf.lfHeight = lf.lfHeight * 4 / 3;
        I.title_font = CreateFontIndirectW(&lf);
        SendDlgItemMessageW(h, IDC_S_TITLE, WM_SETFONT, (WPARAM)I.title_font, TRUE);
        SetDlgItemTextW(h, IDC_S_TITLE, L"sniplite " SNIPLITE_VERSION);
        SetWindowTextW(h, T(S_CAPTION));
        SetDlgItemTextW(h, IDC_S_SUB, T(S_SUB));
        SetDlgItemTextW(h, IDC_S_AUTOSTART, T(S_AUTOSTART));
        SetDlgItemTextW(h, IDC_S_OCR, T(S_OCR));
        SetDlgItemTextW(h, IDC_S_BROWSE, T(S_BROWSE));
        SetDlgItemTextW(h, IDOK, T(S_INSTALL));
        SetDlgItemTextW(h, IDCANCEL, T(S_CANCEL));
        show_path(h);
        /* first install: on by default, and the folder can be chosen; reinstall/upgrade:
         * the current choice, where it is */
        CheckDlgButton(h, IDC_S_AUTOSTART, !exists(I.exe) || autostart_on() ? BST_CHECKED : BST_UNCHECKED);
        if (exists(I.exe))
            ShowWindow(GetDlgItem(h, IDC_S_BROWSE), SW_HIDE);
        SetForegroundWindow(h);
        return TRUE;
    }
    case WM_COMMAND:
        if (LOWORD(wp) == IDOK) {
            if (I.done) {
                EndDialog(h, 0);
                return TRUE;
            }
            EnableWindow(GetDlgItem(h, IDOK), FALSE);
            EnableWindow(GetDlgItem(h, IDCANCEL), FALSE);
            EnableWindow(GetDlgItem(h, IDC_S_BROWSE), FALSE);
            HCURSOR old = SetCursor(LoadCursorW(NULL, IDC_WAIT));
            bool ok = install(IsDlgButtonChecked(h, IDC_S_AUTOSTART) == BST_CHECKED, IsDlgButtonChecked(h, IDC_S_OCR) == BST_CHECKED);
            SetCursor(old);
            if (ok) {
                I.done = true;
                WCHAR ini[MAX_PATH]; /* own settings may use other keys */
                bool own = join(ini, I.dir, L"sniplite.ini");
                if (own) {
                    ini_resolve(ini, COUNTOF(ini));
                    own = exists(ini);
                }
                SetDlgItemTextW(h, IDC_S_PATH, own ? T(S_DONE_OWN) : T(S_DONE));
                ShowWindow(GetDlgItem(h, IDC_S_AUTOSTART), SW_HIDE);
                ShowWindow(GetDlgItem(h, IDC_S_OCR), SW_HIDE);
                ShowWindow(GetDlgItem(h, IDC_S_BROWSE), SW_HIDE);
                ShowWindow(GetDlgItem(h, IDCANCEL), SW_HIDE);
                SetDlgItemTextW(h, IDOK, T(S_FINISH));
                EnableWindow(GetDlgItem(h, IDOK), TRUE);
                SetFocus(GetDlgItem(h, IDOK));
                warn_install(h);
            } else {
                MessageBoxW(h, T(S_FAILED), T(S_CAPTION), MB_OK | MB_ICONERROR);
                EnableWindow(GetDlgItem(h, IDOK), TRUE);
                EnableWindow(GetDlgItem(h, IDCANCEL), TRUE);
                EnableWindow(GetDlgItem(h, IDC_S_BROWSE), TRUE);
                SendMessageW(h, WM_NEXTDLGCTL, (WPARAM)GetDlgItem(h, IDOK), TRUE);
            }
            return TRUE;
        }
        if (LOWORD(wp) == IDCANCEL) {
            EndDialog(h, I.done ? 0 : 1);
            return TRUE;
        }
        if (LOWORD(wp) == IDC_S_BROWSE && browse(h)) {
            show_path(h);
            return TRUE;
        }
        break;
    case WM_CLOSE:
        EndDialog(h, I.done ? 0 : 1);
        return TRUE;
    }
    return FALSE;
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE prev, PWSTR cmdline, int show)
{
    (void)prev;
    (void)cmdline;
    (void)show;
    int argc;
    WCHAR **argv = cmdline_split(GetCommandLineW(), &argc);
    bool silent = false, update = false;
    const WCHAR *given = NULL;
    for (int i = 1; i < argc; i++) {
        if (arg_eq(argv[i], L"/S") || arg_eq(argv[i], L"-S"))
            silent = true;
        else if (arg_eq(argv[i], L"/update") || arg_eq(argv[i], L"--update"))
            update = true;
        else if ((argv[i][0] == L'/' || argv[i][0] == L'-') && (argv[i][1] | 32) == L'd' && argv[i][2] == L'=')
            given = argv[i] + 3;
    }
    CoInitializeEx(NULL, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    WCHAR dir[MAX_PATH], ini[MAX_PATH];
    if (given) { /* a folder that cannot be one is an error, not a reason to install somewhere else */
        if (!set_dir(given))
            return 1;
    } else if ((registered_dir(dir) != ERROR_SUCCESS && !installed_dir(dir)) || !set_dir(dir)) {
        if (!ExpandEnvironmentStringsW(INSTALL_DIR, dir, MAX_PATH) || dir[0] == L'%' || !set_dir(dir))
            return 1;
    }
    if (join(ini, I.dir, L"sniplite.ini"))
        ini_resolve(ini, COUNTOF(ini));
    else
        ini[0] = 0;
    lang_init(ini);
    if (silent || update) {
        bool ok = install(update || exists(I.exe) ? -1 : 1, false);
        if (ok)
            warn_install(NULL);
        return ok ? 0 : 1;
    }
    return (int)lang_dialog_box(inst, IDD_SETUP, NULL, dlg_proc);
}
