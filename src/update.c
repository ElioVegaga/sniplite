/* Update check: GitHub answers /releases/latest with a redirect to
 * /releases/tag/<newest tag>, so one request without following redirects gives
 * the newest version: no API, no JSON, no rate limit worries. The installer is
 * then at /releases/download/<tag>/sniplite_win_setup_amd64.exe.
 * WinHTTP is loaded on demand and uses the system proxy settings. */
#include "update.h"
#include <winhttp.h>
#include <wintrust.h>
#include <softpub.h>

#ifndef WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY
#define WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY 4
#endif

typedef HINTERNET(WINAPI *PFN_Open)(LPCWSTR, DWORD, LPCWSTR, LPCWSTR, DWORD);
typedef HINTERNET(WINAPI *PFN_Connect)(HINTERNET, LPCWSTR, INTERNET_PORT, DWORD);
typedef HINTERNET(WINAPI *PFN_OpenRequest)(HINTERNET, LPCWSTR, LPCWSTR, LPCWSTR, LPCWSTR, LPCWSTR *, DWORD);
typedef BOOL(WINAPI *PFN_SetOption)(HINTERNET, DWORD, LPVOID, DWORD);
typedef BOOL(WINAPI *PFN_SetTimeouts)(HINTERNET, int, int, int, int);
typedef BOOL(WINAPI *PFN_Send)(HINTERNET, LPCWSTR, DWORD, LPVOID, DWORD, DWORD, DWORD_PTR);
typedef BOOL(WINAPI *PFN_Receive)(HINTERNET, LPVOID);
typedef BOOL(WINAPI *PFN_QueryHeaders)(HINTERNET, DWORD, LPCWSTR, LPVOID, LPDWORD, LPDWORD);
typedef BOOL(WINAPI *PFN_ReadData)(HINTERNET, LPVOID, DWORD, LPDWORD);
typedef BOOL(WINAPI *PFN_Close)(HINTERNET);

static struct {
    PFN_Open open;
    PFN_Connect connect;
    PFN_OpenRequest request;
    PFN_SetOption set_option;
    PFN_SetTimeouts timeouts;
    PFN_Send send;
    PFN_Receive receive;
    PFN_QueryHeaders headers;
    PFN_ReadData read;
    PFN_Close close;
} WH;

static BOOL CALLBACK wh_init(PINIT_ONCE once, void *param, void **context)
{
    /* from System32: by name alone the program's folder is searched first */
    HMODULE h = LoadLibraryExW(L"winhttp.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!h)
        return false;
#define GET(field, name) WH.field = (void *)GetProcAddress(h, name)
    GET(open, "WinHttpOpen");
    GET(connect, "WinHttpConnect");
    GET(request, "WinHttpOpenRequest");
    GET(set_option, "WinHttpSetOption");
    GET(timeouts, "WinHttpSetTimeouts");
    GET(send, "WinHttpSendRequest");
    GET(receive, "WinHttpReceiveResponse");
    GET(headers, "WinHttpQueryHeaders");
    GET(read, "WinHttpReadData");
#undef GET
    PFN_Close close = (PFN_Close)(void *)GetProcAddress(h, "WinHttpCloseHandle");
    if (!WH.open || !WH.connect || !WH.request || !WH.set_option || !WH.timeouts || !WH.send || !WH.receive ||
        !WH.headers || !WH.read || !close) {
        FreeLibrary(h);
        return false;
    }
    WH.close = close;
    return true;
}

static bool wh_load(void)
{
    static INIT_ONCE once = INIT_ONCE_STATIC_INIT;
    return InitOnceExecuteOnce(&once, wh_init, NULL, NULL) != 0;
}

typedef struct {
    HINTERNET s, c, r;
} Http;

static void http_close(Http *h)
{
    if (h->r) WH.close(h->r);
    if (h->c) WH.close(h->c);
    if (h->s) WH.close(h->s);
    memset(h, 0, sizeof *h);
}

/* headers: more request headers, each ending in CR LF, or NULL */
static bool http_get(Http *h, const WCHAR *host, const WCHAR *path, const WCHAR *headers, bool follow, DWORD *status)
{
    memset(h, 0, sizeof *h);
    *status = 0;
    const WCHAR *ua = L"sniplite/" SNIPLITE_VERSION;
    h->s = WH.open(ua, WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!h->s) /* before Windows 8.1 */
        h->s = WH.open(ua, WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!h->s)
        return false;
    WH.timeouts(h->s, 8000, 8000, 15000, 15000);
    h->c = WH.connect(h->s, host, INTERNET_DEFAULT_HTTPS_PORT, 0);
    if (h->c)
        h->r = WH.request(h->c, L"GET", path, NULL, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE);
    if (!h->r)
        return false;
    if (!follow) {
        DWORD f = WINHTTP_DISABLE_REDIRECTS;
        WH.set_option(h->r, WINHTTP_OPTION_DISABLE_FEATURE, &f, sizeof f);
    }
    if (!WH.send(h->r, headers, headers ? (DWORD)-1 : 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) || !WH.receive(h->r, NULL))
        return false;
    DWORD sz = sizeof *status;
    return WH.headers(h->r, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, status,
                      &sz, WINHTTP_NO_HEADER_INDEX) != 0;
}

/* ---- versions ------------------------------------------------------------------- */

static void version_parse(const WCHAR *s, int v[3])
{
    v[0] = v[1] = v[2] = 0;
    if (*s == L'v' || *s == L'V')
        s++;
    for (int i = 0; i < 3; i++) {
        while (*s >= L'0' && *s <= L'9' && v[i] < 100000)
            v[i] = v[i] * 10 + (*s++ - L'0');
        if (*s != L'.')
            break;
        s++;
    }
}

int version_cmp(const WCHAR *a, const WCHAR *b)
{
    int x[3], y[3];
    version_parse(a, x);
    version_parse(b, y);
    for (int i = 0; i < 3; i++)
        if (x[i] != y[i])
            return x[i] < y[i] ? -1 : 1;
    return 0;
}

static bool tag_char_ok(WCHAR c)
{
    return (c >= L'0' && c <= L'9') || (c >= L'a' && c <= L'z') || (c >= L'A' && c <= L'Z') || c == L'.' ||
           c == L'-' || c == L'_';
}

/* ---- check ------------------------------------------------------------------------- */

void update_check(UpdateResult *r)
{
    memset(r, 0, sizeof *r);
    r->state = UPD_ERROR;
    if (!wh_load())
        return;
    Http h;
    DWORD status;
    if (http_get(&h, UPDATE_HOST, UPDATE_REPO L"/releases/latest", NULL, false, &status)) {
        if (status >= 300 && status < 400) {
            WCHAR loc[1024];
            DWORD sz = sizeof loc;
            if (WH.headers(h.r, WINHTTP_QUERY_LOCATION, WINHTTP_HEADER_NAME_BY_INDEX, loc, &sz, WINHTTP_NO_HEADER_INDEX)) {
                const WCHAR *t = wcsstr(loc, L"/releases/tag/");
                if (t) {
                    t += 14;
                    int n = 0;
                    while (n < COUNTOF(r->tag) - 1 && tag_char_ok(t[n]))
                        n++;
                    memcpy(r->tag, t, (size_t)n * sizeof(WCHAR));
                    r->tag[n] = 0;
                    if (n > 0 && !tag_char_ok(t[n]))
                        r->state = version_cmp(r->tag, SNIPLITE_VERSION) > 0 ? UPD_NEWER : UPD_LATEST;
                } else {
                    r->state = UPD_NONE; /* sent to /releases: nothing published yet */
                }
            }
        } else if (status == 404) {
            r->state = UPD_NONE;
        }
    }
    http_close(&h);
}

/* ---- download ----------------------------------------------------------------------- */

bool update_download(const WCHAR *tag, WCHAR *path, int cap, void (*progress)(int, void *), void *ctx)
{
    if (!path || cap < MAX_PATH)
        return false;
    path[0] = 0;
    if (!tag)
        return false;
    int nch = 0;
    while (nch < UPDATE_TAG_CAP && tag_char_ok(tag[nch]))
        nch++;
    if (!nch || nch >= UPDATE_TAG_CAP || tag[nch] || !wh_load())
        return false;
    WCHAR tmp[MAX_PATH], reserved[MAX_PATH], candidate[MAX_PATH];
    WCHAR url[COUNTOF(UPDATE_REPO L"/releases/download//" SETUP_FILE) + UPDATE_TAG_CAP];
    DWORD n = GetTempPathW(MAX_PATH, tmp);
    if (!n || n >= MAX_PATH - 16)
        return false;
    wsprintfW(url, L"%s/releases/download/%s/%s", UPDATE_REPO, tag, SETUP_FILE);

    Http h;
    DWORD status;
    bool ok = false;
    if (http_get(&h, UPDATE_HOST, url, NULL, true, &status) && status == 200) {
        DWORD len = 0, sz = sizeof len;
        if (!WH.headers(h.r, WINHTTP_QUERY_CONTENT_LENGTH | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &len,
                        &sz, WINHTTP_NO_HEADER_INDEX))
            len = 0;
        enum { BUF = 64 * 1024, MIN_SETUP = 32 * 1024, MAX_SETUP = 64 * 1024 * 1024 };
        BYTE *buf = !len || (len >= MIN_SETUP && len <= MAX_SETUP) ? mem_alloc(BUF) : NULL;
        HANDLE f = INVALID_HANDLE_VALUE;
        if (buf && GetTempFileNameW(tmp, L"snl", 0, reserved)) {
            lstrcpyW(candidate, reserved);
            lstrcpyW(candidate + lstrlenW(candidate) - 3, L"exe");
            f = CreateFileW(candidate, GENERIC_WRITE | DELETE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
            DeleteFileW(reserved);
        }
        if (f != INVALID_HANDLE_VALUE) {
            /* delete on close, so a cancelled or killed download leaves nothing in %TEMP% */
            FILE_DISPOSITION_INFO del = {TRUE};
            DWORD total = 0, got, w;
            BYTE head[2] = {0, 0};
            ok = SetFileInformationByHandle(f, FileDispositionInfo, &del, sizeof del) != 0;
            while (ok) {
                if (!WH.read(h.r, buf, BUF, &got)) {
                    ok = false;
                    break;
                }
                if (!got)
                    break;
                if (got > BUF || got > MAX_SETUP - total || (len && got > len - total)) {
                    ok = false;
                    break;
                }
                if (total < 2)
                    memcpy(head + total, buf, MINI(2 - total, got));
                if (!WriteFile(f, buf, got, &w, NULL) || w != got) {
                    ok = false;
                    break;
                }
                total += got;
                if (progress)
                    progress(len ? (int)((unsigned long long)total * 100 / len) : -1, ctx);
            }
            /* a Windows executable of plausible size, complete if the size was announced */
            ok = ok && head[0] == 'M' && head[1] == 'Z' && total >= MIN_SETUP && (!len || total == len);
            if (ok) {
                del.DeleteFile = FALSE; /* keep it */
                ok = SetFileInformationByHandle(f, FileDispositionInfo, &del, sizeof del) != 0;
            }
            if (!CloseHandle(f) || !ok) {
                DeleteFileW(candidate);
                ok = false;
            } else {
                lstrcpyW(path, candidate);
            }
        }
        mem_free(buf);
    }
    http_close(&h);
    return ok;
}

typedef LONG(WINAPI *VerifyTrust)(HWND, GUID *, LPVOID);
typedef CRYPT_PROVIDER_DATA *(WINAPI *TrustData)(HANDLE);
typedef CRYPT_PROVIDER_SGNR *(WINAPI *TrustSigner)(CRYPT_PROVIDER_DATA *, DWORD, BOOL, DWORD);
typedef BOOL(WINAPI *SamePublicKey)(DWORD, PCERT_PUBLIC_KEY_INFO, PCERT_PUBLIC_KEY_INFO);

static PCCERT_CONTEXT verify_file(const WCHAR *path, HANDLE file, GUID *policy, WINTRUST_DATA *state,
                                 WINTRUST_FILE_INFO *info, VerifyTrust verify, TrustData data, TrustSigner signer)
{
    *info = (WINTRUST_FILE_INFO){sizeof *info, path, file};
    *state = (WINTRUST_DATA){sizeof *state};
    state->dwUIChoice = WTD_UI_NONE;
    state->fdwRevocationChecks = WTD_REVOKE_WHOLECHAIN;
    state->dwUnionChoice = WTD_CHOICE_FILE;
    state->pFile = info;
    state->dwStateAction = WTD_STATEACTION_VERIFY;
    state->dwProvFlags = WTD_CACHE_ONLY_URL_RETRIEVAL;
    if (verify(INVALID_HANDLE_VALUE, policy, state) != ERROR_SUCCESS)
        return NULL;
    CRYPT_PROVIDER_DATA *chain = data(state->hWVTStateData);
    CRYPT_PROVIDER_SGNR *identity = chain ? signer(chain, 0, FALSE, 0) : NULL;
    return identity && identity->csCertChain ? identity->pasCertChain[0].pCert : NULL;
}

static bool same_publisher(const WCHAR *path, HANDLE guard)
{
    WCHAR self[MAX_PATH];
    DWORD length = GetModuleFileNameW(NULL, self, COUNTOF(self));
    if (!length || length >= COUNTOF(self))
        return false;
    HMODULE trust = LoadLibraryExW(L"wintrust.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
    HMODULE crypt = LoadLibraryExW(L"crypt32.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
    bool ok = false;
    if (trust && crypt) {
        VerifyTrust verify = (VerifyTrust)(void *)GetProcAddress(trust, "WinVerifyTrust");
        TrustData data = (TrustData)(void *)GetProcAddress(trust, "WTHelperProvDataFromStateData");
        TrustSigner signer = (TrustSigner)(void *)GetProcAddress(trust, "WTHelperGetProvSignerFromChain");
        SamePublicKey compare = (SamePublicKey)(void *)GetProcAddress(crypt, "CertComparePublicKeyInfo");
        if (verify && data && signer && compare) {
            GUID policy = WINTRUST_ACTION_GENERIC_VERIFY_V2;
            WINTRUST_FILE_INFO a_file, b_file;
            WINTRUST_DATA a, b;
            PCCERT_CONTEXT expected = verify_file(self, NULL, &policy, &a, &a_file, verify, data, signer);
            if (expected) {
                PCCERT_CONTEXT actual = verify_file(path, guard, &policy, &b, &b_file, verify, data, signer);
                ok = actual && compare(X509_ASN_ENCODING, &expected->pCertInfo->SubjectPublicKeyInfo,
                                       &actual->pCertInfo->SubjectPublicKeyInfo);
                b.dwStateAction = WTD_STATEACTION_CLOSE;
                verify(INVALID_HANDLE_VALUE, &policy, &b);
            }
            a.dwStateAction = WTD_STATEACTION_CLOSE;
            verify(INVALID_HANDLE_VALUE, &policy, &a);
        }
    }
    if (crypt)
        FreeLibrary(crypt);
    if (trust)
        FreeLibrary(trust);
    return ok;
}

UpdateLaunch update_launch(const WCHAR *setup, PROCESS_INFORMATION *process)
{
    HANDLE guard = CreateFileW(setup, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (guard == INVALID_HANDLE_VALUE)
        return UPDATE_LAUNCH_FAILED;
    UpdateLaunch state = UPDATE_UNTRUSTED;
    if (same_publisher(setup, guard)) {
        Str cmd = {0};
        update_setup_cmd(&cmd, setup);
        STARTUPINFOW si = {sizeof si};
        state = cmd.p && CreateProcessW(setup, cmd.p, NULL, NULL, FALSE, 0, NULL, NULL, &si, process)
                    ? UPDATE_STARTED : UPDATE_LAUNCH_FAILED;
        str_free(&cmd);
    }
    CloseHandle(guard);
    return state;
}

bool http_fetch(const WCHAR *host, const WCHAR *path, const WCHAR *headers, DWORD *status,
                bool (*sink)(const void *data, DWORD n, void *ctx), void *ctx)
{
    *status = 0;
    if (!wh_load())
        return false;
    enum { BUF = 64 * 1024 };
    BYTE *buf = mem_alloc(BUF);
    Http h;
    bool ok = buf && http_get(&h, host, path, headers, true, status) && (*status == 200 || *status == 206);
    for (DWORD got = 0; ok;) {
        ok = WH.read(h.r, buf, BUF, &got) != 0;
        if (!ok || !got)
            break; /* failed, or the end */
        if (!sink(buf, got, ctx)) {
            ok = false; /* the caller has enough, or gave up */
            break;
        }
    }
    if (buf)
        http_close(&h);
    mem_free(buf);
    return ok;
}

/* this program's folder, ending in a backslash; 0 when it cannot be told */
static int own_dir(WCHAR *dir)
{
    DWORD n = GetModuleFileNameW(NULL, dir, MAX_PATH);
    if (n >= MAX_PATH)
        n = 0;
    while (n > 0 && dir[n - 1] != L'\\')
        n--;
    dir[n] = 0;
    return (int)n;
}

bool update_installed_copy(void)
{
    WCHAR com[MAX_PATH + 16];
    if (!own_dir(com))
        return false;
    lstrcatW(com, L"sniplite.com");
    return GetFileAttributesW(com) != INVALID_FILE_ATTRIBUTES;
}

void update_setup_cmd(Str *cmd, const WCHAR *setup)
{
    WCHAR arg[MAX_PATH + 8] = L"/D=";
    int n = own_dir(arg + 3);
    str_add_quoted(cmd, setup);
    str_add(cmd, L" /update");
    if (n > 1) {
        arg[3 + n - 1] = 0; /* without the last backslash */
        str_add(cmd, L" ");
        str_add_quoted(cmd, arg);
    }
}

int update_check_main(void)
{
    UpdateResult r;
    update_check(&r);
    if (r.state != UPD_NEWER)
        return EXIT_NOTHING;
    HWND d = ipc_find();
    if (d) {
        WCHAR *argv[2] = {L"_update", r.tag};
        Str reply = {0};
        ipc_call(d, 2, argv, &reply);
        str_free(&reply);
    }
    return EXIT_OK;
}
