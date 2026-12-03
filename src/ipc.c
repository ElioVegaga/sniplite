/* Client side of the WM_COPYDATA protocol: send cwd + argv, receive text + exit code. */
#include "common.h"

static Str *g_reply;
static bool g_pending; /* an answer is pending (ipc_wait): IPC_DONE is taken only then */
static int g_done;      /* and it has come: its exit code + 1 */

static LRESULT CALLBACK reply_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    if (m == WM_COPYDATA) {
        const COPYDATASTRUCT *cd = (const COPYDATASTRUCT *)lp;
        if (cd && (cd->dwData == IPC_REPLY || (cd->dwData == IPC_DONE && g_pending)) && g_reply && cd->cbData >= sizeof(WCHAR)) {
            const WCHAR *t = cd->lpData;
            int n = (int)(cd->cbData / sizeof(WCHAR));
            while (n > 0 && !t[n - 1])
                n--;
            if (cd->dwData == IPC_DONE && n > 0 && t[0] >= L'0' && t[0] < L'0' + 256) {
                g_done = t[0] - L'0' + 1;
                t++, n--;
            }
            str_addn(g_reply, t, n);
        }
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
static int ipc_wait(HWND daemon, DWORD pid)
{
    HANDLE p = OpenProcess(SYNCHRONIZE, FALSE, pid);
    MSG m;
    g_pending = true;
    while (!g_done && IsWindow(daemon)) {
        DWORD w = MsgWaitForMultipleObjects(p ? 1 : 0, &p, FALSE, p ? INFINITE : 1000, QS_ALLINPUT);
        while (PeekMessageW(&m, NULL, 0, 0, PM_REMOVE))
            DispatchMessageW(&m);
        if (p && w == WAIT_OBJECT_0)
            break;
    }
    g_pending = false;
    if (p)
        CloseHandle(p);
    return g_done ? g_done - 1 : -2;
}

int ipc_call(HWND daemon, int argc, WCHAR **argv, Str *reply)
{
    HINSTANCE inst = GetModuleHandleW(NULL);
    WNDCLASSW wc = {0};
    wc.lpfnWndProc = reply_proc;
    wc.hInstance = inst;
    wc.lpszClassName = L"sniplite.reply";
    RegisterClassW(&wc); /* fails harmlessly when already registered */
    HWND rw = CreateWindowExW(0, wc.lpszClassName, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, NULL, inst, NULL);
    if (rw)
        ChangeWindowMessageFilterEx(rw, WM_COPYDATA, MSGFLT_ALLOW, NULL);

    Str req = {0};
    WCHAR cwd[MAX_PATH * 2];
    DWORD n = GetCurrentDirectoryW(COUNTOF(cwd), cwd);
    str_add(&req, n && n < COUNTOF(cwd) ? cwd : L"");
    for (int i = 0; i < argc; i++) {
        WCHAR sep = IPC_SEP;
        str_addn(&req, &sep, 1);
        str_add(&req, argv[i]);
    }
    COPYDATASTRUCT cd = {IPC_REQ, (DWORD)((req.n + 1) * sizeof(WCHAR)), req.p ? req.p : (WCHAR *)L""};

    DWORD pid = 0;
    GetWindowThreadProcessId(daemon, &pid);
    AllowSetForegroundWindow(pid); /* so the capture overlay may take focus */
    bool wait = false; /* an answer is waited for only when the command asked for one */
    for (int i = 0; i < argc; i++)
        wait |= arg_eq(argv[i], L"--wait");
    g_reply = reply;
    g_done = 0;
    DWORD_PTR res = 0;
    LRESULT ok = SendMessageTimeoutW(daemon, WM_COPYDATA, (WPARAM)rw, (LPARAM)&cd, SMTO_ABORTIFHUNG, 60000, &res);
    int code = !ok || res < IPC_BASE || res > IPC_BASE + (wait && rw ? 256 : 255) ? -1
               : res < IPC_PENDING ? (int)(res - IPC_BASE) : ipc_wait(daemon, pid);
    g_reply = NULL;
    if (rw)
        DestroyWindow(rw);
    str_free(&req);
    return code;
}
