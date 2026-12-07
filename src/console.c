/* Console compatibility launcher. The sibling executable owns the arguments,
 * command output and exit code; this process keeps interactive shells waiting. */
#include "common.h"

int console_forward(void)
{
    WCHAR exe[32768];
    DWORD n = GetModuleFileNameW(NULL, exe, COUNTOF(exe));
    if (!n || n >= COUNTOF(exe))
        return EXIT_FAIL;
    WCHAR *name = wcsrchr(exe, L'\\');
    if (!name || name - exe + COUNTOF(L"\\sniplite.exe") > COUNTOF(exe))
        return EXIT_FAIL;
    lstrcpyW(name + 1, L"sniplite.exe");

    /* Keep the raw argument tail, including empty strings and quoted paths. */
    const WCHAR *tail = GetCommandLineW();
    while (*tail == L' ' || *tail == L'\t')
        tail++;
    bool quoted = false;
    for (; *tail && (quoted || (*tail != L' ' && *tail != L'\t')); tail++)
        if (*tail == L'"')
            quoted = !quoted;
    static const WCHAR prefix[] = L"sniplite --cli";
    SIZE_T chars = COUNTOF(prefix) + (SIZE_T)lstrlenW(tail);
    WCHAR *cmd = HeapAlloc(GetProcessHeap(), 0, chars * sizeof *cmd);
    if (!cmd)
        return EXIT_FAIL;
    lstrcpyW(cmd, prefix);
    lstrcpyW(cmd + COUNTOF(prefix) - 1, tail);

    STARTUPINFOW si = {sizeof si};
    HANDLE *slots[] = {&si.hStdInput, &si.hStdOutput, &si.hStdError};
    DWORD ids[] = {STD_INPUT_HANDLE, STD_OUTPUT_HANDLE, STD_ERROR_HANDLE};
    HANDLE pass[3], self = GetCurrentProcess();
    int count = 0;
    bool ok = true;
    for (int i = 0; i < COUNTOF(slots); i++) {
        HANDLE h = GetStdHandle(ids[i]);
        if (!h || h == INVALID_HANDLE_VALUE)
            continue;
        if (!DuplicateHandle(self, h, self, slots[i], 0, TRUE, DUPLICATE_SAME_ACCESS)) {
            ok = false;
            break;
        }
        pass[count++] = *slots[i];
    }
    PROCESS_INFORMATION pi;
    if (ok && count) {
        si.dwFlags = STARTF_USESTDHANDLES;
        ok = spawn_inheriting(exe, cmd, &si, pass, count, &pi);
    } else if (ok)
        ok = CreateProcessW(exe, cmd, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi) != 0;
    DWORD error = GetLastError();
    for (int i = 0; i < count; i++)
        CloseHandle(pass[i]);
    HeapFree(GetProcessHeap(), 0, cmd);
    if (!ok) {
        char msg[96];
        int len = wsprintfA(msg, "Cannot launch sniplite.exe (Windows error %lu).\r\n", error);
        DWORD written;
        WriteFile(GetStdHandle(STD_ERROR_HANDLE), msg, (DWORD)len, &written, NULL);
        return EXIT_FAIL;
    }
    CloseHandle(pi.hThread);
    DWORD code = EXIT_FAIL;
    if (WaitForSingleObject(pi.hProcess, INFINITE) == WAIT_OBJECT_0)
        GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hProcess);
    return (int)code;
}
