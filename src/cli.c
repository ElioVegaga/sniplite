/* Command-line entry in the GUI executable. Starts the background process when needed,
 * forwards the command, prints the reply and returns its exit code. */
#include "common.h"
#include "lang.h"
#include "update.h"

bool cli_print(const WCHAR *s, bool err)
{
    HANDLE h = GetStdHandle(err ? STD_ERROR_HANDLE : STD_OUTPUT_HANDLE);
    int n = lstrlenW(s);
    DWORD mode, w;
    if (!n)
        return true;
    if (!h || h == INVALID_HANDLE_VALUE)
        return false;
    if (GetConsoleMode(h, &mode)) { /* a real console: UTF-16 straight through, any code page */
        return WriteConsoleW(h, s, (DWORD)n, &w, NULL) && w == (DWORD)n;
    }
    int bn = WideCharToMultiByte(CP_UTF8, 0, s, n, NULL, 0, NULL, NULL); /* pipes and files get UTF-8 */
    char *b = bn > 0 ? mem_alloc((size_t)bn) : NULL;
    if (!b)
        return false;
    bool ok = WideCharToMultiByte(CP_UTF8, 0, s, n, b, bn, NULL, NULL) == bn &&
              WriteFile(h, b, (DWORD)bn, &w, NULL) && w == (DWORD)bn;
    mem_free(b);
    return ok;
}

static bool has_opt(int argc, WCHAR **argv, const WCHAR *name)
{
    if (argc && arg_eq(argv[0], L"capture"))
        return capture_option_index(argc, argv, name) != 0;
    for (int i = 1; i < argc; i++)
        if (arg_eq(argv[i], name))
            return true;
    return false;
}

/* once: `capture --once`, the background process quits when that capture and what it began are done */
static HWND spawn_daemon(int argc, WCHAR **argv, bool is_start, bool once)
{
    WCHAR exe[MAX_PATH];
    DWORD n = GetModuleFileNameW(NULL, exe, MAX_PATH);
    if (!n || n >= COUNTOF(exe)) {
        cli_print(T(CANNOT_START), true);
        return NULL;
    }
    Str cmd = {0};
    str_add_quoted(&cmd, exe);
    str_add(&cmd, once ? L" --daemon --once" : L" --daemon");
    if (is_start) /* so --gdi / hotkeys apply before anything is loaded */
        for (int i = 0; i < argc; i++) {
            str_add(&cmd, L" ");
            str_add_quoted(&cmd, argv[i]);
        }
    STARTUPINFOW si = {sizeof si};
    PROCESS_INFORMATION pi;
    /* Break away from the terminal's job object, if allowed, so closing the terminal keeps it running. */
    BOOL ok = cmd.p && CreateProcessW(exe, cmd.p, NULL, NULL, FALSE, CREATE_BREAKAWAY_FROM_JOB, NULL, NULL, &si, &pi);
    if (!ok && cmd.p)
        ok = CreateProcessW(exe, cmd.p, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi);
    str_free(&cmd);
    if (!ok) {
        cli_print(T(CANNOT_START), true);
        return NULL;
    }
    HWND d = NULL;
    for (int i = 0; i < 1000 && !(d = ipc_find()); i++)
        if (WaitForSingleObject(pi.hProcess, 5) == WAIT_OBJECT_0) {
            DWORD code = EXIT_FAIL;
            GetExitCodeProcess(pi.hProcess, &code);
            if (code != EXIT_OK)
                break;
            Sleep(5); /* it lost a start race against another instance, whose window is on its way */
        }
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    if (!d)
        cli_print(T(START_FAILED), true);
    return d;
}

/* `sniplite update [--install] [--json]`: runs here, no background process needed. */
static int cmd_update(int ac, WCHAR **av, bool json)
{
    bool install = false;
    for (int i = 1; i < ac; i++) {
        if (arg_eq(av[i], L"--install")) {
            install = true;
        } else if (!arg_eq(av[i], L"--json")) {
            cli_print(T(UPD_USAGE), true);
            return EXIT_USAGE;
        }
    }
    if (SNIPLITE_PORTABLE) {
        if (json)
            cli_print(install ? L"{\"state\":\"portable\",\"installed\":false}\n" : L"{\"state\":\"portable\"}\n", false);
        else {
            cli_print(T(P_UPDATE_PORTABLE), install);
            cli_print(L"\n", install);
        }
        return install ? EXIT_USAGE : EXIT_OK;
    }
    static const WCHAR *kState[] = {L"error", L"none", L"latest", L"newer"};
    UpdateResult r;
    update_check(&r);
    bool installed = false;
    int code = r.state == UPD_ERROR ? EXIT_FAIL : EXIT_OK;
    if (install && r.state == UPD_NEWER) {
        WCHAR setup[MAX_PATH];
        if (!json)
            cli_print(T(DOWNLOADING), false);
        code = EXIT_FAIL;
        if (update_download(r.tag, setup, MAX_PATH, NULL, NULL)) {
            PROCESS_INFORMATION pi;
            if (update_launch(setup, &pi)) {
                DWORD rc = 1;
                WaitForSingleObject(pi.hProcess, 120000);
                if (GetExitCodeProcess(pi.hProcess, &rc) && rc == 0) {
                    installed = true;
                    code = EXIT_OK;
                }
                CloseHandle(pi.hThread);
                CloseHandle(pi.hProcess);
            }
            DeleteFileW(setup);
        }
    }
    Str out = {0};
    if (json) {
        str_addf(&out, L"{\"state\":\"%s\",\"current\":\"%s\",\"latest\":\"%s\"", kState[r.state],
                 SNIPLITE_VERSION, r.tag);
        if (install)
            str_addf(&out, L",\"installed\":%s", installed ? L"true" : L"false");
        str_add(&out, L"}\n");
    } else if (installed) {
        str_addf(&out, T(UPDATED), r.tag);
    } else if (code != EXIT_OK) {
        str_add(&out, r.state == UPD_ERROR ? T(NET_FAILED) : T(UPD_FAILED));
    } else if (r.state == UPD_NEWER) {
        str_addf(&out, T(NEWER), r.tag, SNIPLITE_VERSION);
    } else if (r.state == UPD_NONE) {
        str_add(&out, T(NO_RELEASE));
    } else {
        str_addf(&out, T(LATEST), SNIPLITE_VERSION);
    }
    if (out.p)
        cli_print(out.p, code != EXIT_OK && !json);
    str_free(&out);
    return code;
}

void cli_attach_console(void)
{
    /* A GUI executable has no console on its own. Preserve redirected streams
     * when attaching to the launching terminal (COM passes explicit handles). */
    DWORD ids[] = {STD_INPUT_HANDLE, STD_OUTPUT_HANDLE, STD_ERROR_HANDLE};
    HANDLE streams[COUNTOF(ids)];
    for (int i = 0; i < COUNTOF(ids); i++)
        streams[i] = GetStdHandle(ids[i]);
    if (AttachConsole(ATTACH_PARENT_PROCESS))
        for (int i = 0; i < COUNTOF(ids); i++)
            if (streams[i] && streams[i] != INVALID_HANDLE_VALUE && GetFileType(streams[i]) != FILE_TYPE_UNKNOWN)
                SetStdHandle(ids[i], streams[i]);
}

int cli_main(int argc, WCHAR **argv)
{
    cli_attach_console();
    /* argv[0] is the program; the command starts at argv[1] */
    WCHAR *def[] = {L"start"};
    int ac = argc - 1;
    WCHAR **av = argv + 1;
    if (ac <= 0) { /* -1: a command line of blanks, without even the program */
        ac = 1;
        av = def;
    }
    const WCHAR *c = av[0];
    if (arg_eq(c, L"help") || arg_eq(c, L"-h") || arg_eq(c, L"--help") || arg_eq(c, L"/?")) {
        cli_print(L"sniplite " SNIPLITE_VERSION, false);
        cli_print(T(HELP), false);
        return EXIT_OK;
    }
    if (arg_eq(c, L"version") || arg_eq(c, L"--version")) {
        cli_print(L"sniplite " SNIPLITE_VERSION L"\n", false);
        return EXIT_OK;
    }
    bool json = has_opt(ac, av, L"--json");
    if (arg_eq(c, L"update"))
        return cmd_update(ac, av, json);
    bool is_start = arg_eq(c, L"start") || c[0] == L'-';
    HWND d = ipc_find();
    if (!d) {
        if (arg_eq(c, L"status") || arg_eq(c, L"quit") || arg_eq(c, L"exit")) {
            cli_print(json ? L"{\"running\":false}\n" : T(NOT_RUNNING), false);
            return EXIT_NOT_RUNNING;
        }
        d = spawn_daemon(ac, av, is_start, arg_eq(c, L"capture") && has_opt(ac, av, L"--once"));
        if (!d)
            return EXIT_FAIL;
    }
    Str reply = {0};
    int code = ipc_call(d, ac, av, &reply);
    if (code < 0) {
        cli_print(code == -2 ? T(GONE) : T(NO_CONNECT), true);
        str_free(&reply);
        return EXIT_FAIL;
    }
    if (reply.n)
        cli_print(reply.p, code != EXIT_OK && !json);
    str_free(&reply);
    return code;
}
