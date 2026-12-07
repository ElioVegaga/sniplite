/* Shared by the native installer and the installed application. */
#pragma once
#include "lang.h"

#define UNINSTALL_EXE L"sniplite-uninstall.exe"
#define SNIPLITE_INSTALL_KEY L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\SnipLite"

#define INSTALL_DIR L"%LOCALAPPDATA%\\Programs\\sniplite" /* unless another folder is chosen */
#define MENU_FOLDER L"sniplite"                  /* under the user's Start menu Programs */
#define MENU_APP_LNK L"sniplite.lnk"
#define STARTUP_LNK L"sniplite.lnk"              /* under the user's Startup folder (same as the preferences) */
#define SETUP_TXN L"sniplite.setup-txn"

#ifndef INSTALL_MUTEX
#define INSTALL_MUTEX L"Local\\sniplite.install-files"
#endif
static inline HANDLE install_lock(void)
{
    HANDLE mutex = CreateMutexW(NULL, FALSE, INSTALL_MUTEX);
    if (mutex) {
        DWORD wait = WaitForSingleObject(mutex, 30000);
        if (wait == WAIT_OBJECT_0 || wait == WAIT_ABANDONED)
            return mutex;
        CloseHandle(mutex);
    }
    return NULL;
}

static inline void install_unlock(HANDLE mutex)
{
    ReleaseMutex(mutex);
    CloseHandle(mutex);
}

/* Original and numbered installer backups. Other .old files belong to the user. */
static inline bool old_install_image(const WCHAR *name)
{
    const WCHAR *const owned[] = {L"sniplite.exe", L"sniplite.com", UNINSTALL_EXE};
    const WCHAR *suffix = NULL;
    for (int i = 0; i < COUNTOF(owned); ++i) {
        WCHAR prefix[COUNTOF(UNINSTALL_EXE)];
        int len = lstrlenW(owned[i]);
        lstrcpynW(prefix, name, len + 1);
        if (!lstrcmpiW(prefix, owned[i])) {
            suffix = name + len;
            break;
        }
    }
    if (!suffix)
        return false;
    if (*suffix++ != L'.')
        return false;
    const WCHAR *digits = suffix;
    while (*suffix >= L'0' && *suffix <= L'9')
        suffix++;
    return (suffix == digits || *suffix++ == L'.') && !lstrcmpiW(suffix, L"old");
}

/* The uninstaller's shortcut in MENU_FOLDER is named in the installer's language
 * ("Uninstall sniplite.lnk", "卸载 sniplite.lnk"). The installer writes the one of its
 * language and removes the others; the uninstaller removes them all. */
#define UNINSTALL_LNK_MAX 64
static inline void uninstall_lnk(int lang, WCHAR *out)
{
    lstrcpynW(out, lang_text(lang, S_UNINST_TITLE), UNINSTALL_LNK_MAX - 4);
    lstrcatW(out, L".lnk");
}

int uninstall_main(bool silent); /* `sniplite.exe --uninstall [/S]` */
int uninstall_prepare(const WCHAR *caller);
