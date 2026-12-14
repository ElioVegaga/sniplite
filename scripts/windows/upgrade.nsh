; 1.x before 1.7.3 had no ARP entry. Check both files as well as the
; Start menu shortcut. Never take the installation path on trust.
!macro VerifyOld name
    ClearErrors
    GetDLLVersion "$Previous\${name}" $4 $5
    IfErrors failed
    IntOp $0 $4 >> 16
    StrCmp $0 1 0 failed
    System::Call 'version::GetFileVersionInfoSizeW(w "$Previous\${name}", p 0) i.r0'
    IntCmp $0 0 failed failed
    IntCmp $0 65536 0 0 failed
    System::Alloc $0
    Pop $1
    StrCmp $1 0 failed
    System::Call 'version::GetFileVersionInfoW(w "$Previous\${name}", i 0, i r0, p r1) i.r0'
    StrCmp $0 0 failed
    System::Call 'version::VerQueryValueW(p r1, w "\StringFileInfo\040904B0\ProductName", *p.r2, *i.r3) i.r0'
    StrCmp $0 0 failed
    System::Call '*$2(&w9 .r3)'
    StrCmp $3 "sniplite" 0 failed
    System::Call 'version::VerQueryValueW(p r1, w "\StringFileInfo\040904B0\OriginalFilename", *p.r2, *i.r3) i.r0'
    StrCmp $0 0 failed
    System::Call '*$2(&w13 .r3)'
    System::Free $1
    StrCmp $3 "${name}" 0 failed
!macroend

!macro CleanRetired file key
    ReadRegDWORD $0 HKCU "${ARP}" "${key}"
    ${If} $0 == 1
        Delete "$INSTDIR\${file}.old"
        IfFileExists "$INSTDIR\${file}.old" failed
        DeleteRegValue HKCU "${ARP}" "${key}"
    ${EndIf}
!macroend

!macro CheckPath
    ; The NSIS instruction tries to expand short names and can fail when
    ; the user has not created the destination (or Programs) yet.
    System::Call 'kernel32::GetFullPathNameW(w "$INSTDIR", i ${NSIS_MAX_STRLEN}, w .r0, p 0) i.r1'
    StrCmp $1 0 failed
    StrCmp $0 "$INSTDIR" 0 failed
    StrCpy $0 "$INSTDIR" 2 1
    StrCmp $0 ":\" 0 failed
    StrLen $0 "$INSTDIR"
    IntCmp $0 3 failed failed
    IntCmp $0 200 failed 0 failed
    IfFileExists "$INSTDIR\sniplite.setup-txn" failed
    System::Call 'kernel32::GetFileAttributesW(w "$INSTDIR") i.r0'
    IntCmp $0 -1 +3
    IntOp $0 $0 & 0x400
    StrCmp $0 0 0 failed
    ${If} $Original != 1
        !insertmacro Check "${MAIN}"
        !insertmacro Check "sniplite.com"
    ${Else}
        IfFileExists "$INSTDIR\${MAIN}" 0 failed
        StrCmp $Unregistered 1 +2
        IfFileExists "$INSTDIR\${UNINST}" 0 failed
        IfFileExists "$INSTDIR\sniplite.exe.old" failed
        IfFileExists "$INSTDIR\sniplite.com.old" failed
    ${EndIf}
    !insertmacro Check "${UNINST}"
    !insertmacro CleanRetired "${MAIN}" "RetiredImage"
    !insertmacro CleanRetired "sniplite.com" "RetiredConsole"
!macroend

; 1.x passes /update "/D=the installed directory". Treat the directory
; only as a consistency check. No command line can select an unrelated tree.
!macro Prepare prefix
Function ${prefix}onInit
    SetShellVarContext current
    SetRegView 64
    !if "${prefix}" == "."
        ${GetParameters} $R0
        StrCpy $0 $R0 7
        ${If} $0 == "/update"
            SetSilent silent
            StrCpy $Updating 1
        ${EndIf}
    !endif
    ${IfNot} ${RunningX64}
        Goto failed
    ${EndIf}
    System::Call 'kernel32::CreateMutexW(p 0, i 1, w "Local\sniplite.install-files") p.r0 ?e'
    Pop $1
    StrCpy $Gate $0
    StrCmp $0 0 failed
    StrCmp $1 183 failed
    ReadRegStr $Previous HKCU "${ARP}" "InstallLocation"
    !if "${prefix}" == "."
        ${If} $Previous == ""
            StrCpy $R4 "${LINK}"
            Call LinkTarget
            ${If} $R5 != ""
            ${AndIf} ${FileExists} "$R5"
                ${GetParent} "$R5" $Previous
                StrCmp $R5 "$Previous\${MAIN}" 0 failed
                IfFileExists "$Previous\${UNINST}" failed
                !insertmacro VerifyOld "${MAIN}"
                StrCpy $6 $4
                StrCpy $7 $5
                !insertmacro VerifyOld "sniplite.com"
                StrCmp $6 $4 0 failed
                StrCmp $7 $5 0 failed
                StrCpy $Unregistered 1
                StrCpy $Original 1
            ${EndIf}
        ${EndIf}
    !endif
    ${If} $Previous != ""
        GetFullPathName $0 "$Previous"
        StrCmp $Previous $0 0 failed
        StrCpy $0 $Previous 2 1
        StrCmp $0 ":\" 0 failed
        StrLen $0 $Previous
        IntCmp $0 3 failed failed
        IntCmp $0 200 failed 0 failed
        StrCmp $Unregistered 1 verified
        ReadRegStr $0 HKCU "${ARP}" "DisplayIcon"
        StrCmp $0 "$Previous\${MAIN}" 0 failed
        ReadRegStr $0 HKCU "${ARP}" "UninstallString"
        ReadRegStr $Instance HKCU "${ARP}" "Instance"
        ${If} $Instance != ""
            StrLen $1 $Instance
            StrCmp $1 38 0 failed
            StrCmp $0 '"$Previous\${UNINST}" /INSTANCE=$Instance' 0 failed
            ReadRegStr $0 HKCU "${ARP}" "DisplayVersion"
            StrCpy $0 $0 2
            StrCmp $0 "1." 0 +2
            StrCpy $Original 1
        ${Else}
            StrCmp $0 '"$Previous\${UNINST}"' 0 failed
        ${EndIf}
    ${EndIf}
verified:
    !if "${prefix}" == "un."
        StrCmp $Previous "$INSTDIR" 0 failed
        StrCmp $Original 1 failed
        ${un.GetParameters} $0
        ClearErrors
        ${un.GetOptions} $0 "/INSTANCE=" $1
        IfErrors +2
        StrCmp $Instance $1 0 failed
        MessageBox MB_YESNO|MB_ICONQUESTION|MB_DEFBUTTON2 "$(Remove)" /SD IDYES IDYES confirmed
    !else
        ${If} $Previous != ""
            StrCpy $INSTDIR "$Previous"
        ${Else}
            StrCmp $Updating 1 failed
            StrCpy $0 "$INSTDIR"
            setup-ui::Destination
            StrCmp $0 "" failed
            StrCpy $INSTDIR "$0"
            StrCpy $AutoStart 1
        ${EndIf}
        ${If} $Updating == 1
            StrCmp $R0 '/update "/D=$Previous"' confirmed
            StrCmp $R0 '/update /D=$Previous' confirmed
            StrCmp $R0 '/update' confirmed
            ; A 2.x updater passes its own pid, then exits normally.
            StrCmp $Original 1 failed
            StrLen $0 '/update "/D=$Previous" /parent='
            StrCpy $1 $R0 "" $0
            IntFmt $1 "%u" $1
            StrCmp $1 0 failed
            StrCmp $R0 '/update "/D=$Previous" /parent=$1' 0 failed
            System::Call 'kernel32::OpenProcess(i 0x101000, i 0, i r1) p.r2 ?e'
            Pop $0
            ${If} $2 == 0
                ; ERROR_INVALID_PARAMETER if the updater has already exited.
                StrCmp $0 87 parentExited failed
            ${EndIf}
            System::Call 'kernel32::QueryFullProcessImageNameW(p r2, i 0, w .r3, *i ${NSIS_MAX_STRLEN}) i.r4'
            StrCmp $4 0 failed
            StrCmp $3 "$INSTDIR\${MAIN}" 0 failed
            System::Call 'kernel32::WaitForSingleObject(p r2, i 10000) i.r3'
            System::Call 'kernel32::CloseHandle(p r2)'
            StrCmp $3 0 0 failed
parentExited:
            StrCpy $Restart 1
            Goto confirmed
        ${EndIf}
        StrLen $0 "$INSTDIR"
        IntCmp $0 200 failed 0 failed
        IfSilent confirmed
        StrCpy $Interactive 1
        Call ReadStartup
        ; Show calls InstallChoice when Install is pressed. On failure the
        ; same dialog stays open and the user can pick another destination.
        GetFunctionAddress $0 InstallChoice
        StrCpy $1 "$INSTDIR"
        StrCpy $2 "${VERSION}"
        StrCpy $3 "$Previous"
        StrCpy $4 "$AutoStart"
        setup-ui::Show
        StrCmp $0 1 +3
        SetErrorLevel 1
        Quit
        ${If} $GetOCR == 1
            Exec '"$INSTDIR\${MAIN}" settings ocr-install'
        ${EndIf}
        SetErrorLevel 0
        Quit
    !endif
    SetErrorLevel 1
    Abort
confirmed:
    !if "${prefix}" == "un."
        !insertmacro CheckPath
    !endif
    Return
failed:
    !if "${prefix}" == "."
        Call RestartOriginal
    !endif
    MessageBox MB_OK|MB_ICONSTOP "$(Failed)" /SD IDOK
    SetErrorLevel 1
    Abort
FunctionEnd
!macroend
!insertmacro Prepare "."
!insertmacro Prepare "un."

; Only restart an installation that exited for this update. Never follow
; a redirected application or directory when recovering from an error.
Function RestartOriginal
    StrCmp $Restart 1 0 done
    System::Call 'kernel32::GetFileAttributesW(w "$INSTDIR") i.r0'
    System::Call 'kernel32::GetFileAttributesW(w "$INSTDIR\${MAIN}") i.r1'
    IntOp $0 $0 | $1
    IntOp $0 $0 & 0x400
    StrCmp $0 0 0 done
    Exec '"$INSTDIR\${MAIN}" start'
done:
FunctionEnd

; The old CLI waits for setup while its executable is still mapped. Only
; request a normal exit from the registered daemon, and never discard work
; in its visible windows (pins, an active selection, recorder or OCR panel).
!macro ClosePrevious prefix
Function ${prefix}ClosePrevious
    ${If} $Original == 1
        FindWindow $0 "sniplite.daemon"
    ${Else}
        System::Call 'user32::FindWindowExW(p -3, p 0, w "sniplite_next.daemon", p 0) p.r0'
    ${EndIf}
    StrCmp $0 0 done
    System::Call 'user32::GetWindowThreadProcessId(p r0, *i.r1)'
    System::Call 'kernel32::OpenProcess(i 0x101000, i 0, i r1) p.r2'
    StrCmp $2 0 failed
    System::Call 'kernel32::QueryFullProcessImageNameW(p r2, i 0, w .r3, *i ${NSIS_MAX_STRLEN}) i.r4'
    StrCmp $4 0 failed
    StrCmp $3 "$INSTDIR\${MAIN}" 0 release
    ; The 1.x daemon cancels its recorder on exit. The toolbar belongs
    ; to a helper process, outside the daemon's own window list.
    ${If} $Original == 1
        FindWindow $3 "sniplite.recorder"
        StrCmp $3 0 0 failed
    ${EndIf}
    ; A transient notification owns no work. Defer closing Preferences until
    ; all other windows have been checked, including owned modal dialogs.
    StrCpy $6 0
    System::Call 'user32::GetTopWindow(p 0) p.r3'
    StrCpy $5 8192
next:
    StrCmp $3 0 close
    IntOp $5 $5 - 1
    StrCmp $5 0 failed
    System::Call 'user32::GetWindowThreadProcessId(p r3, *i.r4)'
    ${If} $4 == $1
        System::Call 'user32::GetClassNameW(p r3, w .r4, i 64)'
        ; A hidden pin is still in use.
        StrCmp $4 "sniplite.pin" failed
        StrCmp $4 "sniplite_next.pin" failed
        System::Call 'user32::IsWindowVisible(p r3) i.r7'
        ${If} $7 <> 0
            ${If} $4 == "sniplite_next.prefs"
                StrCpy $6 $3
            ${ElseIf} $4 != "sniplite.notice"
                Goto failed
            ${EndIf}
        ${EndIf}
    ${EndIf}
    System::Call 'user32::GetWindow(p r3, i 2) p.r3'
    Goto next
close:
    System::Call 'user32::GetWindowThreadProcessId(p r0, *i.r4)'
    StrCmp $4 $1 0 failed
    ${If} $6 <> 0
        System::Call 'user32::GetWindowThreadProcessId(p r6, *i.r4)'
        StrCmp $4 $1 0 failed
        ; Do not discard an unapplied program list. EM_GETMODIFY resets
        ; when Preferences reloads the value after Apply.
        System::Call 'user32::FindWindowExW(p r6, p 0, w "EDIT", p 0) p.r3'
        ${If} $3 <> 0
            System::Call 'user32::SendMessageTimeoutW(p r3, i 0xB8, p 0, p 0, i 3, i 1000, *p.r4) p.r5'
            StrCmp $5 0 failed
            StrCmp $4 0 0 failed
        ${EndIf}
        System::Call 'user32::PostMessageW(p r6, i 16, p 0, p 0) i.r3'
        StrCmp $3 0 failed
    ${EndIf}
    ; Both windows use the same UI queue. WM_CLOSE lets the daemon
    ; refuse to exit for hidden pins, recordings and other work in flight.
    System::Call 'user32::PostMessageW(p r0, i 16, p 0, p 0) i.r3'
    StrCmp $3 0 failed
    System::Call 'kernel32::WaitForSingleObject(p r2, i 5000) i.r3'
    StrCmp $3 0 0 failed
    StrCpy $Restart 1
release:
    System::Call 'kernel32::CloseHandle(p r2)'
done:
    ClearErrors
    Return
failed:
    StrCmp $2 0 +2
    System::Call 'kernel32::CloseHandle(p r2)'
    SetErrors
FunctionEnd
!macroend
!insertmacro ClosePrevious ""
!insertmacro ClosePrevious "un."

; Compare the actual target, not the name of a shortcut that could have
; been replaced by the user or a portable copy.
!macro LinkTarget prefix
Function ${prefix}LinkTarget
    StrCpy $R5 ""
    StrCpy $R6 ""
    IfFileExists "$R4" 0 done
    !insertmacro ComHlpr_CreateInProcInstance ${CLSID_ShellLink} ${IID_IShellLink} r0 ""
    ${If} $0 P<> 0
        ${IUnknown::QueryInterface} $0 '("${IID_IPersistFile}",.r1)'
        ${If} $1 P<> 0
            ${IPersistFile::Load} $1 '("$R4",0).r2'
            ${If} $2 = 0
                ${IShellLink::GetPath} $0 '(.r3,${NSIS_MAX_STRLEN},0,4).r2'
                ${If} $2 = 0
                    StrCpy $R5 $3
                    !if "${prefix}" == ""
                        ${IShellLink::GetArguments} $0 '(.r3,${NSIS_MAX_STRLEN}).r2'
                        StrCmp $2 0 0 +2
                        StrCpy $R6 $3
                    !endif
                ${EndIf}
            ${EndIf}
            ${IUnknown::Release} $1 ""
        ${EndIf}
        ${IUnknown::Release} $0 ""
    ${EndIf}
done:
FunctionEnd
!macroend
!insertmacro LinkTarget ""
!insertmacro LinkTarget "un."

Function UpgradeUninstallLink
    FindFirst $R2 $R3 "$SMPROGRAMS\sniplite\*.lnk"
    ${DoWhile} $R3 != ""
        StrCpy $R4 "$SMPROGRAMS\sniplite\$R3"
        Call LinkTarget
        ${If} $R5 == "$INSTDIR\${MAIN}"
        ${AndIf} $R6 == "--uninstall"
            CreateShortcut "$R4" "$INSTDIR\${UNINST}"
        ${EndIf}
        FindNext $R2 $R3
    ${Loop}
    FindClose $R2
FunctionEnd

Function un.RemoveLink
    Pop $R4
    Call un.LinkTarget
    StrCmp $R5 $R1 0 +2
    Delete "$R4"
FunctionEnd

Function un.RemoveLinks
    StrCpy $R1 "$INSTDIR\${MAIN}"
    Push "$SMSTARTUP\sniplite.lnk"
    Call un.RemoveLink
    System::Call 'kernel32::GetFileAttributesW(w "$SMPROGRAMS\sniplite") i.r0'
    IntOp $0 $0 & 0x400
    StrCmp $0 0 0 done
    Push "${LINK}"
    Call un.RemoveLink
    StrCpy $R1 "$INSTDIR\${UNINST}"
    FindFirst $R2 $R3 "$SMPROGRAMS\sniplite\*.lnk"
    ${DoWhile} $R3 != ""
        Push "$SMPROGRAMS\sniplite\$R3"
        Call un.RemoveLink
        FindNext $R2 $R3
    ${Loop}
    FindClose $R2
    RMDir "$SMPROGRAMS\sniplite"
done:
FunctionEnd

; Handle both the Startup shortcut from 1.x and the Run entry from 2.x.
; Keep unrelated shortcuts and registry values intact.
Function ReadStartup
    StrCmp $Previous "" done
    StrCpy $AutoStart 1
    StrCpy $R4 "$SMSTARTUP\sniplite.lnk"
    Call LinkTarget
    StrCmp $R5 "$INSTDIR\${MAIN}" done
    ReadRegStr $0 HKCU "${RUN}" "sniplite"
    StrCmp $0 '"$INSTDIR\${MAIN}" --login' done
    ReadRegStr $0 HKCU "${RUN}" "sniplite-next"
    StrCmp $0 '"$INSTDIR\${MAIN}" --login' done
    StrCpy $AutoStart 0
done:
FunctionEnd

Function ApplyStartup
    ClearErrors
    StrCmp $AutoStart "" done
    StrCpy $R4 "$SMSTARTUP\sniplite.lnk"
    Call LinkTarget
    ReadRegStr $0 HKCU "${RUN}" "sniplite"
    ReadRegStr $1 HKCU "${RUN}" "sniplite-next"
    ClearErrors
    ${If} $AutoStart == 1
        StrCmp $0 '"$INSTDIR\${MAIN}" --login' done
        StrCmp $1 '"$INSTDIR\${MAIN}" --login' done
        StrCmp $R5 "$INSTDIR\${MAIN}" done
        ${If} ${FileExists} "$R4"
            ; A different copy owns the shortcut. Do not replace its link.
            ReadRegStr $0 HKCU "${RUN}" "sniplite"
            IfErrors +3
            SetErrors
            Return
            ClearErrors
            WriteRegStr HKCU "${RUN}" "sniplite" '"$INSTDIR\${MAIN}" --login'
        ${Else}
            CreateShortcut "$R4" "$INSTDIR\${MAIN}" "--login"
        ${EndIf}
    ${Else}
        StrCmp $R5 "$INSTDIR\${MAIN}" 0 +2
        Delete "$R4"
        StrCmp $0 '"$INSTDIR\${MAIN}" --login' 0 +2
        DeleteRegValue HKCU "${RUN}" "sniplite"
        StrCmp $1 '"$INSTDIR\${MAIN}" --login' 0 +2
        DeleteRegValue HKCU "${RUN}" "sniplite-next"
    ${EndIf}
done:
FunctionEnd
