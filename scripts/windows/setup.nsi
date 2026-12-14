Unicode true
RequestExecutionLevel user
ManifestDPIAware true
XPStyle on
!addplugindir /x86-unicode "${OUT}"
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
LangString UninstallLabel ${LANG_ENGLISH} "Uninstall sniplite"
LangString UninstallLabel ${LANG_SIMPCHINESE} "卸载 sniplite"
LangString UninstallLabel ${LANG_TRADCHINESE} "解除安裝 sniplite"
LangString UninstallLabel ${LANG_JAPANESE} "sniplite のアンインストール"
LangString UninstallLabel ${LANG_KOREAN} "sniplite 제거"
LangString UninstallLabel ${LANG_FRENCH} "Désinstaller sniplite"
LangString UninstallLabel ${LANG_GERMAN} "sniplite deinstallieren"
LangString UninstallLabel ${LANG_SPANISH} "Desinstalar sniplite"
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
Var AutoStart
Var GetOCR
Var Interactive

!macro Check file
    ClearErrors
    ${If} ${FileExists} "$INSTDIR\${file}"
        StrCmp $Previous "" failed
        ; A mapped executable denies write access. We only rename or delete
        ; existing files, so probe DELETE and reject read-only/reparse points.
        System::Call 'kernel32::GetFileAttributesW(w "$INSTDIR\${file}") i.r0'
        IntOp $0 $0 & 0x411
        StrCmp $0 0 0 failed
        System::Call 'kernel32::CreateFileW(w "$INSTDIR\${file}", i 0x10000, i 7, p 0, i 3, i 0x200000, p 0) p.r0'
        StrCmp $0 -1 failed
        System::Call 'kernel32::CloseHandle(p r0)'
    ${EndIf}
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

!macro Restore file
    IfFileExists "$Stage\${file}" +2
    Delete "$INSTDIR\${file}"
    IfFileExists "$Stage\old\${file}" 0 +2
    Rename "$Stage\old\${file}" "$INSTDIR\${file}"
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

; Both interactive and silent setup call the same transaction. No model or
; runtime file belongs to the installer, even if an older install supplied it.
Function InstallFiles
    StrCmp $Previous "" +2
    StrCmp $Previous "$INSTDIR" 0 failed
    !insertmacro CheckPath
    ClearErrors
    CreateDirectory "$INSTDIR"
    IfErrors failed
    GetTempFileName $Stage "$INSTDIR"
    IfErrors failed
    Delete "$Stage"
    CreateDirectory "$Stage\old"
    IfErrors failed
    SetOutPath "$Stage"
    File "/oname=${MAIN}" "${APP}"
    File "/oname=sniplite.com" "${CONSOLE}"
    WriteUninstaller "$Stage\${UNINST}"
    SetOutPath "$INSTDIR"
    IfErrors discard

    ; Never close a daemon before its replacements are staged.
    ${If} $Previous != ""
        Call ClosePrevious
        ${If} ${Errors}
            StrCpy $8 1
            Goto discard
        ${EndIf}
    ${EndIf}
    ClearErrors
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
    ; Shortcut or launch failures after the files are committed are
    ; warnings, not transaction failures. The dialog reads $6 and $7.
    StrCpy $6 0
    StrCpy $7 0
    ${If} $Unregistered == 1
        Call UpgradeUninstallLink
    ${EndIf}
    ClearErrors
    ${IfNot} ${FileExists} "${LINK}"
        CreateDirectory "$SMPROGRAMS\sniplite"
        CreateShortcut "${LINK}" "$INSTDIR\${MAIN}"
    ${EndIf}
    ${If} $Previous == ""
    ${AndIfNot} ${FileExists} "$SMPROGRAMS\sniplite\$(UninstallLabel).lnk"
        CreateShortcut "$SMPROGRAMS\sniplite\$(UninstallLabel).lnk" "$INSTDIR\${UNINST}"
    ${EndIf}
    IfErrors 0 +2
    StrCpy $6 1
    Call ApplyStartup
    IfErrors 0 +2
    StrCpy $6 1
    !insertmacro Retire "${MAIN}" "RetiredImage"
    !insertmacro Retire "sniplite.com" "RetiredConsole"
    Delete "$Stage\old\${UNINST}"
    Call Clean
    StrCmp $Interactive 1 launch
    StrCmp $Updating 1 launch
    StrCmp $Restart 1 launch
    IfSilent done
launch:
    ; An opt-in download opens preferences after the Finish button.
    StrCmp $GetOCR 1 done
    ClearErrors
    Exec '"$INSTDIR\${MAIN}" start'
    IfErrors 0 +2
    StrCpy $7 1
    Goto done
regfailed:
    StrCmp $Unregistered 1 +2
    StrCmp $Previous "" 0 rollback
    DeleteRegKey HKCU "${ARP}"
rollback:
    !insertmacro Restore "${MAIN}"
    !insertmacro Restore "sniplite.com"
    !insertmacro Restore "${UNINST}"
discard:
    Delete "$Stage\sniplite.com"
    Delete "$Stage\${MAIN}"
    Delete "$Stage\${UNINST}"
    Call Clean
failed:
    Call RestartOriginal
    StrCpy $0 0
    Return
done:
    StrCpy $0 1
FunctionEnd

Function InstallChoice
    ; The dialog distinguishes an active session from a filesystem error.
    StrCpy $8 0
    StrCpy $INSTDIR $1
    StrCpy $AutoStart $4
    StrCpy $GetOCR $5
    Call InstallFiles
FunctionEnd

Section
    Call InstallFiles
    StrCmp $0 1 done
    MessageBox MB_OK|MB_ICONSTOP "$(Failed)" /SD IDOK
    SetErrorLevel 1
    Abort
done:
SectionEnd

Function Clean
    RMDir "$Stage\old"
    RMDir "$Stage"
FunctionEnd

!macro RemoveInstalled file
    ; The NSIS launcher or Explorer can still have an installed image
    ; open just after setup. Retry that file only, never the whole uninstall.
    StrCpy $1 20
    ${Do}
        ClearErrors
        Delete "$INSTDIR\${file}"
        ${IfNot} ${Errors}
            ${ExitDo}
        ${EndIf}
        IntOp $1 $1 - 1
        StrCmp $1 0 failed
        Sleep 100
    ${Loop}
!macroend

Section "Uninstall"
    SetOutPath "$TEMP"
    Call un.ClosePrevious
    IfErrors failed
    !insertmacro RemoveInstalled "${MAIN}"
    !insertmacro RemoveInstalled "sniplite.com"
    ReadRegStr $0 HKCU "${RUN}" "sniplite"
    StrCmp $0 '"$INSTDIR\${MAIN}" --login' 0 +2
    DeleteRegValue HKCU "${RUN}" "sniplite"
    ReadRegStr $0 HKCU "${RUN}" "sniplite-next"
    StrCmp $0 '"$INSTDIR\${MAIN}" --login' 0 +2
    DeleteRegValue HKCU "${RUN}" "sniplite-next"
    Call un.RemoveLinks
    !insertmacro RemoveInstalled "${UNINST}"
    DeleteRegKey HKCU "${ARP}"
    RMDir "$INSTDIR"
    Goto done
failed:
    MessageBox MB_OK|MB_ICONSTOP "$(Failed)" /SD IDOK
    SetErrorLevel 1
    Abort
done:
SectionEnd
