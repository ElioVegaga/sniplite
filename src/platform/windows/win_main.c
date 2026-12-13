/*
 * win_main.c
 *
 * Windows daemon entrypoint, global hotkeys, and Win32 message loop.
 */

#define COBJMACROS
#include "win_platform.h"
#include "win_cli.h"
#include <dwmapi.h>
#include <shellapi.h>
#include <shlobj.h>
#include <stdio.h>
#include <string.h>

#define WM_TRAY_ICON (WM_APP + 10)
#define WM_OPEN_PREFERENCES (WM_APP + 11)
#define TIMER_UPDATE 34
#define TIMER_HOTKEY_RETRY 35
#define TIMER_HOTKEY_RESUME 36

static win_context_t g_win_ctx;
static NOTIFYICONDATAW g_tray;
static snip_hotkey_t g_registered[SNIP_HOTKEY_COUNT];
static bool g_tray_visible;
static bool g_autostart;
static bool g_pin_top;
static HWINEVENTHOOK g_foreground_hook, g_size_hook;
static HWND g_watched;
static bool g_yielding, g_blocked, g_fullscreen;
static bool g_hotkeys_disabled;
static unsigned g_retry;

uint32_t win_system_language(void) {
    LANGID id = GetUserDefaultUILanguage();
    switch (PRIMARYLANGID(id)) {
        case LANG_CHINESE:
            return id == 0x0404 || id == 0x0c04 || id == 0x1404 || id == 0x7c04 ? 3 : 2;
        case LANG_JAPANESE: return 4;
        case LANG_KOREAN: return 5;
        case LANG_FRENCH: return 6;
        case LANG_GERMAN: return 7;
        case LANG_SPANISH: return 8;
        default: return 1;
    }
}

/* Update the effective language and system theme without changing the saved selection. */
void win_refresh_appearance(void) {
    DWORD light = 1, size = sizeof(light);
    RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                 L"AppsUseLightTheme", RRF_RT_REG_DWORD, NULL, &light, &size);
    snip_core_set_system(win_system_language(), light == 0);
}

/* Release obsolete registrations first so swapping two keys never loses one. */
static bool sync_hotkeys(bool suspend) {
    suspend = suspend || g_hotkeys_disabled;
    snip_hotkey_t wanted[SNIP_HOTKEY_COUNT] = {0};
    HWND hwnd = g_win_ctx.daemon_hwnd;
    if (g_retry) {
        KillTimer(hwnd, TIMER_HOTKEY_RETRY);
        g_retry = 0;
    }
    for (int i = 0; i < SNIP_HOTKEY_COUNT; i++) {
        if (!suspend) wanted[i] = snip_core_hotkey(i);
        if (g_registered[i].key &&
            (wanted[i].key != g_registered[i].key || wanted[i].modifiers != g_registered[i].modifiers)) {
            UnregisterHotKey(hwnd, i + 1);
            g_registered[i].key = 0;
        }
    }
    if (suspend) return false;
    bool busy = false;
    uint32_t failures = 0;
    for (int i = 0; i < SNIP_HOTKEY_COUNT; i++) {
        if (!wanted[i].key || g_registered[i].key) continue;
        UINT mods = MOD_NOREPEAT;
        if (wanted[i].modifiers & SNIP_MOD_CTRL) mods |= MOD_CONTROL;
        if (wanted[i].modifiers & SNIP_MOD_ALT) mods |= MOD_ALT;
        if (wanted[i].modifiers & SNIP_MOD_SHIFT) mods |= MOD_SHIFT;
        if (wanted[i].modifiers & SNIP_MOD_SUPER) mods |= MOD_WIN;
        if (RegisterHotKey(hwnd, i + 1, mods, wanted[i].key)) g_registered[i] = wanted[i];
        else {
            if (GetLastError() == ERROR_HOTKEY_ALREADY_REGISTERED) busy = true;
            failures |= 1u << i;
        }
    }
    snip_core_hotkey_errors(failures);
    return busy;
}

/* The previous app may release its shortcut just after losing focus. Only
 * retry a conflict on resume, reading the current bindings each time. */
static void sync_foreground_hotkeys(void) {
    static const UINT delays[] = {80, 200, 500, 1000};
    unsigned step = g_retry;
    if (sync_hotkeys(g_yielding || snip_core_is_capturing()) && step < ARRAYSIZE(delays) &&
        SetTimer(g_win_ctx.daemon_hwnd, TIMER_HOTKEY_RETRY, delays[step], NULL))
        g_retry = step + 1;
}

/* Match the visible client area, not the frame of a maximized desktop app. */
static bool fills_display(HWND window) {
    DWORD pid = 0, shell = 0;
    if (!window || !GetWindowThreadProcessId(window, &pid) || pid == GetCurrentProcessId()) return false;
    GetWindowThreadProcessId(GetShellWindow(), &shell);
    if (pid == shell || IsZoomed(window) || IsIconic(window) ||
        (GetWindowLongW(window, GWL_EXSTYLE) & WS_EX_TOOLWINDOW)) return false;
    RECT r;
    MONITORINFO info = { .cbSize = sizeof(info) };
    if (!GetClientRect(window, &r) ||
        !GetMonitorInfoW(MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST), &info)) return false;
    MapWindowPoints(window, NULL, (POINT *)&r, 2);
    return r.left <= info.rcMonitor.left && r.top <= info.rcMonitor.top &&
           r.right >= info.rcMonitor.right && r.bottom >= info.rcMonitor.bottom;
}

WCHAR *win_process_name(DWORD pid, WCHAR path[MAX_PATH]) {
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!process) return NULL;
    DWORD n = MAX_PATH;
    bool ok = QueryFullProcessImageNameW(process, 0, path, &n);
    CloseHandle(process);
    if (!ok) return NULL;
    WCHAR *slash = wcsrchr(path, L'\\');
    return slash ? slash + 1 : path;
}

/* The 1.x list contains executable names separated by vertical bars. Only
 * query a process on focus changes, never on each resize or capture. */
static bool app_listed(DWORD pid) {
    const char *apps = snip_core_block_apps();
    WCHAR list[1024], path[MAX_PATH];
    if (!*apps || !MultiByteToWideChar(CP_UTF8, 0, apps, -1, list, ARRAYSIZE(list))) return false;
    const WCHAR *name = win_process_name(pid, path);
    if (!name) return false;
    for (const WCHAR *p = list, *end; *p; p = *end ? end + 1 : end) {
        while (*p == L' ' || *p == L'\t') p++;
        for (end = p; *end && *end != L'|'; end++) {}
        int len = (int)(end - p);
        while (len && (p[len - 1] == L' ' || p[len - 1] == L'\t')) len--;
        if (len && CompareStringOrdinal(p, len, name, -1, TRUE) == CSTR_EQUAL) return true;
    }
    return false;
}

static void update_foreground(HWND activated);

/* An activation can arrive before GetForegroundWindow reflects it. */
static void CALLBACK on_foreground(HWINEVENTHOOK hook, DWORD event, HWND hwnd, LONG object,
                                   LONG child, DWORD thread, DWORD time) {
    (void)thread;
    (void)time;
    if (hook == g_foreground_hook) {
        update_foreground(IsWindow(hwnd) ? hwnd : NULL);
    } else if (hook == g_size_hook && event == EVENT_OBJECT_LOCATIONCHANGE &&
               hwnd == g_watched && object == OBJID_WINDOW && child == CHILDID_SELF) update_foreground(NULL);
}

static void update_foreground(HWND activated) {
    HWND next = activated ? activated : (g_foreground_hook ? GetForegroundWindow() : NULL);
    if (activated || next != g_watched) {
        if (g_size_hook) UnhookWinEvent(g_size_hook);
        g_size_hook = NULL;
        g_watched = next;
        DWORD pid = 0;
        DWORD tid = next ? GetWindowThreadProcessId(next, &pid) : 0;
        bool external = tid && pid != GetCurrentProcessId();
        g_blocked = external && app_listed(pid);
        if (external && !g_blocked && g_fullscreen) {
            g_size_hook = SetWinEventHook(EVENT_OBJECT_LOCATIONCHANGE, EVENT_OBJECT_LOCATIONCHANGE,
                                          NULL, on_foreground, pid, tid, WINEVENT_OUTOFCONTEXT);
        }
    }
    bool suspend = g_blocked || (g_fullscreen && fills_display(next));
    if (g_yielding != suspend) {
        g_yielding = suspend;
        /* A popup can take focus without an activation event. Check only
         * while yielding, when no hotkey can wake us to resume capture. */
        if (suspend) SetTimer(g_win_ctx.daemon_hwnd, TIMER_HOTKEY_RESUME, 250, NULL);
        else KillTimer(g_win_ctx.daemon_hwnd, TIMER_HOTKEY_RESUME);
        sync_foreground_hotkeys();
    }
}

static void watch_foreground(bool fullscreen) {
    g_fullscreen = fullscreen;
    bool enabled = fullscreen || *snip_core_block_apps();
    if (enabled && !g_foreground_hook) {
        g_foreground_hook = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND,
                                           NULL, on_foreground, 0, 0, WINEVENT_OUTOFCONTEXT);
    } else if (!enabled && g_foreground_hook) {
        UnhookWinEvent(g_foreground_hook);
        g_foreground_hook = NULL;
    }
    update_foreground(g_foreground_hook ? GetForegroundWindow() : NULL);
}

/* Never consume a local editor shortcut as a global command during capture. */
void win_remember_app(void);
bool win_pin_capture_begin(void *ctx, snip_display_list_t *list);
void win_pin_edit_end(void);
static bool capture_begin(void *ctx, snip_display_list_t *displays) {
    win_long_cancel();
    win_remember_app();
    if (!win_pin_capture_begin(ctx, displays)) return false;
    sync_hotkeys(true);
    return true;
}

static void capture_end(void *ctx) {
    /* The session is idle. Queue the next hotkey before returning focus to
     * another app, even if releasing a large desktop takes another frame. */
    sync_hotkeys(g_yielding);
    win_capture_end(ctx);
    win_pin_edit_end();
}

/* 1.x created a Startup shortcut. Honor it on upgrades, and never delete
 * a shortcut or a Run value belonging to another copy of sniplite. */
static bool startup_link(WCHAR *file) {
    if (FAILED(SHGetFolderPathW(NULL, CSIDL_STARTUP, NULL, SHGFP_TYPE_CURRENT, file)) ||
        (size_t)lstrlenW(file) + ARRAYSIZE(L"\\sniplite.lnk") > MAX_PATH) return false;
    lstrcatW(file, L"\\sniplite.lnk");
    return true;
}

static bool startup_launch(void) {
    STARTUPINFOW si;
    WCHAR file[MAX_PATH];
    GetStartupInfoW(&si);
    return (si.dwFlags & STARTF_TITLEISLINKNAME) && si.lpTitle && startup_link(file) &&
           !lstrcmpiW(file, si.lpTitle);
}

static bool our_shortcut(const WCHAR *file, const WCHAR *app) {
    if (GetFileAttributesW(file) == INVALID_FILE_ATTRIBUTES) return false;
    HRESULT hr = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    IShellLinkW *link;
    IPersistFile *persist;
    WCHAR target[MAX_PATH] = {0};
    if (SUCCEEDED(CoCreateInstance(&CLSID_ShellLink, NULL, CLSCTX_INPROC_SERVER,
                                   &IID_IShellLinkW, (void **)&link))) {
        if (SUCCEEDED(IShellLinkW_QueryInterface(link, &IID_IPersistFile, (void **)&persist))) {
            if (SUCCEEDED(IPersistFile_Load(persist, file, STGM_READ)))
                IShellLinkW_GetPath(link, target, MAX_PATH, NULL, SLGP_RAWPATH);
            IPersistFile_Release(persist);
        }
        IShellLinkW_Release(link);
    }
    if (SUCCEEDED(hr)) CoUninitialize();
    return !lstrcmpiW(target, app);
}

/* A negative request only queries the OS, including a pre-release Run entry. */
static bool autostart(int request) {
    const WCHAR *path = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
    const WCHAR *keys[] = {L"sniplite", L"sniplite-next"};
    WCHAR link[MAX_PATH], command[MAX_PATH + 20] = L"\"", actual[MAX_PATH + 20];
    DWORD n = GetModuleFileNameW(NULL, command + 1, MAX_PATH);
    if (!n || n >= MAX_PATH) return false;
    bool enabled = startup_link(link) && our_shortcut(link, command + 1);
    lstrcpyW(command + 1 + n, L"\" --login");
    if (enabled && !request && !DeleteFileW(link)) return false;
    bool free_key = false;
    for (size_t i = 0; i < ARRAYSIZE(keys); ++i) {
        DWORD size = sizeof(actual);
        LONG status = RegGetValueW(HKEY_CURRENT_USER, path, keys[i], RRF_RT_REG_SZ, NULL, actual, &size);
        if (!i) free_key = status == ERROR_FILE_NOT_FOUND;
        if (status != ERROR_SUCCESS || lstrcmpiW(actual, command)) continue;
        enabled = true;
        if (!request && RegDeleteKeyValueW(HKEY_CURRENT_USER, path, keys[i]) != ERROR_SUCCESS) return false;
    }
    if (request < 0) return enabled;
    if (!request || enabled) return true;
    return free_key && RegSetKeyValueW(HKEY_CURRENT_USER, path, keys[0], REG_SZ,
                        command, (lstrlenW(command) + 1) * sizeof(WCHAR)) == ERROR_SUCCESS;
}


void win_pin_set_top(win_context_t *win, bool top);
bool win_pin_hotkey(win_context_t *win, snip_hotkey_t key);
void win_apply_preferences(void) {
    snip_settings_t prefs = snip_core_settings();
    static bool scheduled;
    if (snip_update_auto() != scheduled) {
        scheduled = !scheduled;
        if (scheduled) SetTimer(g_win_ctx.daemon_hwnd, TIMER_UPDATE, 15000, NULL);
        else KillTimer(g_win_ctx.daemon_hwnd, TIMER_UPDATE);
    }
    win_capture_set_fast(!prefs.capture_gdi);
    if (prefs.show_tray != g_tray_visible) {
        if (Shell_NotifyIconW(prefs.show_tray ? NIM_ADD : NIM_DELETE, &g_tray)) g_tray_visible = prefs.show_tray;
    }
    if (prefs.autostart != g_autostart) {
        if (autostart(prefs.autostart)) g_autostart = prefs.autostart;
        else snip_core_set_autostart(g_autostart);
    }
    if (prefs.pin_top != g_pin_top) {
        g_pin_top = prefs.pin_top;
        win_pin_set_top(&g_win_ctx, g_pin_top);
    }
    watch_foreground(prefs.yield_fullscreen);
    sync_hotkeys(g_yielding);
}

/* Return monotonic clock timestamp in milliseconds via QueryPerformanceCounter. */
static double win_now_ms(void *ctx) {
    win_context_t *win = (win_context_t *)ctx;
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    return ((double)now.QuadPart * 1000.0) / (double)win->qpc_freq.QuadPart;
}

/* Exit the Win32 message loop cleanly. */
static void win_request_quit(void *ctx) {
    (void)ctx;
    PostQuitMessage(0);
}

/* DWM excludes the invisible resize border. Limit a partially hidden window
 * to the visible desktop before passing physical pixels to the core. */
static bool win_quick_save(bool window_only) {
    RECT box;
    if (window_only) {
        HWND active = GetForegroundWindow();
        if (!active || active == GetShellWindow() || active == GetDesktopWindow() || IsIconic(active)) return false;
        if (FAILED(DwmGetWindowAttribute(active, DWMWA_EXTENDED_FRAME_BOUNDS, &box, sizeof(box))) &&
            !GetWindowRect(active, &box)) return false;
        RECT desktop = {GetSystemMetrics(SM_XVIRTUALSCREEN), GetSystemMetrics(SM_YVIRTUALSCREEN)};
        desktop.right = desktop.left + GetSystemMetrics(SM_CXVIRTUALSCREEN);
        desktop.bottom = desktop.top + GetSystemMetrics(SM_CYVIRTUALSCREEN);
        if (!IntersectRect(&box, &box, &desktop)) return false;
    } else {
        POINT pt;
        MONITORINFO info = { .cbSize = sizeof(info) };
        if (!GetCursorPos(&pt) || !GetMonitorInfoW(MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST), &info)) return false;
        box = info.rcMonitor;
    }
    return snip_core_quick_save_area((snip_rect_t){box.left, box.top, box.right, box.bottom});
}

enum {
    TM_CAPTURE = 1, TM_PREFS, TM_QUIT, TM_PICKER, TM_PIN, TM_TOGGLE, TM_RECORD,
    TM_PAUSE, TM_STOP, TM_CLOSE_PINS, TM_GIF, TM_KEYS, TM_DISABLE
};

#define TIMER_MENU_CAPTURE 1
#define TIMER_TOOLTIP 2

static void win_tooltip_timer(void *ctx, uint32_t delay_ms) {
    HWND hwnd = ((win_context_t *)ctx)->daemon_hwnd;
    if (delay_ms) SetTimer(hwnd, TIMER_TOOLTIP, delay_ms, NULL);
    else KillTimer(hwnd, TIMER_TOOLTIP);
}

static void tray_item(HMENU menu, UINT id, const wchar_t *title, int slot, bool enabled) {
    wchar_t label[128];
    char binding[32];
    if (slot >= 0 && !g_hotkeys_disabled) {
        snip_core_hotkey_label((uint32_t)slot, binding);
        if (binding[0]) {
            lstrcpynW(label, title, 96);
            int n = lstrlenW(label);
            label[n++] = '\t';
            if (MultiByteToWideChar(CP_UTF8, 0, binding, -1, label + n, 32)) title = label;
        }
    }
    AppendMenuW(menu, MF_STRING | (enabled ? 0 : MF_GRAYED), id, title);
}

static void tray_menu(HWND hwnd) {
    POINT pt;
    if (!GetCursorPos(&pt)) return;
    HMENU menu = CreatePopupMenu();
    if (!menu) return;
    win_label_t text;
    int rec = win_record_state();
    tray_item(menu, TM_CAPTURE, win_label(text, "Capture"), SNIP_HOTKEY_CAPTURE, true);
    tray_item(menu, TM_PIN, win_label(text, "Pin Clipboard"), SNIP_HOTKEY_PIN, true);
    tray_item(menu, TM_PICKER, win_label(text, "Color Picker"), SNIP_HOTKEY_PICKER, true);
    tray_item(menu, TM_GIF, win_label(text, "Record GIF"), -1, !rec);
    tray_item(menu, TM_RECORD, win_label(text, "Record Screen"), SNIP_HOTKEY_RECORD, !rec);
    if (rec > 0) {
        AppendMenuW(menu, MF_STRING, TM_PAUSE, win_label(text, rec == 2 ? "Resume Recording" : "Pause Recording"));
        AppendMenuW(menu, MF_STRING, TM_STOP, win_label(text, "Stop Recording"));
    }
    HMENU pins = g_win_ctx.pin_count ? CreatePopupMenu() : NULL;
    if (pins) {
        const char *toggle = g_win_ctx.pins_hidden ? "Show All Pins" : "Hide All Pins";
        tray_item(pins, TM_TOGGLE, win_label(text, toggle), SNIP_HOTKEY_TOGGLE, true);
        AppendMenuW(pins, MF_STRING, TM_CLOSE_PINS, win_label(text, "Close All Pins"));
        if (!AppendMenuW(menu, MF_POPUP, (UINT_PTR)pins, win_label(text, "Pins"))) DestroyMenu(pins);
    }
    AppendMenuW(menu, MF_SEPARATOR, 0, NULL);
    AppendMenuW(menu, MF_STRING, TM_PREFS, win_label(text, "Preferences"));
    AppendMenuW(menu, MF_STRING, TM_KEYS, win_label(text, "Keyboard Shortcuts"));
    AppendMenuW(menu, MF_STRING | (g_hotkeys_disabled ? MF_CHECKED : 0), TM_DISABLE, win_label(text, "Disable Hotkeys"));
    AppendMenuW(menu, MF_SEPARATOR, 0, NULL);
    AppendMenuW(menu, MF_STRING, TM_QUIT, win_label(text, "Quit"));
    SetMenuDefaultItem(menu, TM_CAPTURE, FALSE);
    SetForegroundWindow(hwnd);
    UINT align = GetSystemMetrics(SM_MENUDROPALIGNMENT) ? TPM_RIGHTALIGN : TPM_LEFTALIGN;
    int cmd = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY | TPM_RIGHTBUTTON | TPM_BOTTOMALIGN | align,
                             pt.x, pt.y, 0, hwnd, NULL);
    PostMessageW(hwnd, WM_NULL, 0, 0);
    DestroyMenu(menu);
    switch (cmd) {
        case TM_CAPTURE: SetTimer(hwnd, TIMER_MENU_CAPTURE, 200, NULL); break;
        case TM_PIN: if (!win_pin_clipboard(&g_win_ctx)) MessageBeep(MB_ICONWARNING); break;
        case TM_PICKER: snip_core_on_action(SNIP_ACTION_COLOR_PICK); break;
        case TM_GIF: if (!win_record_state()) snip_core_capture_gif(); break;
        case TM_RECORD: if (!win_record_state()) snip_core_on_hotkey(SNIP_HOTKEY_RECORD); break;
        case TM_PAUSE:
        case TM_STOP:
            if (rec == win_record_state()) win_record_command(cmd == TM_STOP);
            break;
        case TM_TOGGLE: snip_core_on_action(SNIP_ACTION_TOGGLE_PINS); break;
        case TM_CLOSE_PINS:
            for (int i = g_win_ctx.pin_count - 1; i >= 0; --i) DestroyWindow(g_win_ctx.pin_windows[i]);
            break;
        case TM_KEYS:
        case TM_PREFS:
            if (cmd == TM_KEYS) snip_core_prefs_set_page(6);
            snip_core_on_action(SNIP_ACTION_OPEN_SETTINGS);
            break;
        case TM_DISABLE:
            g_hotkeys_disabled = !g_hotkeys_disabled;
            sync_hotkeys(g_yielding || snip_core_is_capturing());
            break;
        case TM_QUIT: snip_core_on_action(SNIP_ACTION_QUIT); break;
    }
}

/* Hidden daemon window receiving global hotkeys and tray commands. */
static LRESULT CALLBACK daemon_wnd_proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
    if (msg == WM_UPDATE_READY) {
        win_update_finish(&g_win_ctx);
        return 0;
    }
    if (msg == WM_TIMER && wparam == TIMER_HOTKEY_RESUME) {
        if (g_yielding && GetForegroundWindow() != g_watched) update_foreground(NULL);
        return 0;
    }
    if (msg == WM_TIMER && wparam == TIMER_HOTKEY_RETRY) {
        if (g_retry) update_foreground(NULL);
        if (g_retry) sync_foreground_hotkeys();
        return 0;
    }
    if (msg == WM_TIMER && wparam == TIMER_UPDATE) {
        if (snip_update_auto()) {
            SetTimer(hwnd, TIMER_UPDATE, 86400000, NULL);
            win_update_start(&g_win_ctx, false);
        }
        return 0;
    }
    if (msg == WM_TIMER && wparam == TIMER_TOOLTIP) {
        KillTimer(hwnd, TIMER_TOOLTIP);
        snip_core_show_tooltip();
        return 0;
    }
    if (msg == WM_COPYDATA) return win_cli_receive(&g_win_ctx,(const COPYDATASTRUCT *)lparam);
    if (msg == WM_CLI_RESULT) return win_cli_result((DWORD)wparam);
    if (msg == WM_CLOSE) {
        if (!g_win_ctx.pin_count && !g_win_ctx.ocr_job && !g_win_ctx.ocr_downloading &&
            !IsWindowVisible(g_win_ctx.prefs_hwnd) && !snip_core_is_capturing() && !win_record_state() && !win_long_active())
            PostQuitMessage(0);
        return 0;
    }
    if (msg == WM_OCR_INSTALLED) {
        win_ocr_refresh(&g_win_ctx);
        return 0;
    }
    if (msg == WM_OCR_READY) {
        win_ocr_complete(&g_win_ctx);
        return 0;
    }
    if ((msg == WM_TIMER && wparam == TIMER_MENU_CAPTURE) || (msg == WM_TRAY_ICON && lparam == WM_LBUTTONUP)) {
        KillTimer(hwnd, TIMER_MENU_CAPTURE);
        if (!snip_core_is_capturing()) snip_core_on_action(SNIP_ACTION_CAPTURE);
        return 0;
    }
    if (msg == WM_OPEN_PREFERENCES) {
        snip_core_on_action(SNIP_ACTION_OPEN_SETTINGS);
        return 0;
    }
    if (msg == WM_HOTKEY) {
        if (wparam < 1 || wparam > SNIP_HOTKEY_COUNT || snip_core_is_capturing()) return 0;
        if (g_foreground_hook) update_foreground(NULL);
        if (g_yielding) return 0;
        uint32_t slot = (uint32_t)wparam - 1;
        if (!g_registered[slot].key || win_pin_hotkey(&g_win_ctx, g_registered[slot])) return 0;
        if (slot != SNIP_HOTKEY_RECORD || !win_record_state()) snip_core_on_hotkey(slot);
        if (slot == SNIP_HOTKEY_OCR || slot == SNIP_HOTKEY_OCR_COPY) win_ocr_prepare(&g_win_ctx);
        if (slot == SNIP_HOTKEY_PIN) win_pin_clipboard(&g_win_ctx);
        else if (slot == SNIP_HOTKEY_QUICK || slot == SNIP_HOTKEY_WINDOW) win_quick_save(slot == SNIP_HOTKEY_WINDOW);
        return 0;
    }
    if (msg == WM_TRAY_ICON && lparam == WM_RBUTTONUP) {
        tray_menu(hwnd);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wparam, lparam);
}

/* Populate the platform vtable, register hotkeys, and enter the message loop. */
int WINAPI WinMain(HINSTANCE instance, HINSTANCE prev, LPSTR cmdline, int show) {
    (void)prev;
    (void)show;

    if (cmdline && !strncmp(cmdline, "--ocr-worker=", 13)) return win_ocr_child(cmdline + 13);
    bool login = cmdline && *cmdline ? !_stricmp(cmdline, "--login") : startup_launch();
    bool command = cmdline && *cmdline && !login;
    int rc = command ? win_cli_parse() : -1;
    if (rc >= 0) return rc;
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    HANDLE single_mutex = CreateMutexW(NULL, TRUE, L"Local\\sniplite-next.daemon");
    if (single_mutex != NULL && GetLastError() == ERROR_ALREADY_EXISTS) {
        HWND daemon = FindWindowExW(HWND_MESSAGE, NULL, L"sniplite_next.daemon", NULL);
        if (command) rc = win_cli_forward(daemon);
        else if (!login && daemon) PostMessageW(daemon, WM_OPEN_PREFERENCES, 0, 0);
        CloseHandle(single_mutex);
        return command ? rc : 0;
    }
    if (command && (rc = win_cli_start(NULL)) >= 0) {
        if (single_mutex) CloseHandle(single_mutex);
        return rc;
    }

    memset(&g_win_ctx, 0, sizeof(g_win_ctx));
    g_win_ctx.instance = instance;
    QueryPerformanceFrequency(&g_win_ctx.qpc_freq);

    win_overlay_register_class(instance);

    WNDCLASSEXW wc;
    memset(&wc, 0, sizeof(wc));
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = daemon_wnd_proc;
    wc.hInstance = instance;
    wc.lpszClassName = L"sniplite_next.daemon";
    RegisterClassExW(&wc);

    g_win_ctx.daemon_hwnd = CreateWindowExW(
        0, wc.lpszClassName, L"sniplite", 0,
        0, 0, 0, 0, HWND_MESSAGE, NULL, instance, NULL);

    snip_platform_t plat;
    memset(&plat, 0, sizeof(plat));
    plat.context = &g_win_ctx;
    plat.now_ms = win_now_ms;
    plat.capture_begin = capture_begin;
    plat.capture_map_cpu = win_capture_map_cpu;
    plat.capture_end = capture_end;
    plat.snap_query_async = win_snap_query_async;
    plat.layer_get = win_layer_get;
    plat.layer_bind_texture = win_layer_bind_texture;
    plat.layer_set_solid = win_layer_set_solid;
    plat.layer_upload_dirty = win_layer_upload_dirty;
    plat.layer_set_box = win_layer_set_box;
    plat.layer_commit = win_layer_commit;
    plat.text_measure = win_text_measure;
    plat.text_rasterize = win_text_rasterize;
    plat.ime_set_caret = win_ime_set_caret;
    plat.clipboard_write_image = win_clipboard_write_image;
    plat.clipboard_write_text = win_clipboard_write_text;
    plat.image_save_file = win_image_save_file;
    plat.image_save_dialog = win_image_save_dialog;
    plat.pin_create = win_pin_create;
    plat.pin_toggle_all = win_pin_toggle_all;
    plat.settings_show = win_settings_show;
    plat.config_path = win_config_path;
    plat.config_read = snip_config_read;
    plat.config_replace = snip_config_replace;
    plat.request_quit = win_request_quit;
    plat.ocr_recognize_async = win_ocr_recognize_async;
    plat.ocr_show_result = win_ocr_show_result;
    plat.ocr_panel = win_ocr_panel;
    plat.long_capture_start = win_long_capture_start;
    plat.record_start = win_record_start;
    plat.choose_color = win_choose_color;
    plat.confirm_exit = win_confirm_exit;
    plat.hdr_output = win_hdr_output;
    plat.picker_sample = win_picker_sample;
    plat.tooltip_timer = win_tooltip_timer;

    if (!snip_core_init(&plat)) {
        return 1;
    }

    win_refresh_appearance();
    wchar_t pictures[MAX_PATH];
    char utf8[MAX_PATH * 3];
    if (SUCCEEDED(SHGetFolderPathW(NULL, CSIDL_DESKTOPDIRECTORY, NULL, SHGFP_TYPE_CURRENT, pictures)) &&
        WideCharToMultiByte(CP_UTF8, 0, pictures, -1, utf8, sizeof(utf8), NULL, NULL)) {
        snip_core_set_pictures(utf8);
    }
    g_tray.cbSize = sizeof(g_tray);
    g_tray.hWnd = g_win_ctx.daemon_hwnd;
    g_tray.uID = 1;
    g_tray.uFlags = NIF_MESSAGE | NIF_TIP | NIF_ICON;
    int icon_size = GetSystemMetricsForDpi(SM_CXSMICON, GetDpiForSystem());
    g_tray.hIcon = LoadImageW(g_win_ctx.instance, MAKEINTRESOURCEW(1), IMAGE_ICON, icon_size, icon_size, LR_SHARED);
    if (!g_tray.hIcon) g_tray.hIcon = LoadIconW(NULL, IDI_APPLICATION);
    g_tray.uCallbackMessage = WM_TRAY_ICON;
    lstrcpynW(g_tray.szTip, L"sniplite", 64);
    snip_settings_t prefs = snip_core_settings();
    g_autostart = autostart(-1);
    snip_core_sync_autostart(g_autostart);
    win_apply_preferences();
    if (command) rc = win_cli_start(&g_win_ctx);
    else if (!login && prefs.open_capture) snip_core_on_action(SNIP_ACTION_CAPTURE);

    MSG msg;
    while (rc < 0 && !win_cli_finished(&g_win_ctx) && GetMessageW(&msg, NULL, 0, 0) > 0) {
        if (win_ocr_key(&msg)) continue;
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    if (g_tray_visible) Shell_NotifyIconW(NIM_DELETE, &g_tray);
    if (g_foreground_hook) UnhookWinEvent(g_foreground_hook);
    if (g_size_hook) UnhookWinEvent(g_size_hook);
    sync_hotkeys(true);
    if (!g_win_ctx.ocr_job) win_ocr_stop();
    win_record_shutdown();
    win_long_cancel();
    snip_core_shutdown();
    win_text_reset();
    win_capture_shutdown();
    if (single_mutex != NULL) {
        CloseHandle(single_mutex);
    }
    win_update_resume();
    return rc >= 0 ? rc : win_cli_exit_code();
}
