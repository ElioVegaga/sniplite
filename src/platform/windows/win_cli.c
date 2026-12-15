/*
 * win_cli.c
 *
 * A finite command set shared by the first launch and subsequent clients.
 * The console and the resident process have independent lifetimes. Each client
 * owns its reply window, including while the user edits a selection.
 */

#include "win_cli.h"
#include "win_labels.h"
#include <shellapi.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CLI_TAG 0x32434c53u
enum { START = 1, STATUS, QUIT, SETTINGS, CAPTURE, PIN, PICK, OCR, COPY_OCR };
enum { FULL = 1, REGION = 2, CLIP = 4, AS_PIN = 8, ONCE = 16, WAIT = 32, JSON = 64,
       FORCE_GDI = 128, FORCE_DXGI = 256, FOLDER = 512, BACKEND = FORCE_GDI | FORCE_DXGI };
enum { OK, FAILED_REQUEST, BAD_ARGUMENT, NOT_RUNNING, EMPTY, KEY_BUSY, CANCELED, PENDING };

typedef struct {
    DWORD verb, flags, page;
    union {
        struct { snip_rect_t rect; wchar_t path[MAX_PATH]; };
        char keys[SNIP_HOTKEY_COUNT][32];
    };
} request_t;

static request_t client;
static struct {
    request_t request;
    HWND caller;
} pending;
static bool serving;
static HWND daemon;
static int result = PENDING;
static char reply[1536];
static const char names[][12] = {
    "capture","copy","quick","pin","toggle_pins","picker","record","ocr","ocr_copy","long","window"
};
_Static_assert(ARRAYSIZE(names) == SNIP_HOTKEY_COUNT, "hotkey names");

static void print_line(const char *text, bool error) {
    DWORD stream = error ? STD_ERROR_HANDLE : STD_OUTPUT_HANDLE;
    HANDLE h = GetStdHandle(stream);
    if ((!h || h == INVALID_HANDLE_VALUE) && AttachConsole(ATTACH_PARENT_PROCESS))
        h = GetStdHandle(stream);
    if (!h || h == INVALID_HANDLE_VALUE) return;
    DWORD mode, written;
    if (GetConsoleMode(h, &mode)) {
        wchar_t wide[sizeof(reply)];
        int n = win_wide(text, wide, ARRAYSIZE(wide));
        if (n) WriteConsoleW(h, wide, n-1, &written, NULL);
    } else WriteFile(h, text, (DWORD)strlen(text), &written, NULL);
}

static const char *version_number(void) {
    return snip_core_version() + sizeof("sniplite ") - 1;
}

static const char *boolean(bool b) { return b ? "true" : "false"; }

static int report(int rc) {
    bool json = client.flags & JSON;
    const char *s = reply;
    if (!*s) {
        if (rc == NOT_RUNNING) s = json ? "{\"running\":false}\n" : "not running\n";
        else if (json) s = rc == OK ? "{\"ok\":true}\n" : "{\"ok\":false}\n";
        else if (rc) {
            print_line(snip_core_win_label(win_system_language(), rc == BAD_ARGUMENT ?
                       WL_INVALID_ARGUMENTS_RUN_SNIPLITE_HELP : WL_COMMAND_FAILED), true);
            s = "\n";
        }
    }
    if (*s) print_line(s, rc && !json);
    return rc;
}

static bool eq(const wchar_t *a, const wchar_t *b) {
    return !lstrcmpiW(a, b);
}

static bool valid_rect(snip_rect_t r) {
    return r.left >= -1000000 && r.top >= -1000000 && r.right <= 1000000 && r.bottom <= 1000000 &&
           r.left < r.right && r.top < r.bottom;
}

static bool parse_rect(const wchar_t *p, snip_rect_t *r) {
    int v[4];
    for (int i = 0; i < 4; ++i) {
        wchar_t *end;
        long n = wcstol(p, &end, 10);
        if (end == p || n < -1000000 || n > 1000000 || *end != (i == 3 ? 0 : L',')) return false;
        p = end + 1;
        v[i] = (int)n;
    }
    *r = (snip_rect_t){ v[0], v[1], v[0]+v[2], v[1]+v[3] };
    return valid_rect(*r);
}

static bool local_image(const wchar_t *path, bool folder) {
    if (!path[0]) return true;
    if (path[MAX_PATH-1] || !((path[0] >= L'A' && path[0] <= L'Z') ||
        (path[0] >= L'a' && path[0] <= L'z')) || path[1] != L':' || path[2] != L'\\' ||
        wcschr(path+2, L':')) return false;
    wchar_t root[] = {path[0], L':', L'\\', 0};
    if (GetDriveTypeW(root) == DRIVE_REMOTE) return false;
    if (folder) return true;
    const wchar_t *ext = wcsrchr(path, L'.');
    return ext && (eq(ext,L".png") || eq(ext,L".jpg") || eq(ext,L".jpeg") || eq(ext,L".bmp"));
}

static bool resolve_image(const wchar_t *arg) {
    DWORD n = GetFullPathNameW(arg, MAX_PATH, client.path, NULL);
    if (!n || n >= MAX_PATH || !local_image(client.path, true)) return false;
    if (client.verb == CAPTURE) {
        DWORD a = GetFileAttributesW(client.path);
        if (client.path[n-1] == L'\\' || (a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY))) {
            client.flags |= FOLDER;
            return true;
        }
    }
    return local_image(client.path, false);
}

/* The lists are double-NUL terminated in the order used by the wire protocol. */
static int choice(const wchar_t *arg, const wchar_t *list) {
    for (int i = 0; *list; ++i, list += lstrlenW(list) + 1)
        if (eq(arg, list)) return i;
    return -1;
}

static bool override_key(const wchar_t *arg, const wchar_t *key) {
    int i = choice(arg, L"--hotkey\0--copy-hotkey\0--quick-hotkey\0--pin-hotkey\0"
                        L"--toggle-hotkey\0--pick-hotkey\0--record-hotkey\0--ocr-hotkey\0"
                        L"--ocr-copy-hotkey\0--long-hotkey\0--window-hotkey\0");
    return (unsigned)i < SNIP_HOTKEY_COUNT && *key && win_utf8(key, client.keys[i], sizeof(client.keys[i]));
}

static int parse(int argc, wchar_t **av) {
    if (argc < 2) { client.verb = START; return -1; }
    const wchar_t *cmd = av[1];
    if (eq(cmd, L"version") || eq(cmd,L"--version")) {
        if (argc == 3 && eq(av[2],L"--json")) {
            _snprintf(reply,sizeof(reply),"{\"version\":\"%s\"}\n",version_number());
            print_line(reply, false);
        } else {
            print_line(snip_core_version(), false);
            print_line("\n", false);
        }
        return OK;
    }
    if (eq(cmd,L"help") || eq(cmd,L"--help") || eq(cmd,L"-h") || eq(cmd,L"/?")) {
        print_line(snip_core_win_label(win_system_language(), WL_COMMANDS), false);
        print_line("\n  sniplite start [--gdi | --dxgi] [--hotkey KEY] | status | quit | settings [page] | pin [image] | pick | ocr [--copy] | update [--install]\n", false);
        print_line(snip_core_win_label(win_system_language(), WL_CAPTURE_OPTIONS), false);
        print_line("\n  sniplite capture [--full | --rect x,y,w,h] [--out image.png | folder] [--clip] [--pin] [--wait] [--once] [--json]\n", false);
        return OK;
    }
    if (eq(cmd,L"update")) {
        bool install = false, done = false;
        for (int i=2; i<argc; ++i) {
            if (eq(av[i],L"--install")) install = true;
            else if (!eq(av[i],L"--json")) return BAD_ARGUMENT;
        }
        char tag[24] = {0};
        DWORD status = win_update_cli(install, tag, &done);
        const char *state = !status ? "portable" : status == SNIP_UPDATE_AVAILABLE ? "newer" :
                            status == SNIP_UPDATE_LATEST ? "latest" : "error";
        if (client.flags & JSON) {
            const char *result = !install ? "" : done ? ",\"installed\":true" : ",\"installed\":false";
            if (!status) _snprintf(reply,sizeof(reply),"{\"state\":\"portable\"%s}\n",result);
            else _snprintf(reply,sizeof(reply),"{\"state\":\"%s\",\"current\":\"%s\",\"latest\":\"%s\"%s}\n",
                           state,version_number(),tag,result);
        } else _snprintf(reply,sizeof(reply),"%s %s\n",done ? "installed" : state,tag);
        if (!status && install) return BAD_ARGUMENT;
        if (status && status != SNIP_UPDATE_LATEST && status != SNIP_UPDATE_AVAILABLE) return FAILED_REQUEST;
        print_line(reply, false);
        return OK;
    }
    client.verb = choice(cmd, L"start\0status\0quit\0settings\0capture\0pin\0pick\0ocr\0") + 1;
    /* The 1.x preferences process reopens this page after an upgrade. */
    if (eq(cmd, L"--settings")) client.verb = SETTINGS;
    if (eq(cmd,L"exit")) client.verb = QUIT;
    if (eq(cmd,L"--once")) {
        client.verb = CAPTURE;
        client.flags |= ONCE;
    }
    bool bare = !client.verb && *cmd == L'-';
    if (bare) client.verb = START;
    if (!client.verb) return BAD_ARGUMENT;
    for (int i = bare ? 1 : 2; i < argc; ++i) {
        const wchar_t *arg = av[i];
        if (eq(arg,L"--json")) client.flags |= JSON;
        else if (client.verb == START && eq(arg,L"--gdi")) client.flags |= FORCE_GDI;
        else if (client.verb == START && eq(arg,L"--dxgi")) client.flags |= FORCE_DXGI;
        else if (client.verb == START && i+1 < argc && override_key(arg, av[i+1])) ++i;
        else if (client.verb == PIN && !client.path[0]) {
            if (!resolve_image(arg)) return BAD_ARGUMENT;
        }
        else if (client.verb == OCR && eq(arg,L"--copy")) client.verb = COPY_OCR;
        else if (client.verb == SETTINGS && i == 2) {
            int j = choice(arg, L"general\0capture\0pin\0record\0picker\0ocr\0hotkeys\0"
                                L"advanced\0update\0about\0ocr-install\0");
            if (j < 0) return BAD_ARGUMENT;
            client.page = j == 7 ? 0 : j;
        } else if (client.verb != CAPTURE) return BAD_ARGUMENT;
        else if (eq(arg,L"--clip")) client.flags |= CLIP;
        else if (eq(arg,L"--pin")) client.flags |= AS_PIN;
        else if (eq(arg,L"--wait")) client.flags |= WAIT;
        else if (eq(arg,L"--once")) client.flags |= ONCE;
        else if (eq(arg,L"--full")) client.flags |= FULL;
        else if (eq(arg,L"--rect") && i+1<argc && !(client.flags & REGION)) {
            if (!parse_rect(av[++i], &client.rect)) return BAD_ARGUMENT;
            client.flags |= REGION;
        } else if (eq(arg,L"--out") && i+1<argc && !client.path[0]) {
            if (!resolve_image(av[++i])) return BAD_ARGUMENT;
        } else return BAD_ARGUMENT;
    }
    if ((client.flags & (FULL|REGION)) == (FULL|REGION) || (client.flags & BACKEND) == BACKEND) return BAD_ARGUMENT;
    if (client.verb == CAPTURE && !client.path[0] && !(client.flags & AS_PIN)) client.flags |= CLIP;
    return -1;
}

/* The caller pumps only sent messages. Copy the reply before returning
 * to the application, so a slow terminal never stalls the editor. */
static LRESULT CALLBACK receive(HWND hwnd, UINT msg, WPARAM sender, LPARAM lparam) {
    if (msg != WM_COPYDATA) return DefWindowProcW(hwnd,msg,sender,lparam);
    const COPYDATASTRUCT *data = (const COPYDATASTRUCT *)lparam;
    if ((HWND)sender != daemon || !data || data->dwData > CANCELED ||
        !data->lpData || data->cbData >= sizeof(reply)) return 0;
    memcpy(reply,data->lpData,data->cbData);
    reply[data->cbData] = 0;
    result = (int)data->dwData;
    return 1;
}

static int send_reply(HWND caller, int code, const char *text) {
    if (caller) {
        COPYDATASTRUCT data = { (ULONG_PTR)code, (DWORD)strlen(text), (void *)text };
        DWORD_PTR ack;
        if (!SendMessageTimeoutW(caller, WM_COPYDATA, (WPARAM)daemon, (LPARAM)&data,
                                 SMTO_BLOCK | SMTO_ABORTIFHUNG, 1500, &ack) || !ack)
            return FAILED_REQUEST;
    }
    return code;
}

/* A second start may arrive while the first is still creating windows. */
HWND win_cli_find(bool wait) {
    for (int i = 0;; ++i) {
        HWND hwnd = FindWindowExW(HWND_MESSAGE, NULL, L"sniplite_next.daemon", NULL);
        if (hwnd || !wait || i >= 100) return hwnd;
        Sleep(10);
    }
}

static int forward(void) {
    daemon = win_cli_find(false);
    if (!daemon) {
        if (client.verb == STATUS || client.verb == QUIT) return NOT_RUNNING;
        wchar_t path[MAX_PATH], cmd[36];
        const wchar_t *mode = client.flags & ONCE ? L"--transient" : client.flags & FORCE_GDI ? L"--serve-gdi" :
                              client.flags & FORCE_DXGI ? L"--serve-dxgi" : L"--login";
        wsprintfW(cmd, L"sniplite %s", mode);
        DWORD n = GetModuleFileNameW(NULL, path, MAX_PATH);
        STARTUPINFOW si = { .cb = sizeof(si) };
        PROCESS_INFORMATION pi;
        if (!n || n >= MAX_PATH || !CreateProcessW(path, cmd, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi))
            return FAILED_REQUEST;
        CloseHandle(pi.hThread);
        WaitForInputIdle(pi.hProcess, 5000);
        CloseHandle(pi.hProcess);
        daemon = win_cli_find(true);
        if (!daemon) return FAILED_REQUEST;
    }
    DWORD pid;
    if (!GetWindowThreadProcessId(daemon, &pid)) return FAILED_REQUEST;
    WNDCLASSW wc = { .lpfnWndProc=receive, .lpszClassName=L"sniplite.reply",
                     .hInstance=GetModuleHandleW(NULL) };
    if (!RegisterClassW(&wc)) return FAILED_REQUEST;
    HWND window = CreateWindowExW(0,wc.lpszClassName,NULL,0,0,0,0,0,HWND_MESSAGE,NULL,wc.hInstance,NULL);
    if (!window) return FAILED_REQUEST;
    AllowSetForegroundWindow(pid);
    COPYDATASTRUCT data = { CLI_TAG, sizeof(client), &client };
    DWORD_PTR ack;
    if (!SendMessageTimeoutW(daemon,WM_COPYDATA,(WPARAM)window,(LPARAM)&data,
                             SMTO_ABORTIFHUNG,15000,&ack) || !ack) return FAILED_REQUEST;
    if (ack != PENDING + 1) return (int)ack-1;

    /* A pending capture may outlive the daemon. Never leave a shell waiting
     * when the application closes without a result. */
    HANDLE process = OpenProcess(SYNCHRONIZE,FALSE,pid);
    while (process && result == PENDING) {
        MSG msg;
        PeekMessageW(&msg,NULL,0,0,PM_NOREMOVE);
        if (result != PENDING || MsgWaitForMultipleObjects(1,&process,FALSE,INFINITE,QS_SENDMESSAGE) != WAIT_OBJECT_0+1) break;
    }
    if (process) CloseHandle(process);
    return result == PENDING ? FAILED_REQUEST : result;
}

static bool launch_mode(win_context_t *win, const wchar_t *arg, bool *once) {
    if (eq(arg, L"--once")) *once = true;
    else if (eq(arg, L"--transient")) serving = win->transient = true;
    else if (eq(arg, L"--serve-gdi")) client.flags |= FORCE_GDI;
    else if (eq(arg, L"--serve-dxgi")) client.flags |= FORCE_DXGI;
    else return eq(arg, L"--login");
    return true;
}

/* Parse launch modes and client requests alike. ShellExecute may quote a
 * single switch or append whitespace. Only a launch continues into WinMain. */
bool win_cli_dispatch(win_context_t *win, bool *once, int *status) {
    int n;
    wchar_t **av = CommandLineToArgvW(GetCommandLineW(), &n);
    if (!av) {
        *status = FAILED_REQUEST;
        return false;
    }
    if (n == 2 && launch_mode(win, av[1], once)) {
        LocalFree(av);
        return true;
    }
    for (int i=1; i<n; ++i)
        if (eq(av[i],L"--json")) client.flags |= JSON;
    int shim = n > 1 && eq(av[1], L"--cli");
    int rc = parse(n-shim, av+shim);
    LocalFree(av);
    *status = rc == OK ? OK : report(rc < 0 ? forward() : rc);
    return false;
}

static int status(win_context_t *win, const request_t *req, HWND caller) {
    bool released;
    unsigned failed = win_cli_hotkeys(req->verb == START, &released);
    bool json = req->flags & JSON;
    const char *version = snip_core_version();
    const char *backend = win_capture_backend();
    char buf[sizeof(reply)];
    int n = json ?
        _snprintf(buf,sizeof(buf),"{\"running\":true,\"version\":\"%s\",\"pid\":%lu,\"backend\":\"%s\",\"capturing\":%s,\"pins\":%d,\"hotkeys\":{",
                  version_number(), GetCurrentProcessId(), backend, boolean(snip_core_is_capturing() || win_long_active()), win->pin_count) :
        _snprintf(buf,sizeof(buf),"%s  PID %lu  %s  pins %d\n", version, GetCurrentProcessId(), backend, win->pin_count);
    for (unsigned i = 0; i < SNIP_HOTKEY_COUNT; ++i) {
        const char *name = names[i];
        char key[32];
        if (win->transient) key[0] = 0;
        else snip_core_hotkey_label(i,key);
        bool ok = !(failed & (1u<<i));
        if (n<0 || n+100 >= (int)sizeof(buf)) return FAILED_REQUEST;
        n += json ? _snprintf(buf+n,100,"%s\"%s\":{\"key\":\"%s\",\"ok\":%s}",i?",":"",name,*key?key:"none",boolean(ok))
                  : _snprintf(buf+n,100,"%s  %s%s\n",name,*key?key:"none",ok?"":" !");
    }
    if (json) {
        char time[192] = "null";
        if (win->last.focused) {
            _snprintf(time,sizeof(time),"{\"total_ms\":%.2f,\"grab_ms\":%.2f,\"windows_ms\":%.2f,\"paint_ms\":%.2f,\"focus_ms\":%.2f}",
                      win->last.focused - win->last.start, win->last.grab - win->last.start, win->last.ready - win->last.grab,
                      win->last.painted - win->last.ready, win->last.focused - win->last.painted);
        }
        _snprintf(buf+n,sizeof(buf)-n,"},\"hotkeys_released\":%s,\"last_capture\":%s}\n",boolean(released),time);
    }
    return send_reply(caller, failed && req->verb == START ? KEY_BUSY : OK, buf);
}

static bool captured(void *ctx, int32_t index, snip_rect_t box, const uint32_t *pixels,
                     const uint8_t *png, size_t length, uint32_t action, bool scrolling) {
    win_context_t *win = ctx;
    request_t *r = &pending.request;
    int w = box.right-box.left, h = box.bottom-box.top;
    int x = box.left, y = box.top;
    if (index >= 0 && index < SNIP_MAX_DISPLAYS) {
        x += win->slots[index].monitor_rect.left;
        y += win->slots[index].monitor_rect.top;
    }
    double grab = win->first.grab - win->first.start;
    bool saved = action == SNIP_CAPTURE_SAVE, copied = action == SNIP_CAPTURE_TEXT || (!pixels && scrolling && action == SNIP_CAPTURE_COPY);
    bool pinned = action == SNIP_CAPTURE_PIN, ok = action != SNIP_CAPTURE_CANCEL && action != SNIP_CAPTURE_FAILURE;
    if (pixels) {
        if (*r->path) {
            if (r->flags & FOLDER) {
                wchar_t name[MAX_PATH];
                lstrcpyW(name, r->path);
                saved = win_save_in(name,pixels,w,h,png,length);
                if (saved) lstrcpyW(r->path, name);
            } else saved = win_save_named(r->path,pixels,w,h,w,png,length,false);
            ok = saved;
        }
        if (r->flags & CLIP) {
            copied = png ? win_hdr_output(win,png,length,2,pixels,w,h) : win_clipboard_write_image(win,pixels,w,h,w);
            ok = copied && ok;
        }
        if (r->flags & AS_PIN) {
            snip_rect_t frame = box;
            if (scrolling) frame.bottom = frame.top; // Fit the full strip inside the work area.
            pinned = win_pin_create(win,index,frame,pixels,w,h,w);
            ok = pinned && ok;
        }
    }
    // Never discard an edited selection if every destination failed.
    if (pixels && !(r->flags & (REGION|FULL)) && !saved && !copied && !pinned) {
        win_label_t text;
        win_notice(win_label(text, *r->path ? WL_SAVE_FAILED : WL_COPY_FAILED), 1400);
        return false;
    }
    win->capture_path = NULL;
    int rc = action == SNIP_CAPTURE_CANCEL ? CANCELED : ok ? OK : FAILED_REQUEST;
    HWND caller = pending.caller;
    if (caller) {
        char buf[sizeof(reply)];
        if (r->flags & JSON) {
            static const char actions[][7] = { "cancel","copy","pin","save","text","ocr","error" };
            char detail[48], file[4*MAX_PATH] = "null";
            if (r->flags & (FULL|REGION)) _snprintf(detail,sizeof(detail),"\"grab_ms\":%.2f",grab);
            else _snprintf(detail,sizeof(detail),"\"action\":\"%s\"",scrolling ? "long" : actions[action]);
            if (*r->path && (pixels || saved)) {
                char path[3*MAX_PATH];
                if (win_utf8(r->path, path, sizeof(path))) {
                    char *p = file;
                    *p++ = '"';
                    for (const char *s=path;*s;s++) {
                        if (*s=='\\' || *s=='"') *p++ = '\\';
                        *p++ = (unsigned char)*s < 32 ? '?' : *s;
                    }
                    *p++ = '"';
                    *p = 0;
                }
            }
            _snprintf(buf,sizeof(buf),"{\"ok\":%s,%s,\"x\":%d,\"y\":%d,\"width\":%d,\"height\":%d,\"file\":%s,\"saved\":%s,\"clipboard\":%s,\"pinned\":%s}\n",
                     boolean(ok), detail,x,y,w,h,file,boolean(saved),boolean(copied),boolean(pinned));
        } else {
            _snprintf(buf,sizeof(buf),"%d x %d  %s\n",w,h,ok?"OK":"-");
        }
        send_reply(caller,rc,buf);
    }
    result = rc;
    memset(&pending, 0, sizeof(pending));
    return true;
}

/* A start override lasts for this process, until the user changes capture
 * mode. Apply it before the first GPU warm-up without modifying the INI. */
void win_cli_capture_mode(bool fast) {
    static bool initialized, previous;
    if (initialized && previous != fast) client.flags &= ~BACKEND;
    previous = fast;
    initialized = true;
    win_capture_set_fast(client.flags & BACKEND ? (client.flags & FORCE_DXGI) != 0 : fast);
}

static int dispatch(win_context_t *win, request_t *req, HWND caller) {
    if (req->flags & ~(FULL|REGION|CLIP|AS_PIN|ONCE|WAIT|JSON|BACKEND|FOLDER)) return BAD_ARGUMENT;
    DWORD mode = req->flags & BACKEND;
    if (mode && (mode == BACKEND || req->verb != START)) return BAD_ARGUMENT;
    switch (req->verb) {
    case START:
        if (win->transient) return FAILED_REQUEST;
        if (!snip_core_override_hotkeys(req->keys)) return BAD_ARGUMENT;
        if (win->prefs_hwnd) InvalidateRect(win->prefs_hwnd, NULL, FALSE);
        if (mode) {
            client.flags = mode;
            win_capture_set_fast(mode == FORCE_DXGI);
        }
        /* fall through */
    case STATUS: return status(win,req,caller);
    case QUIT:
        pending.caller = NULL;
        PostQuitMessage(0);
        return OK;
    case SETTINGS:
        if (req->page>10) return BAD_ARGUMENT;
        snip_core_prefs_set_page(req->page == 10 ? 5 : req->page);
        snip_core_on_action(SNIP_ACTION_OPEN_SETTINGS);
        if (req->page == 10) win_ocr_manage(win, true);
        return OK;
    case PIN: {
        SIZE size;
        if (!local_image(req->path,false)) return BAD_ARGUMENT;
        if (!win_pin_open(win,req->path,&size)) return *req->path ? FAILED_REQUEST : EMPTY;
        char text[96];
        _snprintf(text,sizeof(text),req->flags&JSON ? "{\"ok\":true,\"width\":%ld,\"height\":%ld}\n" : "%ld x %ld\n",size.cx,size.cy);
        return send_reply(caller,OK,text);
    }
    case PICK: case OCR: case COPY_OCR:
        if (snip_core_is_capturing()) return FAILED_REQUEST;
        snip_core_on_action(req->verb == PICK ? SNIP_ACTION_COLOR_PICK :
                            req->verb == OCR ? SNIP_ACTION_OCR_SHOW : SNIP_ACTION_OCR_COPY);
        if (req->verb != PICK) win_ocr_prepare(win);
        return snip_core_is_capturing() ? OK : FAILED_REQUEST;
    case CAPTURE: {
        if (pending.request.verb || win_long_active() || snip_core_is_capturing()) return FAILED_REQUEST;
        if (!local_image(req->path,(req->flags & FOLDER)!=0)) return BAD_ARGUMENT;
        if (req->flags & REGION) {
            snip_rect_t *r = &req->rect;
            if (req->flags & FULL || !valid_rect(*r)) return BAD_ARGUMENT;
            int x = GetSystemMetrics(SM_XVIRTUALSCREEN), y = GetSystemMetrics(SM_YVIRTUALSCREEN);
            r->left = max(x,r->left);
            r->top = max(y,r->top);
            r->right = min(x+GetSystemMetrics(SM_CXVIRTUALSCREEN),r->right);
            r->bottom = min(y+GetSystemMetrics(SM_CYVIRTUALSCREEN),r->bottom);
            if (!valid_rect(*r)) return BAD_ARGUMENT;
        }
        pending.request = *req;
        pending.caller = (req->flags & (FULL|REGION|WAIT)) ? caller : NULL;
        win->capture_path = pending.request.path;
        if (!snip_core_capture_to((req->flags&FULL)!=0, req->flags&REGION ? &req->rect : NULL, captured,win)) {
            win->capture_path = NULL;
            memset(&pending, 0, sizeof(pending));
            return FAILED_REQUEST;
        }
        if (!pending.request.verb) return result;
        return pending.caller ? PENDING : OK;
    }
    default: return BAD_ARGUMENT;
    }
}

LRESULT win_cli_receive(win_context_t *win, HWND caller, const COPYDATASTRUCT *data) {
    if (!caller || !data || data->dwData != CLI_TAG || data->cbData != sizeof(request_t) || !data->lpData) return 0;
    request_t req;
    memcpy(&req,data->lpData,sizeof(req));
    daemon = win->daemon_hwnd;
    if (serving && req.verb == CAPTURE) {
        serving = false;
        KillTimer(daemon, TIMER_LAUNCH);
        PostMessageW(daemon, WM_NULL, 0, 0);
    }
    return dispatch(win,&req,caller)+1;
}

bool win_cli_finished(win_context_t *win) {
    return win->transient && !serving && !pending.request.verb && !win_notice_pending() &&
           !win_ocr_visible() && !win->pin_count && !win->ocr_job && !win->ocr_downloading &&
           !snip_core_is_capturing() && !win_record_state() && !win_long_active() && !IsWindowVisible(win->prefs_hwnd);
}
