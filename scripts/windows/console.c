/* sniplite.com keeps interactive shells waiting for the GUI executable.
 * Only strip argv[0]. The application parses the original argument tail. */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

void mainCRTStartup(void) {
    static WCHAR path[32768], command[32768];
    DWORD len = GetModuleFileNameW(NULL, path, ARRAYSIZE(path));
    if (!len || len >= ARRAYSIZE(path)) ExitProcess(1);
    while (len && path[len - 1] != L'\\') --len;
    if (!len || len + ARRAYSIZE(L"sniplite.exe") > ARRAYSIZE(path)) ExitProcess(1);
    lstrcpyW(path + len, L"sniplite.exe");

    const WCHAR *tail = GetCommandLineW();
    while (*tail == L' ' || *tail == L'\t') ++tail;
    int quoted = 0;
    while (*tail && (quoted || (*tail != L' ' && *tail != L'\t'))) {
        if (*tail == L'"') quoted = !quoted;
        ++tail;
    }
    lstrcpyW(command, L"sniplite --cli");
    len = ARRAYSIZE(L"sniplite --cli") - 1;
    if (len + lstrlenW(tail) >= ARRAYSIZE(command)) ExitProcess(1);
    lstrcpyW(command + len, tail);

    static STARTUPINFOW si;
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    /* The CLI reads no stdin. Use that slot for a private event so only
     * the application decides when a command has become the daemon. */
    SECURITY_ATTRIBUTES sa = { sizeof(sa), NULL, TRUE };
    si.hStdInput = CreateEventW(&sa, TRUE, FALSE, NULL);
    if (!si.hStdInput) ExitProcess(1);
    si.hStdOutput = GetStdHandle(STD_OUTPUT_HANDLE);
    si.hStdError = GetStdHandle(STD_ERROR_HANDLE);
    PROCESS_INFORMATION pi;
    if (!CreateProcessW(path, command, NULL, NULL, TRUE, 0, NULL, NULL, &si, &pi))
        ExitProcess(1);
    CloseHandle(pi.hThread);
    DWORD result = 1;
    HANDLE events[] = { pi.hProcess, si.hStdInput };
    DWORD wait = WaitForMultipleObjects(2, events, FALSE, INFINITE);
    if (wait == WAIT_OBJECT_0)
        GetExitCodeProcess(pi.hProcess, &result);
    else if (wait == WAIT_OBJECT_0 + 1)
        result = 0;
    CloseHandle(pi.hProcess);
    ExitProcess(result);
}
