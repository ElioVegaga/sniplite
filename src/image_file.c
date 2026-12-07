/* Keep a failed encode away from the destination, including when overwriting
 * an image. A quick capture publishes its name only after it has an image. */
#include "image.h"

bool image_encode_file(const WCHAR *temporary, const uint32_t *px, int stride, int w, int h, const WCHAR *path);

enum { TEMP_PATH_CAP = MAX_PATH * 2 + 40 };

static bool encode_temp(const WCHAR *path, const uint32_t *px, int stride, int w, int h, WCHAR temporary[TEMP_PATH_CAP])
{
    if (!path || !*path || !px || w <= 0 || h <= 0 || stride < w || (int64_t)w * h > (1 << 28))
        return false;
    WCHAR absolute[TEMP_PATH_CAP], *name = NULL;
    DWORD length = GetFullPathNameW(path, COUNTOF(absolute), absolute, &name);
    if (!length || length >= COUNTOF(absolute) || !name || !*name)
        return false;

    const WCHAR *directory = absolute, *prefix = L"";
    if (name - directory > MAX_PATH - 32 && (directory[0] != L'\\' || directory[1] != L'\\' ||
                                             (directory[2] != L'?' && directory[2] != L'.'))) {
        if (directory[0] == L'\\' && directory[1] == L'\\') {
            prefix = L"\\\\?\\UNC\\";
            directory += 2;
        } else {
            prefix = L"\\\\?\\";
        }
    }
    int start = lstrlenW(prefix), count = (int)(name - directory);
    if (start + count > TEMP_PATH_CAP - 32)
        return false;
    lstrcpyW(temporary, prefix);
    memcpy(temporary + start, directory, (size_t)count * sizeof *temporary);
    WCHAR *leaf = temporary + start + count;
    static volatile LONG serial;
    for (int i = 0; i < 8; ++i) {
        DWORD number = (DWORD)InterlockedIncrement(&serial);
        wsprintfW(leaf, L"~sniplite-%08lx-%08lx.tmp", GetCurrentProcessId(), number);
        HANDLE f = CreateFileW(temporary, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
        if (f == INVALID_HANDLE_VALUE) {
            DWORD error = GetLastError();
            if (error == ERROR_ALREADY_EXISTS || error == ERROR_FILE_EXISTS)
                continue;
            return false;
        }
        CloseHandle(f);
        if (image_encode_file(temporary, px, stride, w, h, path))
            return true;
        DeleteFileW(temporary);
        return false;
    }
    return false;
}

bool image_save(const WCHAR *path, const uint32_t *px, int stride, int w, int h)
{
    WCHAR temporary[TEMP_PATH_CAP];
    if (!encode_temp(path, px, stride, w, h, temporary))
        return false;
    if (MoveFileExW(temporary, path, MOVEFILE_REPLACE_EXISTING))
        return true;
    DeleteFileW(temporary);
    return false;
}

bool image_save_next_png(WCHAR *path, int cap, const uint32_t *px, int stride, int w, int h)
{
    int length = lstrlenW(path);
    if (length < 4 || length + 3 >= cap || !arg_eq(path + length - 4, L".png"))
        return false;
    WCHAR temporary[TEMP_PATH_CAP];
    if (!encode_temp(path, px, stride, w, h, temporary))
        return false;
    for (int i = 1; i <= 99; ++i) {
        if (i > 1)
            wsprintfW(path + length - 4, L"_%d.png", i);
        if (MoveFileExW(temporary, path, 0))
            return true;
        DWORD error = GetLastError();
        if (error != ERROR_ALREADY_EXISTS && error != ERROR_FILE_EXISTS)
            break;
    }
    DeleteFileW(temporary);
    return false;
}
