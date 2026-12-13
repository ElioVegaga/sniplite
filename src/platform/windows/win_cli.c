/*
 * win_cli.c
 *
 * A finite command set shared by the first launch and subsequent clients.
 * The receiver stays on the UI thread. Only a waiting client polls for completion.
 */

#include "win_cli.h"
#include <shellapi.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CLI_TAG 0x31434c53u
enum { START = 1, STATUS, QUIT, SETTINGS, CAPTURE, PIN, PICK, OCR, COPY_OCR };
enum { FULL = 1, REGION = 2, CLIP = 4, AS_PIN = 8, ONCE = 16, WAIT = 32, JSON = 64 };
enum { OK = 0, FAILED_REQUEST = 1, BAD_ARGUMENT = 2, NOT_RUNNING = 3, CANCELED = 4, PENDING = 5 };

typedef struct {
    DWORD pid, verb, flags, page;
    snip_rect_t rect;
    wchar_t path[MAX_PATH];
} request_t;

static request_t client, pending;
/* A second request can finish before the previous client polls again. */
static struct { DWORD pid; int code; } completed[8];
static unsigned next_result;
static int result;
static bool one_shot, console;

static void print_line(const char *text) {
    HANDLE h = GetStdHandle(STD_OUTPUT_HANDLE);
    if ((!h || h == INVALID_HANDLE_VALUE) && AttachConsole(ATTACH_PARENT_PROCESS))
        h = GetStdHandle(STD_OUTPUT_HANDLE);
    if (!h || h == INVALID_HANDLE_VALUE) return;
    DWORD mode, written;
    if (GetConsoleMode(h, &mode)) {
        wchar_t wide[256];
        int n = MultiByteToWideChar(CP_UTF8, 0, text, -1, wide, ARRAYSIZE(wide));
        if (n) {
            WriteConsoleW(h, wide, n - 1, &written, NULL);
            return;
        }
    }
    WriteFile(h, text, (DWORD)strlen(text), &written, NULL);
}

/* Help may run before the daemon has loaded its configuration. Keep the
 * command names, JSON fields and status values stable for scripts. */
static void cli_message(const char *key) {
    print_line(snip_core_translate_for(win_system_language(), key));
    print_line("\n");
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

static bool local_image(const wchar_t *path) {
    if (!path[0]) return true;
    if (path[MAX_PATH-1] || !((path[0] >= L'A' && path[0] <= L'Z') ||
        (path[0] >= L'a' && path[0] <= L'z')) || path[1] != L':' || path[2] != L'\\' ||
        wcschr(path+2, L':')) return false;
    wchar_t root[] = {path[0], L':', L'\\', 0};
    if (GetDriveTypeW(root) == DRIVE_REMOTE) return false;
    const wchar_t *ext = wcsrchr(path, L'.');
    return ext && (eq(ext,L".png") || eq(ext,L".jpg") || eq(ext,L".jpeg") || eq(ext,L".bmp"));
}

static int parse(int argc, wchar_t **av) {
    if (argc < 2) return BAD_ARGUMENT;
    const wchar_t *cmd = av[1];
    if (eq(cmd, L"version") || eq(cmd,L"--version")) {
        print_line(snip_core_version());
        print_line("\n");
        return OK;
    }
    if (eq(cmd,L"help") || eq(cmd,L"--help") || eq(cmd,L"-h") || eq(cmd,L"/?")) {
        cli_message("Commands");
        print_line("  sniplite start | status | quit | settings [page] | pin | pick | ocr [--copy]\n");
        cli_message("Capture options");
        print_line("  sniplite capture [--full | --rect x,y,w,h] [--out image.png] [--clip] [--pin] [--wait] [--once] [--json]\n");
        return OK;
    }
    static const wchar_t *verbs[] = {L"start",L"status",L"quit",L"settings",L"capture",L"pin",L"pick",L"ocr"};
    for (int i=0; i<(int)ARRAYSIZE(verbs); ++i)
        if (eq(cmd,verbs[i])) client.verb = i+1;
    /* The 1.x preferences process reopens this page after an upgrade. */
    if (eq(cmd, L"--settings")) client.verb = SETTINGS;
    if (eq(cmd,L"exit")) client.verb = QUIT;
    if (!client.verb) return BAD_ARGUMENT;
    client.pid = GetCurrentProcessId();
    for (int i = 2; i < argc; ++i) {
        const wchar_t *arg = av[i];
        if (eq(arg,L"--json")) client.flags |= JSON;
        else if (client.verb == OCR && eq(arg,L"--copy")) client.verb = COPY_OCR;
        else if (client.verb == SETTINGS && i == 2) {
            static const wchar_t *pages[] = {L"general", L"capture", L"pin", L"record", L"picker",
                                              L"ocr", L"hotkeys", L"advanced", L"update", L"about", L"ocr-install"};
            DWORD j = 0;
            while (j < ARRAYSIZE(pages) && !eq(arg,pages[j])) ++j;
            if (j == ARRAYSIZE(pages)) return BAD_ARGUMENT;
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
            DWORD n = GetFullPathNameW(av[++i], MAX_PATH, client.path, NULL);
            if (!n || n>=MAX_PATH || !local_image(client.path)) return BAD_ARGUMENT;
        } else return BAD_ARGUMENT;
    }
    if ((client.flags & (FULL|REGION)) == (FULL|REGION)) return BAD_ARGUMENT;
    if (client.verb == CAPTURE && !client.path[0] && !(client.flags & AS_PIN)) client.flags |= CLIP;
    return -1;
}

int win_cli_parse(void) {
    int n = 0;
    wchar_t **args = CommandLineToArgvW(GetCommandLineW(), &n);
    if (!args) return FAILED_REQUEST;
    for (int i = 1; i < n; ++i) {
        if (eq(args[i],L"--json")) client.flags |= JSON;
    }
    /* The installed console launcher passes the original argument tail. */
    console = n > 1 && eq(args[1], L"--cli");
    int rc;
    if (console && n == 2) {
        client.verb = START;
        client.pid = GetCurrentProcessId();
        rc = -1;
    } else {
        rc = parse(n - console, args + console);
    }
    LocalFree(args);
    if (rc == BAD_ARGUMENT) {
        if (client.flags & JSON) print_line("{\"ok\":false,\"error\":\"invalid arguments\"}\n");
        else cli_message("Invalid arguments. Run sniplite --help.");
    }
    return rc;
}

/* Write only newly created image files. A caller cannot replace an existing
 * file by forwarding a request to the running instance. */
static bool save_image(win_context_t *win, const wchar_t *path, const uint32_t *pixels,
                       int w, int h, const uint8_t *png, size_t length) {
    const wchar_t *ext = wcsrchr(path,L'.');
    snip_image_format_t fmt = eq(ext,L".png") ? SNIP_FORMAT_PNG : eq(ext,L".bmp") ? SNIP_FORMAT_BMP : SNIP_FORMAT_JPEG;
    wchar_t parent[MAX_PATH], temp[MAX_PATH];
    lstrcpyW(parent,path);
    wchar_t *slash = wcsrchr(parent,L'\\');
    if (!slash) return false;
    slash[1] = 0;
    if (!GetTempFileNameW(parent,L"snp",0,temp)) return false;
    bool ok = false;
    if (png && fmt == SNIP_FORMAT_PNG) {
        HANDLE f = CreateFileW(temp, GENERIC_WRITE, 0, NULL, TRUNCATE_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
        if (f != INVALID_HANDLE_VALUE) {
            DWORD n;
            ok = length <= MAXDWORD && WriteFile(f, png, (DWORD)length, &n, NULL) && n == length;
            if (!CloseHandle(f)) ok = false;
        }
    } else {
        char utf8[MAX_PATH*3];
        ok = WideCharToMultiByte(CP_UTF8,0,temp,-1,utf8,sizeof(utf8),NULL,NULL) &&
             win_image_save_file(win,utf8,fmt,pixels,w,h,w);
    }
    if (ok && MoveFileW(temp,path)) return true;
    DeleteFileW(temp);
    return false;
}

static void captured(void *ctx, int32_t index, snip_rect_t box, const uint32_t *pixels,
                     const uint8_t *png, size_t length) {
    win_context_t *win = ctx;
    bool ok = pixels != NULL;
    int w = box.right-box.left, h = box.bottom-box.top;
    if (pixels && pending.path[0]) ok = save_image(win,pending.path,pixels,w,h,png,length);
    if (pixels && (pending.flags & CLIP)) {
        bool done = png ? win_hdr_output(win,png,length,2,pixels,w,h) :
                          win_clipboard_write_image(win,pixels,w,h,w);
        ok = done && ok;
    }
    if (pixels && (pending.flags & AS_PIN)) ok = win_pin_create(win,index,box,pixels,w,h,w) && ok;
    result = !pixels ? CANCELED : ok ? OK : FAILED_REQUEST;
    if (pending.flags & WAIT) {
        unsigned index = next_result++ % ARRAYSIZE(completed);
        completed[index].pid = pending.pid;
        completed[index].code = result;
    }
    pending = (request_t){0};
}

static int dispatch(win_context_t *win, const request_t *req) {
    if (!req->pid || req->flags & ~(FULL|REGION|CLIP|AS_PIN|ONCE|WAIT|JSON)) return BAD_ARGUMENT;
    switch (req->verb) {
    case STATUS: case START: return OK;
    case QUIT: PostQuitMessage(0); return OK;
    case SETTINGS:
        if (req->page>10) return BAD_ARGUMENT;
        snip_core_prefs_set_page(req->page == 10 ? 5 : req->page);
        snip_core_on_action(SNIP_ACTION_OPEN_SETTINGS);
        if (req->page == 10) win_ocr_manage(win, true);
        return OK;
    case PIN:
        return win_pin_clipboard(win) ? OK : FAILED_REQUEST;
    case PICK: case OCR: case COPY_OCR:
        if (snip_core_is_capturing()) return FAILED_REQUEST;
        snip_core_on_action(req->verb == PICK ? SNIP_ACTION_COLOR_PICK :
                            req->verb == OCR ? SNIP_ACTION_OCR_SHOW : SNIP_ACTION_OCR_COPY);
        if (req->verb != PICK) win_ocr_prepare(win);
        return snip_core_is_capturing() ? OK : FAILED_REQUEST;
    case CAPTURE:
        if (pending.pid || snip_core_is_capturing()) return FAILED_REQUEST;
        if (!local_image(req->path) || ((req->flags&REGION) && !valid_rect(req->rect))) return BAD_ARGUMENT;
        pending = *req;
        if (!snip_core_capture_to((req->flags&FULL)!=0, req->flags&REGION ? &req->rect : NULL, captured,win)) {
            pending = (request_t){0};
            return FAILED_REQUEST;
        }
        return pending.pid ? PENDING : result;
    default: return BAD_ARGUMENT;
    }
}

LRESULT win_cli_receive(win_context_t *win, const COPYDATASTRUCT *data) {
    if (!data || data->dwData != CLI_TAG || data->cbData != sizeof(request_t) || !data->lpData) return 0;
    request_t req;
    memcpy(&req,data->lpData,sizeof(req));
    return 1 + dispatch(win,&req);
}

LRESULT win_cli_result(DWORD pid) {
    if (pid && pending.pid == pid) return 1 + PENDING;
    for (unsigned i = 0; pid && i < ARRAYSIZE(completed); ++i) {
        unsigned index = (next_result - i - 1) % ARRAYSIZE(completed);
        if (completed[index].pid == pid) return 1 + completed[index].code;
    }
    return 1 + FAILED_REQUEST;
}

static int report(int rc) {
    if (client.verb == STATUS) {
        if (client.flags&JSON) print_line(rc == OK ? "{\"running\":true}\n" : "{\"running\":false}\n");
        else print_line(rc == OK ? "running\n" : "not running\n");
    } else if (client.flags & JSON) print_line(rc == OK ? "{\"ok\":true}\n" : "{\"ok\":false}\n");
    else if (rc == FAILED_REQUEST) cli_message("Command failed.");
    return rc;
}

int win_cli_forward(HWND daemon) {
    if (!daemon) return report(NOT_RUNNING);
    COPYDATASTRUCT data = { CLI_TAG, sizeof(client), &client };
    DWORD_PTR answer;
    if (!SendMessageTimeoutW(daemon,WM_COPYDATA,0,(LPARAM)&data,SMTO_ABORTIFHUNG|SMTO_BLOCK,10000,&answer) || !answer)
        return report(FAILED_REQUEST);
    while (answer == PENDING+1 && (client.flags & WAIT)) {
        Sleep(32);
        if (!SendMessageTimeoutW(daemon,WM_CLI_RESULT,client.pid,0,SMTO_ABORTIFHUNG|SMTO_BLOCK,5000,&answer) || !answer)
            return report(FAILED_REQUEST);
    }
    return report(answer == PENDING+1 ? OK : (int)answer-1);
}

int win_cli_start(win_context_t *win) {
    if (!win) return client.verb == STATUS || client.verb == QUIT ? report(NOT_RUNNING) : -1;
    /* Without a resident process there is no other client to return to. */
    one_shot = (client.flags & (ONCE | WAIT)) != 0;
    int rc = dispatch(win,&client);
    if (rc == PENDING) {
        if (one_shot) return -1;
        rc = OK;
    }
    if (rc || (one_shot && !win->pin_count)) return report(rc);
    if (!one_shot) {
        report(rc);
        /* This command became the daemon. Release the launcher and any
         * redirected pipes now, without waiting for the tray app to exit. */
        if (console && SetEvent(GetStdHandle(STD_INPUT_HANDLE))) {
            for (DWORD id = STD_ERROR_HANDLE; id <= STD_INPUT_HANDLE; ++id) {
                HANDLE stream = GetStdHandle(id);
                SetStdHandle(id, NULL);
                if (stream && stream != INVALID_HANDLE_VALUE) CloseHandle(stream);
            }
        }
    }
    return -1;
}

bool win_cli_finished(win_context_t *win) {
    return one_shot && !pending.pid && !win->pin_count && !win->ocr_job &&
           !snip_core_is_capturing() && !win_record_state() && !win_long_active();
}

int win_cli_exit_code(void) {
    return one_shot ? report(result) : OK;
}
