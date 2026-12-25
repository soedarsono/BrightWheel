# SPDX-License-Identifier: Apache-2.0
Unicode true
RequestExecutionLevel user
!include "LogicLib.nsh"
!include "x64.nsh"
!include "FileFunc.nsh"
!ifndef APP
!define APP "BrightWheel"
!endif
!define ARP "Software\Microsoft\Windows\CurrentVersion\Uninstall\${APP}"
!define RUN "Software\Microsoft\Windows\CurrentVersion\Run"
!define DIR "$LOCALAPPDATA\Programs\${APP}"
Name "${APP}"
Caption "Install ${APP}"
UninstallCaption "Uninstall ${APP}"
Icon "${NSISDIR}\Contrib\Graphics\Icons\arrow2-install.ico"
UninstallIcon "${NSISDIR}\Contrib\Graphics\Icons\arrow2-uninstall.ico"
SetCompressor /SOLID lzma
SetOverwrite on
SetDateSave off ; Keep installer bytes stable across rebuilds of identical files.
AutoCloseWindow true
ShowInstDetails nevershow
ShowUninstDetails nevershow
!ifdef MAKE_REMOVER
OutFile "MakeRemover.exe"
SilentInstall silent
Section
  WriteUninstaller "$EXEDIR\Uninstall.exe"
  IfErrors 0 +2
  SetErrorLevel 1
SectionEnd
!else
OutFile "Install.exe"
Page instfiles
!endif
UninstPage instfiles

# Ask the tray owner to exit normally so the desktop color is restored.
Var WasRunning
!macro CloseTray failed
  StrCpy $0 0
  loop:
    FindWindow $0 "${APP}Native" "" 0 $0
    StrCmp $0 0 trayDone
    System::Call 'user32::GetWindowTextW(p r0, w .r1, i 64)'
    StrCpy $1 $1 11
    StrCmp $1 "${APP}" 0 loop
    StrCpy $WasRunning 1
    SendMessage $0 0x0010 0 0 /TIMEOUT=2000
    StrCpy $2 50
  wait:
    System::Call 'user32::IsWindow(p r0)i.r1'
    StrCmp $1 0 closed
    Sleep 100
    IntOp $2 $2 - 1
    IntCmp $2 0 busy wait wait
  busy:
    Goto ${failed}
  closed:
    Sleep 250
  trayDone:
!macroend

!macro LockSetup
  System::Call 'kernel32::CreateMutexW(p 0, i 0, w "Local\${APP}Setup") p .r0 ?e'
  Pop $1
  ${If} $0 == 0
  ${OrIf} $1 == 183
    MessageBox MB_ICONSTOP "Another setup may be running. Try again later." /SD IDOK
    SetErrorLevel 1
    Abort
  ${EndIf}
!macroend

!ifndef MAKE_REMOVER
Var Stage
Var PreviousInstall
Var HadShortcut

# Staging and backups share the installation volume, so each rename is local.
!macro ReplaceFile file
  IfFileExists "$INSTDIR\${file}" 0 +2
  Rename "$INSTDIR\${file}" "$Stage\old-${file}"
  IfErrors rollback
  Rename "$Stage\${file}" "$INSTDIR\${file}"
  IfErrors rollback
!macroend

!macro RestoreFile file
  IfFileExists "$Stage\${file}" +2 0
  Delete "$INSTDIR\${file}"
  IfFileExists "$Stage\old-${file}" 0 +2
  Rename "$Stage\old-${file}" "$INSTDIR\${file}"
!macroend

Function .onInit
  !insertmacro LockSetup
  ${IfNot} ${RunningX64}
    MessageBox MB_ICONSTOP "This installer requires 64-bit Windows." /SD IDOK
    Abort
  ${EndIf}
  MessageBox MB_YESNO|MB_ICONQUESTION "Install or update ${APP} for your Windows account?$\r$\n$\r$\nThe app will open in the system tray. Your startup and color preferences will be preserved." /SD IDYES IDYES +2
  Abort
FunctionEnd

Section "Install"
  SetShellVarContext current
  SetRegView 64
  StrCpy $INSTDIR "${DIR}"
  ReadRegStr $PreviousInstall HKCU "${ARP}" "InstallLocation"
  IfFileExists "$SMPROGRAMS\${APP}.lnk" 0 +2
  StrCpy $HadShortcut 1
  ClearErrors
  CreateDirectory "$INSTDIR"
  IfErrors failed
  GetTempFileName $Stage "$INSTDIR"
  IfErrors failed
  Delete "$Stage"
  SetOutPath "$Stage"
  IfErrors failed
  File /oname=${APP}.exe "BrightWheel.exe"
  File "LICENSE"
  !ifdef PACKAGED_UNINSTALLER
    File "Uninstall.exe"
  !else
    WriteUninstaller "$Stage\Uninstall.exe"
  !endif
  SetOutPath "$INSTDIR"
  IfErrors cleanupFailed
  !insertmacro CloseTray cleanupFailed
  ClearErrors
  !insertmacro ReplaceFile "${APP}.exe"
  !insertmacro ReplaceFile "LICENSE"
  !insertmacro ReplaceFile "Uninstall.exe"
  CreateShortcut "$SMPROGRAMS\${APP}.lnk" "$INSTDIR\${APP}.exe" "" "$INSTDIR\${APP}.exe" 0
  WriteRegStr HKCU "${ARP}" "DisplayName" "${APP}"
  WriteRegStr HKCU "${ARP}" "DisplayIcon" "$INSTDIR\${APP}.exe,0"
  WriteRegStr HKCU "${ARP}" "InstallLocation" "$INSTDIR"
  WriteRegStr HKCU "${ARP}" "UninstallString" '"$INSTDIR\Uninstall.exe"'
  WriteRegDWORD HKCU "${ARP}" "NoModify" 1
  WriteRegDWORD HKCU "${ARP}" "NoRepair" 1
  IfErrors rollback
  # Preserve opt-in when upgrading from a downloaded standalone copy.
  ReadRegStr $4 HKCU "${RUN}" "${APP}"
  ${If} $4 != ""
    ${GetFileName} "$4" $5
    ${If} $5 == '${APP}.exe"'
    ${OrIf} $5 == '${APP}.exe'
      ClearErrors
      WriteRegStr HKCU "${RUN}" "${APP}" '"$INSTDIR\${APP}.exe"'
      IfErrors rollback
    ${EndIf}
  ${EndIf}
  Delete "$Stage\old-${APP}.exe"
  Delete "$Stage\old-LICENSE"
  Delete "$Stage\old-Uninstall.exe"
  RMDir "$Stage"
  IfSilent done
  ClearErrors
  Exec '"$INSTDIR\${APP}.exe"'
  IfErrors failed
  Goto done
  rollback:
    !insertmacro RestoreFile "Uninstall.exe"
    !insertmacro RestoreFile "LICENSE"
    !insertmacro RestoreFile "${APP}.exe"
    StrCmp $PreviousInstall "" 0 +2
    DeleteRegKey HKCU "${ARP}"
    StrCmp $HadShortcut 1 +2
    Delete "$SMPROGRAMS\${APP}.lnk"
    StrCmp $WasRunning 1 0 cleanupFailed
    StrCmp $PreviousInstall "$INSTDIR" 0 cleanupFailed
    Exec '"$INSTDIR\${APP}.exe"'
  cleanupFailed:
    Delete "$Stage\${APP}.exe"
    Delete "$Stage\LICENSE"
    Delete "$Stage\Uninstall.exe"
    RMDir "$Stage"
  failed:
    MessageBox MB_ICONSTOP "Setup could not finish. Close ${APP} and retry." /SD IDOK
    SetErrorLevel 1
    Quit
  done:
SectionEnd
!endif

!ifndef PACKAGED_UNINSTALLER
Section "Uninstall"
  !insertmacro LockSetup
  SetShellVarContext current
  SetRegView 64
  # Never use the directory of a downloaded uninstaller as the removal target.
  StrCpy $INSTDIR "${DIR}"
  ReadRegStr $3 HKCU "${ARP}" "InstallLocation"
  StrCmp $3 "$INSTDIR" found
  MessageBox MB_ICONINFORMATION "No installation of ${APP} was found for this account." /SD IDOK
  Quit
  found:
  MessageBox MB_YESNO|MB_DEFBUTTON2|MB_ICONQUESTION "Remove ${APP}, its Start menu shortcut and saved preferences from this account?" /SD IDYES IDYES +2
  Quit
  !insertmacro CloseTray locked
  SetOutPath "$TEMP"
  ClearErrors
  Delete "$INSTDIR\${APP}.exe"
  IfFileExists "$INSTDIR\${APP}.exe" locked
  Delete "$SMPROGRAMS\${APP}.lnk"
  Delete "$INSTDIR\LICENSE"
  IfFileExists "$SMPROGRAMS\${APP}.lnk" locked
  IfFileExists "$INSTDIR\LICENSE" locked
  ReadRegStr $4 HKCU "${RUN}" "${APP}"
  StrCmp $4 '"$INSTDIR\${APP}.exe"' 0 +2
  DeleteRegValue HKCU "${RUN}" "${APP}"
  DeleteRegValue HKCU "Software\${APP}" "Step"
  DeleteRegValue HKCU "Software\${APP}" "Flux"
  DeleteRegKey /ifempty HKCU "Software\${APP}"
  Delete "$INSTDIR\Uninstall.exe"
  IfFileExists "$INSTDIR\Uninstall.exe" locked
  RMDir "$INSTDIR"
  ClearErrors
  DeleteRegKey HKCU "${ARP}"
  IfErrors locked
  Goto done
  locked:
    MessageBox MB_ICONSTOP "Close ${APP} and run Uninstall again." /SD IDOK
    SetErrorLevel 1
    Quit
  done:
SectionEnd
!endif
