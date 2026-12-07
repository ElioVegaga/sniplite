/* Client side of the WM_COPYDATA protocol: send cwd + argv, receive text + exit code. */
#include "common.h"

typedef struct {
    HWND daemon;
    Str *reply;
    bool wait;
    int done; /* pending capture result plus one, or zero before it arrives */
} Reply;

static LRESULT CALLBACK reply_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    if (m == WM_NCCREATE)
        SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)((const CREATESTRUCTW *)lp)->lpCreateParams);
    if (m == WM_COPYDATA) {
        Reply *reply = (Reply *)GetWindowLongPtrW(h, GWLP_USERDATA);
        const COPYDATASTRUCT *cd = (const COPYDATASTRUCT *)lp;
        if (!reply || (HWND)wp != reply->daemon || !cd || !cd->lpData || cd->cbData < sizeof(WCHAR) ||
            cd->cbData > IPC_MAX_BYTES || cd->cbData % sizeof(WCHAR))
            return FALSE;
        const WCHAR *text = cd->lpData;
        int n = (int)(cd->cbData / sizeof(WCHAR)) - 1;
        if (text[n] || (int)wcslen(text) != n)
            return FALSE;
        if (cd->dwData == IPC_DONE) {
            if (!reply->wait || reply->done || !n || text[0] < L'0' || text[0] >= L'0' + 256)
                return FALSE;
            reply->done = *text++ - L'0' + 1;
            n--;
        } else if (cd->dwData != IPC_REPLY || reply->done) {
            return FALSE;
        }
        str_addn(reply->reply, text, n);
        return TRUE;
    }
    return DefWindowProcW(h, m, wp, lp);
}

HWND ipc_find(void) { return FindWindowW(DAEMON_CLASS, NULL); }

/* A helper's dialog is told by a window property, not by its title: the title is
 * in the language the dialog was opened in. */
HWND ipc_find_dialog(const WCHAR *mark)
{
    HWND w = NULL;
    while ((w = FindWindowExW(NULL, w, L"#32770", NULL)) != NULL && !GetPropW(w, mark)) {
    }
    return w;
}

bool ipc_close(HWND w)
{
    if (!w)
        return false;
    HWND front = GetWindow(w, GW_ENABLEDPOPUP); /* a message box in front of it goes first */
    if (front && front != w)
        PostMessageW(front, WM_CLOSE, 0, 0);
    bool told = false; /* Windows keeps it from a window of a program with more rights */
    for (HWND o = w; o; o = GetWindow(o, GW_OWNER)) /* the shortcut list, then the window it belongs to */
        told |= PostMessageW(o, WM_CLOSE, 0, 0) != 0;
    return told;
}

/* The answer comes when the capture is over: messages are handled until it does, or until sniplite is gone. Its
 * process is waited for when it may be, else its window is looked for each second. */
static int ipc_wait(Reply *reply, DWORD pid)
{
    HANDLE p = OpenProcess(SYNCHRONIZE, FALSE, pid);
    MSG m;
    bool ending = false;
    while (!reply->done && !ending && IsWindow(reply->daemon)) {
        DWORD w = MsgWaitForMultipleObjects(p ? 1 : 0, &p, FALSE, p ? INFINITE : 1000, QS_ALLINPUT);
        if (w == WAIT_FAILED)
            break;
        while (PeekMessageW(&m, NULL, 0, 0, PM_REMOVE)) {
            if (m.message == WM_QUIT) {
                PostQuitMessage((int)m.wParam);
                ending = true;
                break;
            }
            DispatchMessageW(&m);
        }
        if (p && w == WAIT_OBJECT_0)
            break;
    }
    if (p)
        CloseHandle(p);
    return reply->done ? reply->done - 1 : -2;
}

int ipc_call(HWND daemon, int argc, WCHAR **argv, Str *reply)
{
    if (argc < 0 || argc > IPC_MAX_ARGS)
        return -1;
    /* The daemon may finish a capture during SendMessageTimeout's re-entrant
     * dispatch. Accept its completion as soon as the reply window exists. */
    Reply state = {daemon, reply,
                   argc && arg_eq(argv[0], L"capture") && capture_option_index(argc, argv, L"--wait"), 0};
    HINSTANCE inst = GetModuleHandleW(NULL);
    WNDCLASSW wc = {0};
    wc.lpfnWndProc = reply_proc;
    wc.hInstance = inst;
    wc.lpszClassName = L"sniplite.reply";
    RegisterClassW(&wc); /* fails harmlessly when already registered */
    HWND rw = CreateWindowExW(0, wc.lpszClassName, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, NULL, inst, &state);
    if (!rw)
        return -1;
    Str req = {0};
    WCHAR cwd[MAX_PATH * 2];
    DWORD n = GetCurrentDirectoryW(COUNTOF(cwd), cwd);
    int length = n && n < COUNTOF(cwd) ? (int)n : 0;
    bool has_cwd = length != 0;
    str_addn(&req, cwd, length);
    int code = -1;
    int path_arg = command_path_arg(argc, argv);
    WCHAR full[MAX_PATH * 2];
    const WCHAR *file = path_arg ? caller_path(argv[path_arg], has_cwd, full, COUNTOF(full)) : NULL;
    if (path_arg && !file)
        goto done;
    for (int i = 0; i < argc; i++) {
        const WCHAR *arg = file && i == path_arg ? file : argv[i];
        size_t characters = wcslen(arg);
        if (wcschr(arg, IPC_SEP) || characters + (size_t)length + 2 > IPC_MAX_BYTES / sizeof(WCHAR))
            goto done;
        length += (int)characters + 1;
        WCHAR sep = IPC_SEP;
        str_addn(&req, &sep, 1);
        str_addn(&req, arg, (int)characters);
        if (req.n != length)
            goto done;
    }
    COPYDATASTRUCT cd = {IPC_REQ, (DWORD)((req.n + 1) * sizeof(WCHAR)), req.p ? req.p : (WCHAR *)L""};

    DWORD pid = 0;
    GetWindowThreadProcessId(daemon, &pid);
    AllowSetForegroundWindow(pid); /* so the capture overlay may take focus */
    DWORD_PTR res = 0;
    LRESULT ok = SendMessageTimeoutW(daemon, WM_COPYDATA, (WPARAM)rw, (LPARAM)&cd, SMTO_ABORTIFHUNG, 60000, &res);
    code = !ok || res < IPC_BASE || res > IPC_BASE + (state.wait ? 256 : 255) ? -1
             : res < IPC_PENDING ? (int)(res - IPC_BASE) : ipc_wait(&state, pid);
done:
    DestroyWindow(rw);
    str_free(&req);
    return code;
}
