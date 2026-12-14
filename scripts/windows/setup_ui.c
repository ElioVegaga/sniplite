/*
 * setup_ui.c
 *
 * The original sniplite dialog in front of the NSIS file transaction.
 * Both silent and interactive installs accept the original folder option.
 */

#define COBJMACROS
#define UNICODE
#define _UNICODE
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <stdint.h>
#include <stdbool.h>

enum { ZH, TW, EN, JA, KO, FR, DE, ES, LANG_COUNT };
enum { TITLE = 100, SUB, PATH_LABEL, AUTOSTART, OCR, BROWSE };
enum { MAX_DIR = 199 };

/* Localization shared with the 1.x installer, including its dialog fonts. */
#define X(key, zh, tw, en, ja, ko, fr, de, es) \
    static const WCHAR *const key[LANG_COUNT] = {L##zh, L##tw, L##en, L##ja, L##ko, L##fr, L##de, L##es};
X(FONT, "Microsoft YaHei UI", "Microsoft JhengHei UI", "Segoe UI", "Yu Gothic UI", "Malgun Gothic", "Segoe UI",
  "Segoe UI", "Segoe UI")
X(S_CAPTION,
  "安装 sniplite", "安裝 sniplite", "Install sniplite", "sniplite のインストール", "sniplite 설치",
  "Installer sniplite", "sniplite installieren", "Instalar sniplite")
X(S_SUB,
  "极度轻量的快速截图贴图工具", "極度輕量的快速截圖貼圖工具", "A tiny, fast screenshot and pin tool",
  "超軽量で高速なスクリーンショット＆ピン留めツール", "아주 가볍고 빠른 화면 캡처, 고정 도구",
  "Captures et épingles, ultralégères et rapides", "Winzig und schnell: Screenshots und Pins",
  "Capturar y fijar, rápido y ultraligero")
X(S_PATH,
  "安装到 %s", "安裝到 %s", "Install to %s", "インストール先：%s", "설치 위치: %s", "Installer dans %s",
  "Installieren in %s", "Instalar en %s")
X(S_BROWSE,
  "更改位置…", "變更位置…", "Change folder…", "場所を変更…", "위치 변경…", "Changer le dossier…",
  "Ordner ändern…", "Cambiar carpeta…")
X(S_AUTOSTART,
  "开机启动", "開機啟動", "Start with Windows", "Windows 起動時に実行", "Windows 시작 시 실행",
  "Lancer au démarrage", "Mit Windows starten", "Iniciar con Windows")
X(S_OCR,
  "同时安装文字识别模块（另下载 12 MB）", "同時安裝文字辨識模組（另下載 12 MB）", "Also install text recognition (12 MB download)",
  "文字認識モジュールも導入 (12 MB ダウンロード)", "텍스트 인식 모듈도 설치 (12 MB 다운로드)",
  "Installer aussi la reconnaissance de texte (12 Mo)", "Texterkennung mitinstallieren (12 MB Download)",
  "Instalar también el reconocimiento de texto (12 MB)")
X(S_INSTALL, "安装", "安裝", "Install", "インストール", "설치", "Installer", "Installieren", "Instalar")
X(S_CANCEL, "取消", "取消", "Cancel", "キャンセル", "취소", "Annuler", "Abbrechen", "Cancelar")
X(S_DONE_OWN,
  "装好了，sniplite 已在后台运行。", "裝好了，sniplite 已在背景執行。",
  "Done. sniplite is running in the background.", "完了しました。sniplite はバックグラウンドで実行中です。",
  "설치 완료. sniplite가 백그라운드에서 실행 중입니다.", "C'est prêt. sniplite tourne en arrière-plan.",
  "Fertig. sniplite läuft im Hintergrund.", "Listo. sniplite se ejecuta en segundo plano.")
X(S_DONE,
  "装好了，按 F1 截图，按 F3 贴图。", "裝好了，按 F1 截圖，按 F3 貼圖。",
  "Done. Press F1 to capture, F3 to pin.", "完了しました。F1 でキャプチャ、F3 でピン留めできます。",
  "설치 완료. 캡처는 F1, 고정은 F3입니다.", "C'est prêt. F1 pour capturer, F3 pour épingler.",
  "Fertig. F1 zum Aufnehmen, F3 zum Anheften.", "Listo. F1 para capturar, F3 para fijar.")
X(S_FINISH, "完成", "完成", "Finish", "完了", "완료", "Terminer", "Fertig", "Finalizar")
X(S_FAILED,
  "安装失败：无法写入程序文件。", "安裝失敗：無法寫入程式檔案。",
  "Install failed: cannot write the program files.",
  "インストールに失敗しました。プログラムファイルを書き込めません。",
  "설치 실패: 프로그램 파일을 쓸 수 없습니다.",
  "Échec de l'installation : impossible d'écrire les fichiers du programme.",
  "Installation fehlgeschlagen: Programmdateien lassen sich nicht schreiben.",
  "Error al instalar: no se pueden escribir los archivos del programa.")
X(S_BUSY,
  "sniplite 正在使用中。请先保存当前工作，结束截图、贴图或录屏后重试。",
  "sniplite 正在使用中。請先儲存目前的工作，結束擷取、貼圖或錄影後再試。",
  "sniplite is busy. Save your changes and finish any captures, pins or recordings, then try again.",
  "sniplite は使用中です。変更を保存し、キャプチャやピン留め、録画を終了してからやり直してください。",
  "sniplite가 사용 중입니다. 변경 내용을 저장하고 캡처, 고정 또는 녹화를 마친 후 다시 시도하세요.",
  "sniplite est occupé. Enregistrez vos modifications et terminez les captures, épinglages ou enregistrements, puis réessayez.",
  "sniplite ist beschäftigt. Speichern Sie Ihre Änderungen und beenden Sie Aufnahmen und angeheftete Bilder. Versuchen Sie es erneut.",
  "sniplite está ocupado. Guarda los cambios y termina las capturas, las imágenes fijadas o las grabaciones antes de volver a intentarlo.")
X(S_WARN_LINKS,
  "sniplite 已安装，但部分快捷方式无法更新。",
  "sniplite 已安裝，但部分捷徑無法更新。",
  "sniplite was installed, but some shortcuts could not be updated.",
  "sniplite はインストールされましたが、一部のショートカットを更新できませんでした。",
  "sniplite를 설치했지만 일부 바로 가기를 업데이트하지 못했습니다.",
  "sniplite a été installé, mais certains raccourcis n’ont pas pu être mis à jour.",
  "sniplite wurde installiert, aber einige Verknüpfungen konnten nicht aktualisiert werden.",
  "sniplite se instaló, pero no se pudieron actualizar algunos accesos directos.")
X(S_WARN_START,
  "请从安装目录手动启动 sniplite。",
  "請從安裝目錄手動啟動 sniplite。",
  "Start sniplite manually from the installation folder.",
  "インストール先のフォルダーから sniplite を手動で起動してください。",
  "설치 폴더에서 sniplite를 직접 실행하세요.",
  "Lancez sniplite manuellement depuis le dossier d’installation.",
  "Starten Sie sniplite manuell aus dem Installationsordner.",
  "Inicia sniplite manualmente desde la carpeta de instalación.")
#undef X

/* Only the leading fields of NSIS's extra_parameters ABI are needed. */
typedef struct {
    void *flags;
    int (WINAPI *execute)(int, HWND);
} PluginAPI;

typedef struct {
    const PluginAPI *api;
    int callback;
    WCHAR *vars;
    int length;
    int lang;
    WCHAR dir[MAX_PATH];
    HFONT title;
    HICON icon, small;
    bool fixed, done, busy;
} Setup;

#define VAR(i) (s->vars + (i) * s->length)
#define T(key) key[s->lang]

static bool settings_path(const WCHAR *dir, WCHAR *path) {
    wsprintfW(path, L"%s\\sniplite.ini", dir);
    WCHAR marker[MAX_PATH], key[MAX_PATH];
    DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", marker, MAX_PATH);
    if (n && n + ARRAYSIZE(L"\\sniplite\\locations\\0000000000000000.path") <= MAX_PATH) {
        lstrcpyW(key, path);
        CharUpperBuffW(key, lstrlenW(key));
        uint64_t hash = 14695981039346656037ull;
        for (const WCHAR *p = key; *p; ++p) hash = (hash ^ *p) * 1099511628211ull;
        wsprintfW(marker + n, L"\\sniplite\\locations\\%08X%08X.path", (DWORD)(hash >> 32), (DWORD)hash);
        HANDLE file = CreateFileW(marker, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, NULL,
                                  OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
        if (file != INVALID_HANDLE_VALUE) {
            DWORD bytes;
            if (ReadFile(file, key, sizeof key, &bytes, NULL) && bytes >= 6 && !(bytes & 1) &&
                bytes / 2 + ARRAYSIZE(L"\\sniplite.ini") <= MAX_PATH) {
                key[bytes / 2] = 0;
                if (key[1] == ':' && key[2] == '\\' && lstrlenW(key) == (int)bytes / 2)
                    wsprintfW(path, L"%s%ssniplite.ini", key, key[bytes / 2 - 1] == '\\' ? L"" : L"\\");
            }
            CloseHandle(file);
        }
    }
    return GetFileAttributesW(path) != INVALID_FILE_ATTRIBUTES;
}

static int language(const WCHAR *dir) {
    static const WCHAR *const codes[] = {L"zh-CN", L"zh-TW", L"en", L"ja", L"ko", L"fr", L"de", L"es"};
    WCHAR path[MAX_PATH], value[16];
    if (settings_path(dir, path) &&
        GetPrivateProfileStringW(L"sniplite", L"lang", L"", value, ARRAYSIZE(value), path))
        for (int i = 0; i < LANG_COUNT; i++) if (!lstrcmpiW(codes[i], value)) return i;

    LANGID lang = GetUserDefaultUILanguage();
    switch (PRIMARYLANGID(lang)) {
    case LANG_CHINESE:
        return SUBLANGID(lang) == SUBLANG_CHINESE_TRADITIONAL || SUBLANGID(lang) == SUBLANG_CHINESE_HONGKONG ||
               SUBLANGID(lang) == SUBLANG_CHINESE_MACAU ? TW : ZH;
    case LANG_JAPANESE: return JA;
    case LANG_KOREAN: return KO;
    case LANG_FRENCH: return FR;
    case LANG_GERMAN: return DE;
    case LANG_SPANISH: return ES;
    default: return EN;
    }
}

static void show_folder(HWND h, Setup *s) {
    WCHAR line[MAX_PATH + 64];
    wsprintfW(line, T(S_PATH), s->dir);
    SetDlgItemTextW(h, PATH_LABEL, line);
}

static void browse(HWND h, Setup *s) {
    IFileOpenDialog *dialog;
    if (FAILED(CoCreateInstance(&CLSID_FileOpenDialog, NULL, CLSCTX_INPROC_SERVER, &IID_IFileOpenDialog,
                                (void **)&dialog))) return;
    DWORD options = 0;
    IFileOpenDialog_GetOptions(dialog, &options);
    IFileOpenDialog_SetOptions(dialog, options | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM);
    IShellItem *item;
    if (SUCCEEDED(IFileOpenDialog_Show(dialog, h)) && SUCCEEDED(IFileOpenDialog_GetResult(dialog, &item))) {
        WCHAR *path;
        if (SUCCEEDED(IShellItem_GetDisplayName(item, SIGDN_FILESYSPATH, &path))) {
            int n = lstrlenW(path);
            while (n && path[n - 1] == '\\') path[--n] = 0;
            const WCHAR *name = wcsrchr(path, '\\');
            const WCHAR *suffix = name && !lstrcmpiW(name + 1, L"sniplite") ? L"" : L"\\sniplite";
            if (n >= 2 && path[1] == ':' && n + lstrlenW(suffix) <= MAX_DIR) {
                wsprintfW(s->dir, L"%s%s", path, suffix);
                show_folder(h, s);
            } else {
                MessageBoxW(h, T(S_FAILED), T(S_CAPTION), MB_OK | MB_ICONWARNING);
            }
            CoTaskMemFree(path);
        }
        IShellItem_Release(item);
    }
    IFileOpenDialog_Release(dialog);
}

/* Positions are the original dialog units. Windows scales them for the active
 * language's typeface and the user's DPI, including checkmarks and tab stops. */
static HWND control(HWND h, int id, const WCHAR *text, DWORD flags, int x, int y, int w, int height) {
    RECT r = {x, y, w, height};
    MapDialogRect(h, &r);
    HWND child = CreateWindowExW(0, flags & WS_TABSTOP ? L"BUTTON" : L"STATIC", text,
                                 WS_CHILD | WS_VISIBLE | flags, r.left, r.top, r.right, r.bottom,
                                 h, (HMENU)(INT_PTR)id, GetModuleHandleW(NULL), NULL);
    SendMessageW(child, WM_SETFONT, SendMessageW(h, WM_GETFONT, 0, 0), FALSE);
    return child;
}

static INT_PTR CALLBACK dialog_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    Setup *s = (Setup *)GetWindowLongPtrW(h, DWLP_USER);
    if (msg == WM_INITDIALOG) {
        s = (Setup *)lp;
        SetWindowLongPtrW(h, DWLP_USER, lp);
        SetWindowTextW(h, T(S_CAPTION));
        WCHAR file[MAX_PATH], title[64];
        if (GetModuleFileNameW(NULL, file, MAX_PATH) < MAX_PATH &&
            ExtractIconExW(file, 0, &s->icon, &s->small, 1) && s->icon && s->small) {
            SendMessageW(h, WM_SETICON, ICON_BIG, (LPARAM)s->icon);
            SendMessageW(h, WM_SETICON, ICON_SMALL, (LPARAM)s->small);
            SendMessageW(control(h, -1, NULL, SS_ICON, 12, 12, 20, 20), STM_SETICON, (WPARAM)s->icon, 0);
        }
        lstrcpyW(title, L"sniplite ");
        lstrcpynW(title + 9, VAR(2), ARRAYSIZE(title) - 9);
        HWND heading = control(h, TITLE, title, 0, 42, 11, 180, 14);
        LOGFONTW font;
        if (GetObjectW((HFONT)SendMessageW(h, WM_GETFONT, 0, 0), sizeof font, &font)) {
            font.lfHeight = font.lfHeight * 4 / 3;
            font.lfWeight = FW_SEMIBOLD;
            s->title = CreateFontIndirectW(&font);
            if (s->title) SendMessageW(heading, WM_SETFONT, (WPARAM)s->title, FALSE);
        }
        control(h, SUB, T(S_SUB), 0, 42, 27, 186, 10);
        control(h, PATH_LABEL, NULL, SS_EDITCONTROL | SS_NOPREFIX, 12, 46, 214, 27);
        show_folder(h, s);
        control(h, AUTOSTART, T(S_AUTOSTART), WS_TABSTOP | BS_AUTOCHECKBOX, 12, 74, 214, 12);
        CheckDlgButton(h, AUTOSTART, *VAR(4) == '1' ? BST_CHECKED : BST_UNCHECKED);
        control(h, OCR, T(S_OCR), WS_TABSTOP | BS_AUTOCHECKBOX, 12, 89, 214, 12);
        if (!s->fixed) control(h, BROWSE, T(S_BROWSE), WS_TABSTOP, 12, 106, 84, 15);
        control(h, IDOK, T(S_INSTALL), WS_TABSTOP | BS_DEFPUSHBUTTON, 118, 106, 54, 15);
        control(h, IDCANCEL, T(S_CANCEL), WS_TABSTOP, 176, 106, 54, 15);
        SendMessageW(h, DM_SETDEFID, IDOK, 0);
        SetFocus(GetDlgItem(h, AUTOSTART));
        SetForegroundWindow(h);
        return FALSE;
    }
    if (!s) return FALSE;
    if (msg == WM_CLOSE || (msg == WM_COMMAND && LOWORD(wp) == IDCANCEL)) {
        if (!s->busy) EndDialog(h, s->done);
        return TRUE;
    }
    if (msg != WM_COMMAND || s->busy) return FALSE;
    if (LOWORD(wp) == BROWSE && !s->fixed && !s->done) {
        browse(h, s);
        return TRUE;
    }
    if (LOWORD(wp) != IDOK) return FALSE;
    if (s->done) {
        EndDialog(h, TRUE);
        return TRUE;
    }
    s->busy = true;
    EnableWindow(h, FALSE);
    HCURSOR previous = SetCursor(LoadCursorW(NULL, IDC_WAIT));
    lstrcpyW(VAR(1), s->dir);
    lstrcpyW(VAR(4), IsDlgButtonChecked(h, AUTOSTART) == BST_CHECKED ? L"1" : L"0");
    lstrcpyW(VAR(5), IsDlgButtonChecked(h, OCR) == BST_CHECKED ? L"1" : L"0");
    /* ExecuteCodeSegment uses a zero-based address, GetFunctionAddress one-based. */
    s->done = s->api->execute(s->callback - 1, NULL) == 0 && *VAR(0) == '1';
    SetCursor(previous);
    EnableWindow(h, TRUE);
    s->busy = false;
    if (s->done) {
        WCHAR ini[MAX_PATH];
        SetDlgItemTextW(h, PATH_LABEL, settings_path(s->dir, ini) ? T(S_DONE_OWN) : T(S_DONE));
        ShowWindow(GetDlgItem(h, AUTOSTART), SW_HIDE);
        ShowWindow(GetDlgItem(h, OCR), SW_HIDE);
        ShowWindow(GetDlgItem(h, BROWSE), SW_HIDE);
        ShowWindow(GetDlgItem(h, IDCANCEL), SW_HIDE);
        SetDlgItemTextW(h, IDOK, T(S_FINISH));
        bool links = *VAR(6) == '1', start = *VAR(7) == '1';
        if (links || start) {
            WCHAR warning[256];
            wsprintfW(warning, L"%s%s%s", links ? T(S_WARN_LINKS) : L"", links && start ? L"\r\n" : L"",
                      start ? T(S_WARN_START) : L"");
            MessageBoxW(h, warning, T(S_CAPTION), MB_OK | MB_ICONWARNING);
        }
    } else if (*VAR(8) == '1') {
        MessageBoxW(h, T(S_BUSY), T(S_CAPTION), MB_OK | MB_ICONWARNING | MB_TOPMOST);
    } else {
        MessageBoxW(h, T(S_FAILED), T(S_CAPTION), MB_OK | MB_ICONERROR);
    }
    SetFocus(GetDlgItem(h, IDOK));
    return TRUE;
}

/* NSIS consumes a trailing /D= with unquoted spaces itself, but can
 * silently drop a quoted argument. Read the final Windows argument before
 * a fresh install. Never use it to redirect an existing installation. */
__declspec(dllexport) void __cdecl Destination(HWND parent, int length, WCHAR *vars, void *stack, const PluginAPI *api) {
    (void)parent; (void)stack; (void)api;
    int count = 0;
    WCHAR **args = CommandLineToArgvW(GetCommandLineW(), &count);
    if (!args || count < 1) {
        *vars = 0;
        LocalFree(args);
        return;
    }
    const WCHAR *last = args[count - 1];
    if (count > 1 && last[0] == L'/' && (last[1] == L'D' || last[1] == L'd') && last[2] == L'=') {
        const WCHAR *dir = last + 3;
        int n = lstrlenW(dir);
        if (n <= MAX_DIR && n < length) lstrcpyW(vars, dir);
        else *vars = 0;
    }
    LocalFree(args);
}

/* NSIS stores $0..$9 in consecutive fixed-length Unicode strings. The plugin
 * owns no installation state and never handles the executable payload. */
__declspec(dllexport) void __cdecl Show(HWND parent, int length, WCHAR *vars, void *stack, const PluginAPI *api) {
    (void)stack;
    Setup state = {.api = api, .length = length, .vars = vars};
    Setup *s = &state;
    s->callback = _wtoi(VAR(0));
    lstrcpyW(VAR(0), L"0");
    if (s->callback <= 0 || length < MAX_PATH || lstrlenW(VAR(1)) > MAX_DIR) return;
    s->fixed = *VAR(3) != 0;
    lstrcpyW(s->dir, VAR(1));
    s->lang = language(s->dir);
    struct {
        DLGTEMPLATE header;
        WORD menu, window_class, title, points;
        WCHAR face[LF_FACESIZE];
    } dialog = {
        .header = {.style = DS_SETFONT | DS_MODALFRAME | DS_CENTER | WS_POPUP | WS_CAPTION | WS_SYSMENU,
                   .dwExtendedStyle = WS_EX_APPWINDOW, .cx = 236, .cy = 127},
        .points = 9,
    };
    lstrcpynW(dialog.face, T(FONT), LF_FACESIZE);
    HRESULT hr = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    INT_PTR result = DialogBoxIndirectParamW(GetModuleHandleW(NULL), &dialog.header, parent, dialog_proc, (LPARAM)s);
    if (SUCCEEDED(hr)) CoUninitialize();
    if (s->icon) DestroyIcon(s->icon);
    if (s->small) DestroyIcon(s->small);
    if (s->title) DeleteObject(s->title);
    lstrcpyW(VAR(0), result == TRUE ? L"1" : L"0");
}
