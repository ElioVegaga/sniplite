/* Read and update sniplite.ini without rewriting unrelated lines. */
#include "ini.h"

enum { INI_MAX_BYTES = 1 << 20, LOCK_TIMEOUT_MS = 2500 };
enum { UTF8, UTF8_BOM, UTF16_LE, UTF16_BE, ANSI };

static void default_path(WCHAR *out, int cap)
{
    DWORD n = GetModuleFileNameW(NULL, out, (DWORD)cap);
    WCHAR *slash = n && n < (DWORD)cap ? wcsrchr(out, L'\\') : NULL;
    if (slash && (slash - out) + COUNTOF(L"\\sniplite.ini") <= cap)
        lstrcpyW(slash + 1, L"sniplite.ini");
    else
        out[0] = 0;
}

/* The EXE and CLI in the same folder share the opt-in location. Portable copies
 * use their adjacent INI until the user explicitly selects another directory. */
static bool absolute_dir(const WCHAR *p)
{
    return (p[0] && p[1] == L':' && p[2] == L'\\') || (p[0] == L'\\' && p[1] == L'\\');
}

static bool location_file(const WCHAR *base, WCHAR *out, bool create)
{
    DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", out, MAX_PATH);
    if (!n || n + COUNTOF(L"\\sniplite\\locations\\0000000000000000.path") > MAX_PATH)
        return false;
    const WCHAR *parts[] = {L"\\sniplite", L"\\locations"};
    for (int i = 0; i < COUNTOF(parts); ++i) {
        lstrcatW(out, parts[i]);
        if (create && !CreateDirectoryW(out, NULL) && GetLastError() != ERROR_ALREADY_EXISTS)
            return false;
    }
    WCHAR key[MAX_PATH];
    lstrcpyW(key, base);
    CharUpperBuffW(key, lstrlenW(key));
    uint64_t hash = 14695981039346656037ull;
    for (const WCHAR *p = key; *p; ++p)
        hash = (hash ^ *p) * 1099511628211ull;
    wsprintfW(out + lstrlenW(out), L"\\%08X%08X.path", (DWORD)(hash >> 32), (DWORD)hash);
    return true;
}

void ini_resolve(WCHAR *path, int cap)
{
    WCHAR file[MAX_PATH], dir[MAX_PATH];
    if (!*path || !location_file(path, file, false))
        return;
    HANDLE f = CreateFileW(file, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, 0, NULL);
    if (f == INVALID_HANDLE_VALUE)
        return;
    DWORD bytes = 0;
    bool ok = ReadFile(f, dir, sizeof dir, &bytes, NULL) && bytes >= 2 && bytes < sizeof dir && !(bytes & 1);
    CloseHandle(f);
    if (ok) dir[bytes / 2] = 0;
    if (ok && absolute_dir(dir) && lstrlenW(dir) == (int)(bytes / 2)) {
        int n = lstrlenW(dir);
        bool slash = dir[n - 1] != L'\\';
        if (n + (int)slash + COUNTOF(L"sniplite.ini") <= cap) {
            lstrcpyW(path, dir);
            lstrcpyW(path + n, slash ? L"\\sniplite.ini" : L"sniplite.ini");
        }
    }
}

void ini_path(WCHAR *out, int cap)
{
    default_path(out, cap);
    ini_resolve(out, cap);
}

static bool valid_text(const WCHAR *text, int n)
{
    for (int i = 0; i < n; i++) {
        WCHAR ch = text[i];
        if (!ch || IS_LOW_SURROGATE(ch))
            return false;
        if (IS_HIGH_SURROGATE(ch) && (++i == n || !IS_LOW_SURROGATE(text[i])))
            return false;
    }
    return true;
}

static bool decode(Ini *ini, BYTE *bytes, int size)
{
    int skip = 0;
    if (size >= 2 && ((bytes[0] == 0xff && bytes[1] == 0xfe) || (bytes[0] == 0xfe && bytes[1] == 0xff))) {
        if (size % 2)
            return false;
        ini->encoding = bytes[0] == 0xff ? UTF16_LE : UTF16_BE;
        ini->length = size / 2 - 1;
        ini->text = (WCHAR *)bytes; /* remove the BOM in place */
        for (int i = 0; i < ini->length; i++) {
            const BYTE *p = bytes + 2 + 2 * i;
            ini->text[i] = ini->encoding == UTF16_LE ? (WCHAR)(p[0] | (p[1] << 8))
                                                   : (WCHAR)((p[0] << 8) | p[1]);
        }
        ini->text[ini->length] = 0;
        return true;
    }
    if (size >= 3 && bytes[0] == 0xef && bytes[1] == 0xbb && bytes[2] == 0xbf)
        ini->encoding = UTF8_BOM, skip = 3;
    const char *text = (const char *)bytes + skip;
    size -= skip;
    if (!size) {
        ini->text = (WCHAR *)bytes;
        ini->text[0] = 0;
        return true;
    }
    UINT cp = CP_UTF8;
    const DWORD flags = MB_ERR_INVALID_CHARS;
    int n = MultiByteToWideChar(cp, flags, text, size, NULL, 0);
    if (!n && !skip && GetACP() != CP_UTF8) {
        /* Older editors may save an INI using the system code page. */
        ini->encoding = ANSI;
        cp = CP_ACP;
        n = MultiByteToWideChar(cp, flags, text, size, NULL, 0);
    }
    if (n <= 0)
        return false;
    WCHAR *wide = mem_alloc(((size_t)n + 1) * sizeof *wide);
    if (!wide || MultiByteToWideChar(cp, flags, text, size, wide, n) != n) {
        mem_free(wide);
        return false;
    }
    ini->text = wide;
    ini->length = n;
    return true;
}

/* A writer holds the snapshot while preparing the replacement. Deny in-place writes. */
static DWORD read_document(const WCHAR *path, Ini *ini, HANDLE *snapshot)
{
    *ini = (Ini){0};
    if (!path[0])
        return ERROR_INVALID_NAME;
    DWORD share = FILE_SHARE_READ | FILE_SHARE_DELETE | (snapshot ? 0 : FILE_SHARE_WRITE);
    HANDLE f = CreateFileW(path, GENERIC_READ, share, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE)
        return GetLastError();
    LARGE_INTEGER size;
    DWORD n = 0;
    BYTE *bytes = GetFileSizeEx(f, &size) && size.QuadPart >= 0 && size.QuadPart <= INI_MAX_BYTES
                      ? mem_alloc((size_t)size.QuadPart + sizeof(WCHAR))
                      : NULL;
    bool decoded = bytes && ReadFile(f, bytes, (DWORD)size.QuadPart, &n, NULL) && n == (DWORD)size.QuadPart &&
                   decode(ini, bytes, (int)n);
    if ((BYTE *)ini->text != bytes)
        mem_free(bytes);
    if (!decoded || !valid_text(ini->text, ini->length)) {
        ini_free(ini);
        CloseHandle(f);
        return ERROR_INVALID_DATA;
    }
    if (snapshot)
        *snapshot = f;
    else
        CloseHandle(f);
    return ERROR_SUCCESS;
}

bool ini_read(const WCHAR *path, Ini *ini) { return read_document(path, ini, NULL) == ERROR_SUCCESS; }

void ini_free(Ini *ini)
{
    mem_free(ini->text);
    *ini = (Ini){0};
}

static bool space(WCHAR ch) { return ch == L' ' || ch == L'\t'; }

static const WCHAR *trim_left(const WCHAR *p, const WCHAR *end)
{
    while (p < end && space(*p))
        p++;
    return p;
}

static const WCHAR *trim_right(const WCHAR *p, const WCHAR *end)
{
    while (end > p && space(end[-1]))
        end--;
    return end;
}

static const WCHAR *line_end(const WCHAR *p, const WCHAR *end)
{
    while (p < end && *p != L'\r' && *p != L'\n')
        p++;
    return p;
}

static const WCHAR *next_line(const WCHAR *p, const WCHAR *end)
{
    if (p < end && *p == L'\r')
        p++;
    return p < end && *p == L'\n' ? p + 1 : p;
}

static bool equal(const WCHAR *text, int n, const WCHAR *word)
{
    return n == lstrlenW(word) && CompareStringOrdinal(text, n, word, n, TRUE) == CSTR_EQUAL;
}

/* The name within a section header. A bracket in a value or comment is left alone. */
static const WCHAR *section_end(const WCHAR *p, const WCHAR *end)
{
    if (p < end && *p == L'[')
        for (p++; p < end; p++)
            if (*p == L']')
                return p;
    return NULL;
}

IniCursor ini_section(const Ini *ini)
{
    if (!ini->text)
        return (IniCursor){0};
    const WCHAR *end = ini->text + ini->length;
    for (const WCHAR *p = ini->text; p < end;) {
        const WCHAR *line = line_end(p, end);
        const WCHAR *start = trim_left(p, line);
        const WCHAR *close = section_end(start, line);
        p = next_line(line, end);
        if (close) {
            start = trim_left(start + 1, close);
            if (equal(start, (int)(trim_right(start, close) - start), L"sniplite"))
                return (IniCursor){p, end}; /* the first section with that name, as in the Windows profile API */
        }
    }
    return (IniCursor){NULL, end};
}

bool ini_next(IniCursor *cursor, IniEntry *entry)
{
    while (cursor->next && cursor->next < cursor->end) {
        const WCHAR *line = line_end(cursor->next, cursor->end);
        const WCHAR *start = trim_left(cursor->next, line);
        if (section_end(start, line))
            return false;
        cursor->next = next_line(line, cursor->end);
        if (start == line || *start == L';' || *start == L'#')
            continue;
        const WCHAR *eq = start;
        while (eq < line && *eq != L'=')
            eq++;
        if (eq == line || eq == start)
            continue;
        const WCHAR *raw = trim_left(eq + 1, line);
        const WCHAR *raw_end = trim_right(raw, line);
        const WCHAR *value = raw, *end = raw_end;
        if (end - value >= 2 && (*value == L'"' || *value == L'\'') && end[-1] == *value)
            value++, end--;
        *entry = (IniEntry){start, value, (int)(trim_right(start, eq) - start), (int)(end - value), raw, raw_end};
        return true;
    }
    return false;
}

bool ini_key_is(const IniEntry *entry, const WCHAR *key)
{
    return equal(entry->key, entry->key_length, key);
}

bool ini_value(const IniEntry *entry, WCHAR *out, int cap)
{
    if (entry->value_length >= cap) {
        out[0] = 0;
        return false;
    }
    memcpy(out, entry->value, (size_t)entry->value_length * sizeof *out);
    out[entry->value_length] = 0;
    return true;
}

bool ini_get(const Ini *ini, const WCHAR *key, WCHAR *out, int cap)
{
    IniCursor cursor = ini_section(ini);
    IniEntry entry;
    while (ini_next(&cursor, &entry))
        if (ini_key_is(&entry, key))
            return ini_value(&entry, out, cap);
    out[0] = 0;
    return false;
}

#if !defined(CONSOLE) && !defined(SETUP)
/* A separate installation has its own lock. Normalize the containing folder for drive
 * letter case and aliases such as a junction or an 8.3 path. */
static HANDLE lock_file(const WCHAR *path)
{
    const WCHAR *slash = wcsrchr(path, L'\\');
    if (!slash || slash - path >= MAX_PATH)
        return NULL;
    WCHAR dir[MAX_PATH], resolved[MAX_PATH * 2], name[64];
    int n = (int)(slash - path) + (slash == path + 2);
    memcpy(dir, path, (size_t)n * sizeof *dir);
    dir[n] = 0;
    HANDLE d = CreateFileW(dir, FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL,
                           OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, NULL);
    const WCHAR *key = dir;
    if (d != INVALID_HANDLE_VALUE) {
        DWORD length = GetFinalPathNameByHandleW(d, resolved, COUNTOF(resolved), FILE_NAME_NORMALIZED);
        if (length && length < COUNTOF(resolved))
            key = resolved;
        CloseHandle(d);
    }
    uint64_t hash = 14695981039346656037ull;
    for (const WCHAR *p = key; *p; p++) {
        WCHAR ch = *p;
        if (ch >= L'a' && ch <= L'z')
            ch -= L'a' - L'A';
        hash = (hash ^ ch) * 1099511628211ull;
    }
    wsprintfW(name, L"Global\\SnipLite.Ini.%08X%08X", (DWORD)(hash >> 32), (DWORD)hash);
    HANDLE lock = CreateMutexExW(NULL, name, 0, SYNCHRONIZE | MUTEX_MODIFY_STATE);
    if (lock) {
        DWORD result = WaitForSingleObject(lock, LOCK_TIMEOUT_MS);
        if (result == WAIT_OBJECT_0 || result == WAIT_ABANDONED)
            return lock;
        CloseHandle(lock);
    }
    return NULL;
}

/* Str is also used for best-effort UI text. Here a partial append must fail the update. */
static bool append(Str *out, const WCHAR *text, int n)
{
    if (n < 0 || n > INI_MAX_BYTES - out->n)
        return false;
    int old = out->n;
    str_addn(out, text, n);
    return out->n == old + n;
}

static bool add(Str *out, const WCHAR *text) { return append(out, text, lstrlenW(text)); }

static bool add_value(Str *out, const WCHAR *value, const IniEntry *old)
{
    int n = lstrlenW(value);
    if (wcschr(value, L'\n') || wcschr(value, L'\r'))
        return false;
    WCHAR quote = old && old->raw < old->value ? *old->raw : 0;
    if (n && (space(value[0]) || space(value[n - 1]) ||
              (n >= 2 && value[0] == value[n - 1] && (value[0] == L'\'' || value[0] == L'"'))) && !quote)
        quote = L'"';
    return (!quote || append(out, &quote, 1)) && append(out, value, n) && (!quote || append(out, &quote, 1));
}

static bool merge(const Ini *ini, const WCHAR *header, const IniEdit *edits, int count, Str *out)
{
    const WCHAR *text = ini->text ? ini->text : L"", *end = text + ini->length;
    const WCHAR *first_eol = line_end(text, end);
    const WCHAR *eol = first_eol == end || next_line(first_eol, end) - first_eol == 2 ? L"\r\n"
                       : *first_eol == L'\r'                                                        ? L"\r"
                                                                                                    : L"\n";
    const WCHAR *keep = text;
    uint64_t written = 0;
    IniCursor cursor = ini_section(ini);
    IniEntry entry;
    while (ini_next(&cursor, &entry)) {
        for (int i = 0; i < count; i++) {
            uint64_t bit = UINT64_C(1) << i;
            if ((written & bit) || !ini_key_is(&entry, edits[i].key))
                continue;
            written |= bit;
            int n = lstrlenW(edits[i].value);
            if (n != entry.value_length || memcmp(edits[i].value, entry.value, (size_t)n * sizeof(WCHAR))) {
                if (!append(out, keep, (int)(entry.raw - keep)) || !add_value(out, edits[i].value, &entry))
                    return false;
                keep = entry.raw_end;
            }
            break;
        }
    }
    const WCHAR *insert = cursor.next ? cursor.next : end;
    if (!append(out, keep, (int)(insert - keep)))
        return false;
    if (!cursor.next && (!ini->text || !ini->length) && !add(out, header))
        return false;
    bool need_eol = out->n && out->p[out->n - 1] != L'\n' && out->p[out->n - 1] != L'\r';
    if (!cursor.next) {
        if ((need_eol && !add(out, eol)) || !add(out, L"[sniplite]") || !add(out, eol))
            return false;
        need_eol = false;
    }
    for (int i = 0; i < count; i++) {
        if (written & (UINT64_C(1) << i))
            continue;
        if ((need_eol && !add(out, eol)) || !add(out, edits[i].key) || !add(out, L"=") ||
            !add_value(out, edits[i].value, NULL) || !add(out, eol))
            return false;
        need_eol = false;
    }
    return append(out, insert, (int)(end - insert));
}

static BYTE *encode(const Str *out, int encoding, DWORD *size)
{
    if (!valid_text(out->p, out->n))
        return NULL;
    if (encoding == UTF16_LE || encoding == UTF16_BE) {
        *size = 2 * ((DWORD)out->n + 1);
        BYTE *bytes = *size <= INI_MAX_BYTES ? mem_alloc(*size) : NULL;
        if (!bytes)
            return NULL;
        bool be = encoding == UTF16_BE;
        bytes[be] = 0xff;
        bytes[!be] = 0xfe;
        for (int i = 0; i < out->n; i++) {
            bytes[2 + 2 * i + be] = (BYTE)out->p[i];
            bytes[2 + 2 * i + !be] = (BYTE)(out->p[i] >> 8);
        }
        return bytes;
    }
    BOOL used_default = FALSE;
    int n = 0;
    if (encoding == ANSI) {
        n = WideCharToMultiByte(CP_ACP, WC_NO_BEST_FIT_CHARS, out->p, out->n, NULL, 0, NULL, &used_default);
        if (n <= 0 || used_default)
            encoding = UTF8_BOM; /* new characters cannot be stored faithfully in the old code page */
    }
    int bom = encoding == UTF8_BOM ? 3 : 0;
    UINT cp = encoding == ANSI ? CP_ACP : CP_UTF8;
    DWORD flags = encoding == ANSI ? WC_NO_BEST_FIT_CHARS : WC_ERR_INVALID_CHARS;
    if (cp != CP_ACP)
        n = WideCharToMultiByte(cp, flags, out->p, out->n, NULL, 0, NULL, NULL);
    if (n <= 0 || n > INI_MAX_BYTES - bom)
        return NULL;
    *size = (DWORD)(n + bom);
    BYTE *bytes = mem_alloc(*size);
    if (bytes && WideCharToMultiByte(cp, flags, out->p, out->n, (char *)bytes + bom, n, NULL, NULL) != n) {
        mem_free(bytes);
        return NULL;
    }
    if (bytes && bom)
        memcpy(bytes, "\xef\xbb\xbf", 3);
    return bytes;
}

/* An external editor may rename its own replacement while our snapshot is open. */
static bool still_current(const WCHAR *path, HANDLE snapshot)
{
    HANDLE f = CreateFileW(path, FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_DELETE, NULL,
                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE)
        return false;
    BY_HANDLE_FILE_INFORMATION old, now;
    bool same = GetFileInformationByHandle(snapshot, &old) && GetFileInformationByHandle(f, &now) &&
                old.dwVolumeSerialNumber == now.dwVolumeSerialNumber && old.nFileIndexHigh == now.nFileIndexHigh &&
                old.nFileIndexLow == now.nFileIndexLow;
    CloseHandle(f);
    return same;
}

static bool publish(const WCHAR *path, HANDLE *snapshot, const BYTE *bytes, DWORD size, bool *busy)
{
    /* CREATE_NEW avoids touching a file left by another writer. Renaming beside the original
     * keeps the commit on the same filesystem. Keep the name no longer than sniplite.ini. */
    WCHAR temp[MAX_PATH];
    int dir = (int)(wcsrchr(path, L'\\') - path) + 1;
    if (dir > COUNTOF(temp) - COUNTOF(L"S0000000.tmp"))
        return false;
    memcpy(temp, path, (size_t)dir * sizeof *temp);
    static volatile LONG serial;
    HANDLE f = INVALID_HANDLE_VALUE;
    for (int i = 0; i < 8; i++) {
        DWORD nonce = GetCurrentProcessId() * 16777619u + (DWORD)InterlockedIncrement(&serial);
        wsprintfW(temp + dir, L"S%07X.tmp", nonce & 0x0fffffffu);
        f = CreateFileW(temp, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
        if (f != INVALID_HANDLE_VALUE)
            break;
        if (GetLastError() != ERROR_FILE_EXISTS)
            return false;
    }
    if (f == INVALID_HANDLE_VALUE)
        return false;
    DWORD written = 0;
    bool ok = WriteFile(f, bytes, size, &written, NULL) && written == size && FlushFileBuffers(f);
    CloseHandle(f);
    bool exists = *snapshot != INVALID_HANDLE_VALUE;
    if (exists) {
        ok = ok && still_current(path, *snapshot);
        /* MoveFileEx cannot replace a destination that we still hold open. The writer
         * lock stays held until after the rename. */
        CloseHandle(*snapshot);
        *snapshot = INVALID_HANDLE_VALUE;
    }
    if (ok && !MoveFileExW(temp, path, MOVEFILE_WRITE_THROUGH | (exists ? MOVEFILE_REPLACE_EXISTING : 0))) {
        DWORD error = GetLastError();
        if (busy)
            *busy = error == ERROR_SHARING_VIOLATION || error == ERROR_ACCESS_DENIED;
        ok = false;
    }
    if (!ok)
        DeleteFileW(temp);
    return ok;
}

static bool update_once(const WCHAR *path, const WCHAR *header, const IniEdit *edits, int count, bool create_only, bool *busy)
{
    if (count < 1 || count > INI_MAX_EDITS || lstrlenW(path) >= MAX_PATH)
        return false;
    HANDLE snapshot = INVALID_HANDLE_VALUE;
    Ini ini;
    DWORD status = read_document(path, &ini, &snapshot);
    bool ok = create_only && status == ERROR_SUCCESS;
    if (!ok && (status == ERROR_SUCCESS || status == ERROR_FILE_NOT_FOUND)) {
        Str out = {0};
        if (merge(&ini, header, edits, count, &out)) {
            ok = ini.length == out.n && !memcmp(ini.text, out.p, (size_t)out.n * sizeof *out.p);
            if (!ok) {
                DWORD size;
                BYTE *bytes = encode(&out, ini.encoding, &size);
                ok = bytes && publish(path, &snapshot, bytes, size, busy);
                mem_free(bytes);
            }
        }
        str_free(&out);
    }
    if (snapshot != INVALID_HANDLE_VALUE)
        CloseHandle(snapshot);
    ini_free(&ini);
    return ok;
}

/* Even a reader that shares deletion can briefly block replacement on Windows.
 * Merge again on a rename collision so a concurrent external edit is preserved. */
static bool update_locked(const WCHAR *path, const WCHAR *header, const IniEdit *edits, int count, bool create_only)
{
    for (unsigned attempt = 0; ; ++attempt) {
        bool busy = false;
        if (update_once(path, header, edits, count, create_only, &busy))
            return true;
        if (!busy || attempt == 3)
            return false;
        Sleep(10);
    }
}

static void unlock(HANDLE h)
{
    if (h) {
        ReleaseMutex(h);
        CloseHandle(h);
    }
}

bool ini_update(const WCHAR *path, const WCHAR *header, const IniEdit *edits, int count, bool create_only)
{
    HANDLE lock = lock_file(path);
    bool ok = lock && update_locked(path, header, edits, count, create_only);
    unlock(lock);
    return ok;
}

/* Serialize choosing a location with resolving it for a write. Copies sharing
 * a custom folder also take its existing INI lock before writing there. */
bool ini_update_active(const WCHAR *header, const IniEdit *edits, int count, bool create_only)
{
    WCHAR base[MAX_PATH], target[MAX_PATH];
    default_path(base, COUNTOF(base));
    HANDLE lock = lock_file(base);
    if (!lock)
        return false;
    lstrcpyW(target, base);
    ini_resolve(target, COUNTOF(target));
    bool ok = !lstrcmpiW(base, target) ? update_locked(base, header, edits, count, create_only)
                                       : ini_update(target, header, edits, count, create_only);
    unlock(lock);
    return ok;
}

/* Publish a complete copy before switching the location. Never replace an
 * existing destination. A pre-existing valid INI is a configuration to adopt. */
static bool prepare_location(const WCHAR *source, const WCHAR *dest)
{
    Ini ini;
    DWORD status = read_document(dest, &ini, NULL);
    if (status == ERROR_SUCCESS) {
        ini_free(&ini);
        HANDLE f = CreateFileW(dest, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                               NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
        if (f == INVALID_HANDLE_VALUE)
            return false;
        CloseHandle(f);
        return true;
    }
    if (status != ERROR_FILE_NOT_FOUND)
        return false;
    HANDLE snapshot = INVALID_HANDLE_VALUE, absent = INVALID_HANDLE_VALUE;
    status = read_document(source, &ini, &snapshot);
    if (status == ERROR_FILE_NOT_FOUND) {
        static const BYTE empty[] = "[sniplite]\r\n";
        return publish(dest, &absent, empty, sizeof empty - 1, NULL);
    }
    if (status != ERROR_SUCCESS)
        return false;
    ini_free(&ini);
    LARGE_INTEGER zero = {0}, size;
    DWORD got;
    BYTE *raw = GetFileSizeEx(snapshot, &size) && size.QuadPart <= INI_MAX_BYTES ? mem_alloc((size_t)size.QuadPart + 1) : NULL;
    bool ok = raw && SetFilePointerEx(snapshot, zero, NULL, FILE_BEGIN) &&
              ReadFile(snapshot, raw, size.LowPart, &got, NULL) && got == size.LowPart &&
              publish(dest, &absent, raw, got, NULL);
    mem_free(raw);
    CloseHandle(snapshot);
    return ok;
}

bool ini_use_dir(const WCHAR *dir)
{
    WCHAR base[MAX_PATH], current[MAX_PATH], dest[MAX_PATH];
    int n = lstrlenW(dir);
    if (!absolute_dir(dir) || n + COUNTOF(L"\\sniplite.ini") - (dir[n - 1] == L'\\') > COUNTOF(dest))
        return false;
    lstrcpyW(dest, dir);
    lstrcatW(dest, dir[n - 1] == L'\\' ? L"sniplite.ini" : L"\\sniplite.ini");
    default_path(base, COUNTOF(base));
    HANDLE lock = lock_file(base);
    if (!lock)
        return false;
    lstrcpyW(current, base);
    ini_resolve(current, COUNTOF(current));
    bool ok = !lstrcmpiW(current, dest);
    if (!ok) {
        HANDLE from = lock_file(current);
        HANDLE to = from ? lock_file(dest) : NULL;
        WCHAR file[MAX_PATH];
        ok = to && prepare_location(current, dest) && location_file(base, file, true);
        if (ok && !lstrcmpiW(base, dest)) {
            ok = DeleteFileW(file) || GetLastError() == ERROR_FILE_NOT_FOUND;
        } else if (ok) {
            HANDLE old = CreateFileW(file, FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_DELETE,
                                     NULL, OPEN_EXISTING, 0, NULL);
            ok = (old != INVALID_HANDLE_VALUE || GetLastError() == ERROR_FILE_NOT_FOUND) &&
                 publish(file, &old, (const BYTE *)dir, (DWORD)n * sizeof(WCHAR), NULL);
            if (old != INVALID_HANDLE_VALUE)
                CloseHandle(old);
        }
        unlock(to);
        unlock(from);
    }
    unlock(lock);
    return ok;
}
#endif
