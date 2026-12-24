# SPDX-License-Identifier: Apache-2.0
Unicode true
RequestExecutionLevel user
!include "LogicLib.nsh"
!include "x64.nsh"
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
!macro CloseTray
  StrCpy $0 0
  loop:
    FindWindow $0 "${APP}Native" "" 0 $0
    StrCmp $0 0 trayDone
    System::Call 'user32::GetWindowTextW(p r0, w .r1, i 64)'
    StrCpy $1 $1 11
    StrCmp $1 "BrightWheel" 0 loop
    SendMessage $0 0x0010 0 0 /TIMEOUT=2000
    StrCpy $2 50
  wait:
    System::Call 'user32::IsWindow(p r0)i.r1'
    StrCmp $1 0 closed
    Sleep 100
    IntOp $2 $2 - 1
    IntCmp $2 0 busy wait wait
  busy:
    MessageBox MB_ICONSTOP "Exit ${APP} from its tray menu and try again." /SD IDOK
    SetErrorLevel 1
    Quit
  closed:
    Sleep 250
  trayDone:
!macroend

!ifndef MAKE_REMOVER
Function .onInit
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
  !insertmacro CloseTray
  ClearErrors
  SetOutPath "$INSTDIR"
  IfErrors failed
  File /oname=${APP}.exe "BrightWheel.exe"
  File "LICENSE"
  !ifdef PACKAGED_UNINSTALLER
    File "Uninstall.exe"
  !else
    WriteUninstaller "$INSTDIR\Uninstall.exe"
  !endif
  IfErrors failed
  CreateShortcut "$SMPROGRAMS\${APP}.lnk" "$INSTDIR\${APP}.exe" "" "$INSTDIR\${APP}.exe" 0
  WriteRegStr HKCU "${ARP}" "DisplayName" "${APP}"
  WriteRegStr HKCU "${ARP}" "DisplayIcon" "$INSTDIR\${APP}.exe,0"
  WriteRegStr HKCU "${ARP}" "InstallLocation" "$INSTDIR"
  WriteRegStr HKCU "${ARP}" "UninstallString" '"$INSTDIR\Uninstall.exe"'
  WriteRegDWORD HKCU "${ARP}" "NoModify" 1
  WriteRegDWORD HKCU "${ARP}" "NoRepair" 1
  IfErrors failed
  IfSilent done
  Exec '"$INSTDIR\${APP}.exe"'
  IfErrors failed
  Goto done
  failed:
    MessageBox MB_ICONSTOP "Setup could not finish. Close ${APP} and retry." /SD IDOK
    SetErrorLevel 1
    Quit
  done:
SectionEnd
!endif

!ifndef PACKAGED_UNINSTALLER
Section "Uninstall"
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
  !insertmacro CloseTray
  SetOutPath "$TEMP"
  ClearErrors
  Delete "$INSTDIR\${APP}.exe"
  IfFileExists "$INSTDIR\${APP}.exe" locked
  ReadRegStr $4 HKCU "${RUN}" "${APP}"
  StrCmp $4 '"$INSTDIR\${APP}.exe"' 0 +2
  DeleteRegValue HKCU "${RUN}" "${APP}"
  DeleteRegValue HKCU "Software\${APP}" "Step"
  DeleteRegValue HKCU "Software\${APP}" "Flux"
  DeleteRegKey /ifempty HKCU "Software\${APP}"
  Delete "$SMPROGRAMS\${APP}.lnk"
  Delete "$INSTDIR\LICENSE"
  Delete "$INSTDIR\Uninstall.exe"
  RMDir "$INSTDIR"
  DeleteRegKey HKCU "${ARP}"
  Goto done
  locked:
    MessageBox MB_ICONSTOP "Close ${APP} and run Uninstall again." /SD IDOK
    SetErrorLevel 1
    Quit
  done:
SectionEnd
!endif
