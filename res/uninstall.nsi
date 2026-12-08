; Build-time writer. Only the standard NSIS uninstaller is embedded in setup.
Unicode true
RequestExecutionLevel user
Name "sniplite"
OutFile "${STAGE}\writer.exe"
!uninstfinalize 'copy /b "%1" "${STAGE}\uninstall.exe" >nul' = 0
SilentInstall silent
AutoCloseWindow true
SetCompressor zlib
ShowUninstDetails nevershow
UninstPage instfiles
!include "LogicLib.nsh"
!include "FileFunc.nsh"
!include "${STAGE}\languages.nsh"

!define ARP_KEY "Software\Microsoft\Windows\CurrentVersion\Uninstall\SnipLite"
!define GATE "Local\sniplite.install-files"
!define OCR_GATE "Local\sniplite.ocr-files"
Var Gate
Var OcrGate
Var Caller
Var Instance

Section
    WriteUninstaller "$EXEDIR\uninstall.exe"
SectionEnd

Function un.ReportFailure
    StrCmp $Caller "" +5
    System::Call 'kernel32::OpenEventW(i 2, i 0, w "Local\SnipLite.Uninstall.Failed.$Caller") p.r0'
    StrCmp $0 0 +3
    System::Call 'kernel32::SetEvent(p r0)'
    System::Call 'kernel32::CloseHandle(p r0)'
    IfSilent +2
    MessageBox MB_OK|MB_ICONSTOP "$(un.Failed)"
    SetErrorLevel 1
FunctionEnd

Function un.onInit
    SetRegView 64
    SetShellVarContext current
    ${GetParameters} $0
    ${GetOptions} $0 "/CALLERPID=" $Caller
    ${GetOptions} $0 "/INSTANCE=" $Instance
    IfSilent confirmed
    MessageBox MB_YESNO|MB_ICONQUESTION|MB_DEFBUTTON2 "$(un.Confirm)" IDYES confirmed
    SetErrorLevel 1
    Abort
confirmed:
    System::Call 'kernel32::CreateMutexW(p 0, i 0, w "${GATE}") p.r0'
    StrCpy $Gate $0
    StrCmp $Gate 0 failed
    System::Call 'kernel32::WaitForSingleObject(p r0, i 30000) i.r1'
    ; WAIT_ABANDONED also grants ownership.
    StrCmp $1 0 locked
    StrCmp $1 128 locked failed
locked:
    ReadRegStr $0 HKCU "${ARP_KEY}" "InstallLocation"
    StrCmp $0 "" failed
    GetFullPathName $0 "$0"
    GetFullPathName $1 "$INSTDIR"
    StrCmp $0 $1 0 failed
    ${GetRoot} "$1" $2
    StrCmp $1 $2 failed
    StrCmp $Instance "" checked
    ReadRegStr $0 HKCU "${ARP_KEY}" "Instance"
    StrCmp $0 $Instance 0 failed
checked:
    IfFileExists "$INSTDIR\sniplite.setup-txn" failed
    Return
failed:
    Call un.ReportFailure
    Abort
FunctionEnd

!macro RemoveOwned path
    ${If} ${FileExists} "${path}"
        ClearErrors
        Delete "${path}"
        IfErrors failed
    ${EndIf}
!macroend

!macro CheckRemovable path
    ${If} ${FileExists} "${path}"
        System::Call 'kernel32::CreateFileW(w "${path}", i 0x10000, i 7, p 0, i 3, i 0, p 0) p.r0'
        StrCmp $0 -1 failed
        System::Call 'kernel32::CloseHandle(p r0)'
    ${EndIf}
!macroend

; The OCR helper can still be releasing its image just after the tray process
; has quit. Allow a short grace period for normal exit before removing any files.
; A persistent lock leaves the whole installation registered and retryable.
Function un.RemoveMainImage
    StrCpy $2 100
retry:
    IfFileExists "$INSTDIR\sniplite.exe" 0 done
    System::Call 'kernel32::DeleteFileW(w "$INSTDIR\sniplite.exe") i.r0 ?e'
    Pop $1
    StrCmp $0 0 0 done
    StrCmp $1 2 done
    StrCmp $1 3 done
    StrCmp $1 5 busy
    StrCmp $1 32 busy
    StrCmp $1 33 busy failed
busy:
    IntOp $2 $2 - 1
    IntCmp $2 0 failed
    Sleep 100
    Goto retry
failed:
    SetErrors
    Return
done:
    ClearErrors
FunctionEnd

Function un.RemoveOldImages
    ; The native preflight handles these when the main program is present.
    ; Recover the same exact backup names when the user has removed it.
    FindFirst $R0 $R1 "$INSTDIR\sniplite*.old"
next:
    StrCmp $R1 "" done
    StrCpy $R2 $R1 13
    StrCmp $R2 "sniplite.exe." check_name
    StrCmp $R2 "sniplite.com." check_name
    StrCpy $R2 $R1 23
    StrCmp $R2 "sniplite-uninstall.exe." 0 advance
    StrCpy $R2 $R1 "" 23
    Goto check_suffix
check_name:
    StrCpy $R2 $R1 "" 13
check_suffix:
    StrCmp $R2 "old" remove
    System::Call 'shlwapi::StrSpnW(w "$R2", w "0123456789") i.r3'
    StrCmp $3 0 advance
    StrCpy $R4 $R2 "" $3
    StrCmp $R4 ".old" 0 advance
remove:
    IfFileExists "$INSTDIR\$R1\*.*" advance
    ClearErrors
    Delete "$INSTDIR\$R1"
    IfErrors failed
advance:
    FindNext $R0 $R1
    Goto next
failed:
    FindClose $R0
    SetErrors
    Return
done:
    FindClose $R0
    ClearErrors
FunctionEnd

Section "Uninstall"
    ; Nothing after the lock release removes a file in the install directory.
    SetOutPath "$TEMP"
    !insertmacro CheckRemovable "$INSTDIR\sniplite.com"
    !insertmacro CheckRemovable "$INSTDIR\sniplite-uninstall.exe"
    IfFileExists "$INSTDIR\sniplite.exe" 0 no_main
    ClearErrors
    ExecWait '"$INSTDIR\sniplite.exe" --uninstall-prepare $Caller' $0
    IfErrors failed
    StrCmp $0 0 prepared failed
no_main:
    Call un.RemoveOldImages
    IfErrors failed
prepared:
    System::Call 'kernel32::CreateMutexW(p 0, i 0, w "${OCR_GATE}") p.r0'
    StrCpy $OcrGate $0
    StrCmp $OcrGate 0 failed
    System::Call 'kernel32::WaitForSingleObject(p r0, i 5000) i.r1'
    StrCmp $1 0 ocr_locked
    StrCmp $1 128 ocr_locked failed
ocr_locked:
    !insertmacro CheckRemovable "$INSTDIR\sniplite.com"
    !insertmacro CheckRemovable "$INSTDIR\sniplite-uninstall.exe"
    Call un.RemoveMainImage
    IfErrors failed
    !insertmacro RemoveOwned "$INSTDIR\sniplite.com"
    ; A replaced directory junction is not a product-owned OCR/menu tree.
    System::Call 'kernel32::GetFileAttributesW(w "$INSTDIR\ocr") i.r0'
    IntOp $0 $0 & 0x400
    StrCmp $0 0 0 skip_ocr
    !include "${STAGE}\ocr.nsh"
    RMDir "$INSTDIR\ocr"
skip_ocr:
    System::Call 'kernel32::GetFileAttributesW(w "$SMPROGRAMS\sniplite") i.r0'
    IntOp $0 $0 & 0x400
    StrCmp $0 0 0 skip_menu
    !include "${STAGE}\links.nsh"
    !insertmacro RemoveOwned "$SMPROGRAMS\sniplite\sniplite.lnk"
    RMDir "$SMPROGRAMS\sniplite"
skip_menu:
    !insertmacro RemoveOwned "$SMSTARTUP\sniplite.lnk"
    !insertmacro RemoveOwned "$INSTDIR\sniplite.ini"
    !insertmacro RemoveOwned "$INSTDIR\sniplite.exe.new"
    !insertmacro RemoveOwned "$INSTDIR\sniplite.com.new"
    !insertmacro RemoveOwned "$INSTDIR\sniplite-uninstall.exe.new"
    !insertmacro RemoveOwned "$INSTDIR\sniplite.exe.rollback"
    !insertmacro RemoveOwned "$INSTDIR\sniplite.com.rollback"
    !insertmacro RemoveOwned "$INSTDIR\sniplite-uninstall.exe.rollback"
    !insertmacro RemoveOwned "$INSTDIR\sniplite.setup-txn.new"
    ; Keep the maintenance entry point until the registration can be removed.
    ClearErrors
    DeleteRegKey HKCU "${ARP_KEY}"
    IfErrors failed
    !insertmacro RemoveOwned "$INSTDIR\sniplite-uninstall.exe"
    RMDir "$INSTDIR"
    SetErrorLevel 0
    Goto finish
failed:
    Call un.ReportFailure
finish:
    ; Releasing the handles at process exit also covers cancellation in onInit.
    StrCmp $OcrGate "" +3
    System::Call 'kernel32::ReleaseMutex(p $OcrGate)'
    System::Call 'kernel32::CloseHandle(p $OcrGate)'
    System::Call 'kernel32::ReleaseMutex(p $Gate)'
    System::Call 'kernel32::CloseHandle(p $Gate)'
SectionEnd
