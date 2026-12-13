Unicode true
RequestExecutionLevel user
Name "sniplite"
OutFile "${OUT}\sniplite_win_setup_amd64.exe"
InstallDir "$LOCALAPPDATA\Programs\sniplite"
Icon "..\..\res\sniplite.ico"
UninstallIcon "..\..\res\sniplite.ico"
SetCompressor /SOLID lzma
SetCompressorDictSize 16
ShowInstDetails nevershow
ShowUninstDetails nevershow
AutoCloseWindow true
Page instfiles
UninstPage instfiles
VIProductVersion "${FILEVERSION}"
VIAddVersionKey "ProductName" "sniplite"
VIAddVersionKey "ProductVersion" "${VERSION}"
VIAddVersionKey "FileDescription" "sniplite Setup"
VIAddVersionKey "FileVersion" "${FILEVERSION}"
VIAddVersionKey "LegalCopyright" "sniplite contributors"

!include "LogicLib.nsh"
!include "x64.nsh"
!include "FileFunc.nsh"
!include "Win\COM.nsh"
!define ARP "Software\Microsoft\Windows\CurrentVersion\Uninstall\SnipLite"
!define RUN "Software\Microsoft\Windows\CurrentVersion\Run"
!define HOME "$LOCALAPPDATA\Programs\sniplite"
!define LINK "$SMPROGRAMS\sniplite\sniplite.lnk"
!define MAIN "sniplite.exe"
!define UNINST "sniplite-uninstall.exe"

LoadLanguageFile "${NSISDIR}\Contrib\Language files\English.nlf"
LoadLanguageFile "${NSISDIR}\Contrib\Language files\SimpChinese.nlf"
LoadLanguageFile "${NSISDIR}\Contrib\Language files\TradChinese.nlf"
LoadLanguageFile "${NSISDIR}\Contrib\Language files\Japanese.nlf"
LoadLanguageFile "${NSISDIR}\Contrib\Language files\Korean.nlf"
LoadLanguageFile "${NSISDIR}\Contrib\Language files\French.nlf"
LoadLanguageFile "${NSISDIR}\Contrib\Language files\German.nlf"
LoadLanguageFile "${NSISDIR}\Contrib\Language files\Spanish.nlf"
LangString Install ${LANG_ENGLISH} "Install sniplite ${VERSION} and offline OCR for this user?$\r$\n$\r$\n$INSTDIR"
LangString Install ${LANG_SIMPCHINESE} "为当前用户安装 sniplite ${VERSION} 和离线文字识别？$\r$\n$\r$\n$INSTDIR"
LangString Install ${LANG_TRADCHINESE} "為目前使用者安裝 sniplite ${VERSION} 和離線文字辨識？$\r$\n$\r$\n$INSTDIR"
LangString Install ${LANG_JAPANESE} "このユーザー用に sniplite ${VERSION} とオフライン文字認識をインストールしますか？$\r$\n$\r$\n$INSTDIR"
LangString Install ${LANG_KOREAN} "현재 사용자를 위해 sniplite ${VERSION} 및 오프라인 문자 인식을 설치할까요?$\r$\n$\r$\n$INSTDIR"
LangString Install ${LANG_FRENCH} "Installer sniplite ${VERSION} avec la reconnaissance de texte hors ligne pour cet utilisateur ?$\r$\n$\r$\n$INSTDIR"
LangString Install ${LANG_GERMAN} "sniplite ${VERSION} mit Offline-Texterkennung für diesen Benutzer installieren?$\r$\n$\r$\n$INSTDIR"
LangString Install ${LANG_SPANISH} "¿Instalar sniplite ${VERSION} con reconocimiento de texto sin conexión para este usuario?$\r$\n$\r$\n$INSTDIR"
LangString Remove ${LANG_ENGLISH} "Uninstall sniplite? Your settings will be kept."
LangString Remove ${LANG_SIMPCHINESE} "卸载 sniplite？你的设置将保留。"
LangString Remove ${LANG_TRADCHINESE} "解除安裝 sniplite？你的設定將保留。"
LangString Remove ${LANG_JAPANESE} "sniplite をアンインストールしますか？ 設定は保持されます。"
LangString Remove ${LANG_KOREAN} "sniplite를 제거할까요? 설정은 유지됩니다."
LangString Remove ${LANG_FRENCH} "Désinstaller sniplite ? Vos préférences seront conservées."
LangString Remove ${LANG_GERMAN} "sniplite deinstallieren? Ihre Einstellungen bleiben erhalten."
LangString Remove ${LANG_SPANISH} "¿Desinstalar sniplite? Se conservarán tus preferencias."
LangString Failed ${LANG_ENGLISH} "Unable to change the installation. Close sniplite and check folder permissions."
LangString Failed ${LANG_SIMPCHINESE} "无法更改安装文件。请先退出 sniplite 并检查目录权限。"
LangString Failed ${LANG_TRADCHINESE} "無法變更安裝檔案。請先退出 sniplite 並檢查目錄權限。"
LangString Failed ${LANG_JAPANESE} "インストールを変更できません。sniplite を終了し、フォルダーのアクセス許可を確認してください。"
LangString Failed ${LANG_KOREAN} "설치 파일을 변경할 수 없습니다. sniplite를 종료하고 폴더 권한을 확인하세요."
LangString Failed ${LANG_FRENCH} "Impossible de modifier l’installation. Fermez sniplite et vérifiez les autorisations du dossier."
LangString Failed ${LANG_GERMAN} "Die Installation kann nicht geändert werden. Schließen Sie sniplite und prüfen Sie die Ordnerberechtigungen."
LangString Failed ${LANG_SPANISH} "No se pudo modificar la instalación. Cierra sniplite y revisa los permisos de la carpeta."

Var Stage
Var Previous
Var Gate
Var Updating
Var Original
Var Unregistered
Var Instance
Var Restart

; This list also bounds cleanup. Never recursively remove a user directory.
!macro OCRFiles op
    !insertmacro ${op} "sniplite-ocr.dll"
    !insertmacro ${op} "onnxruntime.dll"
    !insertmacro ${op} "msvcp140.dll"
    !insertmacro ${op} "msvcp140_1.dll"
    !insertmacro ${op} "vcruntime140.dll"
    !insertmacro ${op} "vcruntime140_1.dll"
    !insertmacro ${op} "PP-OCRv6_det_tiny.onnx"
    !insertmacro ${op} "PP-OCRv6_rec_tiny.onnx"
    !insertmacro ${op} "LICENSE-onnxruntime.txt"
    !insertmacro ${op} "LICENSE-PaddleOCR.txt"
    !insertmacro ${op} "LICENSE-sniplite.txt"
    !insertmacro ${op} "NOTICE.txt"
    !insertmacro ${op} "ThirdPartyNotices-onnxruntime.txt"
!macroend

!macro Extract file
    File "${OCR}\${file}"
!macroend

!macro Check file
    ${If} ${FileExists} "$INSTDIR\${file}"
        StrCmp $Previous "" failed
        System::Call 'kernel32::CreateFileW(w "$INSTDIR\${file}", i 0x40010000, i 7, p 0, i 3, i 0x200000, p 0) p.r0'
        StrCmp $0 -1 failed
        System::Call 'kernel32::CloseHandle(p r0)'
    ${EndIf}
!macroend

!macro CheckOCR file
    !insertmacro Check "ocr\${file}"
!macroend

!include "upgrade.nsh"

; Keep originals on the same volume until every new file is in place.
!macro Replace file
    IfFileExists "$INSTDIR\${file}" 0 +3
    Rename "$INSTDIR\${file}" "$Stage\old\${file}"
    IfErrors rollback
    Rename "$Stage\${file}" "$INSTDIR\${file}"
    IfErrors rollback
!macroend
!macro ReplaceOCR file
    !insertmacro Replace "ocr\${file}"
!macroend

!macro Restore file
    IfFileExists "$Stage\${file}" +2
    Delete "$INSTDIR\${file}"
    IfFileExists "$Stage\old\${file}" 0 +2
    Rename "$Stage\old\${file}" "$INSTDIR\${file}"
!macroend
!macro RestoreOCR file
    !insertmacro Restore "ocr\${file}"
!macroend
!macro DropOldOCR file
    Delete "$Stage\old\ocr\${file}"
!macroend
!macro DropStagedOCR file
    Delete "$Stage\ocr\${file}"
!macroend

; The 1.x CLI waits for setup with the executable and launcher still
; mapped. Record ownership of locked files for the next maintenance run.
!macro Retire file key
    Delete "$Stage\old\${file}"
    ${If} ${FileExists} "$Stage\old\${file}"
        ClearErrors
        Rename "$Stage\old\${file}" "$INSTDIR\${file}.old"
        IfErrors +2
        WriteRegDWORD HKCU "${ARP}" "${key}" 1
    ${EndIf}
!macroend

Section
    ClearErrors
    CreateDirectory "$INSTDIR\ocr"
    IfErrors failed
    GetTempFileName $Stage "$INSTDIR"
    IfErrors failed
    Delete "$Stage"
    CreateDirectory "$Stage\old\ocr"
    IfErrors failed
    SetOutPath "$Stage"
    File "/oname=${MAIN}" "${APP}"
    File "/oname=sniplite.com" "${CONSOLE}"
    WriteUninstaller "$Stage\${UNINST}"
    SetOutPath "$Stage\ocr"
    !insertmacro OCRFiles Extract
    SetOutPath "$INSTDIR"
    IfErrors discard

    ; Only close a registered 1.x process after all replacements are ready.
    ${If} $Original == 1
        Call ClosePrevious
        IfErrors discard
    ${EndIf}
    ClearErrors
    !insertmacro OCRFiles ReplaceOCR
    !insertmacro Replace "${UNINST}"
    !insertmacro Replace "sniplite.com"
    !insertmacro Replace "${MAIN}"
    ClearErrors
    ; Existing 1.x links and ARP commands include the installation GUID.
    ; Keep them valid. Only the displayed version changes on upgrade.
    ${If} $Previous == ""
    ${OrIf} $Unregistered == 1
        WriteRegStr HKCU "${ARP}" "DisplayName" "sniplite"
        WriteRegStr HKCU "${ARP}" "DisplayIcon" "$INSTDIR\${MAIN}"
        WriteRegStr HKCU "${ARP}" "InstallLocation" "$INSTDIR"
        WriteRegStr HKCU "${ARP}" "UninstallString" '"$INSTDIR\${UNINST}"'
        WriteRegStr HKCU "${ARP}" "QuietUninstallString" '"$INSTDIR\${UNINST}" /S'
        WriteRegDWORD HKCU "${ARP}" "NoModify" 1
        WriteRegDWORD HKCU "${ARP}" "NoRepair" 1
        IfErrors regfailed
    ${EndIf}
    WriteRegStr HKCU "${ARP}" "DisplayVersion" "${VERSION}"
    IfErrors regfailed
    ${If} $Unregistered == 1
        Call UpgradeUninstallLink
    ${EndIf}
    ${IfNot} ${FileExists} "${LINK}"
        CreateDirectory "$SMPROGRAMS\sniplite"
        CreateShortcut "${LINK}" "$INSTDIR\${MAIN}"
    ${EndIf}
    !insertmacro OCRFiles DropOldOCR
    !insertmacro Retire "${MAIN}" "RetiredImage"
    !insertmacro Retire "sniplite.com" "RetiredConsole"
    Delete "$Stage\old\${UNINST}"
    Call Clean
    StrCmp $Updating 1 launch
    StrCmp $Restart 1 launch
    IfSilent done
launch:
    System::Call 'kernel32::OpenMutexW(i 0x100000, i 0, w "Local\sniplite-next.daemon") p.r0'
    StrCmp $0 0 0 done
    Exec '"$INSTDIR\${MAIN}" start'
    Goto done
regfailed:
    StrCmp $Unregistered 1 +2
    StrCmp $Previous "" 0 rollback
    DeleteRegKey HKCU "${ARP}"
rollback:
    !insertmacro Restore "${MAIN}"
    !insertmacro Restore "sniplite.com"
    !insertmacro Restore "${UNINST}"
    !insertmacro OCRFiles RestoreOCR
discard:
    !insertmacro OCRFiles DropStagedOCR
    Delete "$Stage\sniplite.com"
    Delete "$Stage\${MAIN}"
    Delete "$Stage\${UNINST}"
    Call Clean
failed:
    Call RestartOriginal
    MessageBox MB_OK|MB_ICONSTOP "$(Failed)" /SD IDOK
    SetErrorLevel 1
    Abort
done:
SectionEnd

Function Clean
    RMDir "$Stage\old\ocr"
    RMDir "$Stage\old"
    RMDir "$Stage\ocr"
    RMDir "$Stage"
FunctionEnd

!macro RemoveOCR file
    Delete "$INSTDIR\ocr\${file}"
!macroend
Section "Uninstall"
    SetOutPath "$TEMP"
    ClearErrors
    Delete "$INSTDIR\${MAIN}"
    IfErrors failed
    Delete "$INSTDIR\sniplite.com"
    !insertmacro OCRFiles RemoveOCR
    IfErrors failed
    RMDir "$INSTDIR\ocr"
    ReadRegStr $0 HKCU "${RUN}" "sniplite"
    StrCmp $0 '"$INSTDIR\${MAIN}" --login' 0 +2
    DeleteRegValue HKCU "${RUN}" "sniplite"
    Call un.RemoveLinks
    ClearErrors
    Delete "$INSTDIR\${UNINST}"
    IfErrors failed
    DeleteRegKey HKCU "${ARP}"
    RMDir "$INSTDIR"
    Goto done
failed:
    MessageBox MB_OK|MB_ICONSTOP "$(Failed)" /SD IDOK
    SetErrorLevel 1
    Abort
done:
SectionEnd
