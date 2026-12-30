; SonicMorph — Sound-Reactive Visual Screen for OBS Studio 33+
; NSIS 3.x Windows x64 Installer Script (cross-platform buildable via makensis)

Unicode True
!include "MUI2.nsh"
!include "LogicLib.nsh"
!include "x64.nsh"
!include "FileFunc.nsh"

!ifndef APP_VERSION
  !define APP_VERSION "1.0.0"
!endif
!ifndef MODULE_NAME
  !define MODULE_NAME "obs-sonicmorph"
!endif
!ifndef DISPLAY_NAME
  !define DISPLAY_NAME "SonicMorph"
!endif
!ifndef STAGE_DIR
  !define STAGE_DIR "..\..\release\staging\obs-sonicmorph"
!endif
!ifndef LICENSE_FILE
  !define LICENSE_FILE "..\..\LICENSE"
!endif
!ifndef OUT_FILE
  !define OUT_FILE "..\..\release\packages\obs-sonicmorph-${APP_VERSION}-windows-x64-Installer.exe"
!endif

Name "${DISPLAY_NAME} ${APP_VERSION} for OBS Studio 33+"
OutFile "${OUT_FILE}"
RequestExecutionLevel admin
SetCompressor /SOLID lzma
InstallDir "$PROGRAMFILES64\obs-studio" ; overridden in .onInit to C:\ProgramData\obs-studio\plugins

VIProductVersion "${APP_VERSION}.0"
VIAddVersionKey "ProductName" "${DISPLAY_NAME} for OBS Studio 33+"
VIAddVersionKey "CompanyName" "der12300"
VIAddVersionKey "LegalCopyright" "Copyright (C) 2026 der12300 (GPL-2.0-or-later)"
VIAddVersionKey "FileDescription" "${DISPLAY_NAME} OBS Studio 33+ Plugin Installer"
VIAddVersionKey "FileVersion" "${APP_VERSION}.0"
VIAddVersionKey "ProductVersion" "${APP_VERSION}.0"

!define UNINST_REG_KEY "Software\Microsoft\Windows\CurrentVersion\Uninstall\${MODULE_NAME}"
!define UNINST_DIR "$APPDATA\obs-studio\plugin-uninstallers\${MODULE_NAME}"

; Modern UI 2 Configuration
!define MUI_ABORTWARNING
!define MUI_WELCOMEPAGE_TITLE "Welcome to ${DISPLAY_NAME} ${APP_VERSION} Setup"
!define MUI_WELCOMEPAGE_TEXT "This wizard will install ${DISPLAY_NAME} (${MODULE_NAME}), a lightweight GPU sound-reactive visual screen plugin for OBS Studio 33+ on Windows x64.$\r$\n$\r$\nOptimized for NVIDIA RTX 30/40-series GPUs, live Qt6 dock customization, PNG/shape overlays, and Streamer.bot control.$\r$\n$\r$\nPlease close OBS Studio before continuing."
!define MUI_DIRECTORYPAGE_TEXT_TOP "Keep the default ProgramData path for standard or Steam OBS Studio 33+.$\r$\nFor Portable OBS Studio 33+, click Browse and select your portable OBS root folder (containing portable_mode.txt or user.ini)."
!define MUI_FINISHPAGE_TITLE "${DISPLAY_NAME} ${APP_VERSION} Installed"
!define MUI_FINISHPAGE_TEXT "Setup has installed ${DISPLAY_NAME} for OBS Studio 33+.$\r$\n$\r$\nHow to get started in OBS Studio 33+:$\r$\n1. Launch OBS Studio and click '+' under Sources -> SonicMorph Sound-Reactive Screen.$\r$\n2. Open 'Docks -> SonicMorph' in the OBS top menu bar to reveal the live control panel.$\r$\n3. Drop a PNG logo in the Graphics tab or customize colors, shapes, and Streamer.bot commands."

!insertmacro MUI_PAGE_WELCOME
!insertmacro MUI_PAGE_LICENSE "${LICENSE_FILE}"
!define MUI_PAGE_CUSTOMFUNCTION_LEAVE OnDirPageLeave
!insertmacro MUI_PAGE_DIRECTORY
!insertmacro MUI_PAGE_INSTFILES
!insertmacro MUI_PAGE_FINISH

!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_UNPAGE_FINISH

!insertmacro MUI_LANGUAGE "English"

Var IsPortableInstall
Var ResolvedPluginDir

Function .onInit
  ${IfNot} ${RunningX64}
    MessageBox MB_ICONSTOP|MB_OK "${DISPLAY_NAME} requires 64-bit Windows 10 or 11 (x64) and OBS Studio 33+."
    Abort
  ${EndIf}
  SetRegView 64
  SetShellVarContext all
  ; Under SetShellVarContext all, $APPDATA resolves to CSIDL_COMMON_APPDATA (C:\ProgramData)
  StrCpy $INSTDIR "$APPDATA\obs-studio\plugins"
  StrCpy $IsPortableInstall "0"

  ; Check if OBS Studio (obs64.exe) is currently running
  ${IfNot} ${Silent}
    nsExec::ExecToStack 'cmd.exe /C tasklist /FI "IMAGENAME eq obs64.exe" /NH | find /I "obs64.exe"'
    Pop $0
    Pop $1
    ${If} $0 == 0
      MessageBox MB_ICONEXCLAMATION|MB_OKCANCEL "OBS Studio (obs64.exe) appears to be running.$\r$\n$\r$\nPlease save your work and close OBS Studio before installing ${DISPLAY_NAME}. Click OK to continue anyway or Cancel to exit Setup." IDOK +2
      Abort
    ${EndIf}
  ${EndIf}
FunctionEnd

Function un.onInit
  SetRegView 64
  SetShellVarContext all
FunctionEnd

Function OnDirPageLeave
  SetShellVarContext all
  StrCpy $IsPortableInstall "0"

  ; Detect Portable OBS 33+ root folder (contains bin\64bit\obs64.exe + portable_mode.txt or user.ini)
  ${If} ${FileExists} "$INSTDIR\bin\64bit\obs64.exe"
    ${If} ${FileExists} "$INSTDIR\portable_mode.txt"
    ${OrIf} ${FileExists} "$INSTDIR\user.ini"
      StrCpy $IsPortableInstall "1"
      Return
    ${Else}
      ${IfNot} ${Silent}
        MessageBox MB_ICONQUESTION|MB_YESNO "The selected folder is a standard (non-portable) OBS Studio program directory.$\r$\n$\r$\nOBS Studio 33+ loads plugins from ProgramData instead:$\r$\n  $APPDATA\obs-studio\plugins$\r$\n$\r$\nClick Yes to use the recommended ProgramData folder, or No to choose a different folder." IDYES UseDefaultDir
        Abort
      UseDefaultDir:
      ${EndIf}
      StrCpy $INSTDIR "$APPDATA\obs-studio\plugins"
      Return
    ${EndIf}
  ${EndIf}
FunctionEnd

Section "Install ${DISPLAY_NAME}" SecMain
  SetRegView 64
  SetShellVarContext all

  ; Determine exact target plugin folder (OBS 33+ flattened layout)
  ${If} ${FileExists} "$INSTDIR\bin\64bit\obs64.exe"
    ${If} ${FileExists} "$INSTDIR\portable_mode.txt"
    ${OrIf} ${FileExists} "$INSTDIR\user.ini"
      StrCpy $IsPortableInstall "1"
    ${EndIf}
  ${EndIf}

  ${If} $IsPortableInstall == "1"
    StrCpy $ResolvedPluginDir "$INSTDIR\plugins\${MODULE_NAME}"
    ; Clean up any legacy portable OBS 28-32 paths
    Delete "$INSTDIR\obs-plugins\64bit\${MODULE_NAME}.dll"
    Delete "$INSTDIR\obs-plugins\64bit\${MODULE_NAME}.pdb"
    RMDir /r "$INSTDIR\data\obs-plugins\${MODULE_NAME}"
  ${Else}
    StrCpy $ResolvedPluginDir "$INSTDIR\${MODULE_NAME}"
  ${EndIf}

  ; Clean up legacy Program Files OBS paths (deprecated in OBS 28+, removed in OBS 34+)
  Delete "$PROGRAMFILES64\obs-studio\obs-plugins\64bit\${MODULE_NAME}.dll"
  Delete "$PROGRAMFILES64\obs-studio\obs-plugins\64bit\${MODULE_NAME}.pdb"
  RMDir /r "$PROGRAMFILES64\obs-studio\data\obs-plugins\${MODULE_NAME}"

  ; Clean up legacy bin\64bit\ subfolder if present
  Delete "$ResolvedPluginDir\bin\64bit\${MODULE_NAME}.dll"
  Delete "$ResolvedPluginDir\bin\64bit\${MODULE_NAME}.pdb"
  RMDir "$ResolvedPluginDir\bin\64bit"
  RMDir "$ResolvedPluginDir\bin"

  ; Install OBS 33+ flattened plugin files: <plugin>\<plugin>.dll + <plugin>\data\*
  SetOutPath "$ResolvedPluginDir"
  File "${STAGE_DIR}\${MODULE_NAME}.dll"

  SetOutPath "$ResolvedPluginDir\data"
  File /r "${STAGE_DIR}\data\*.*"

  ; Place uninstaller outside OBS's plugin scan directory
  CreateDirectory "${UNINST_DIR}"
  WriteUninstaller "${UNINST_DIR}\Uninstall-${MODULE_NAME}.exe"

  ; Register in Windows Settings -> Apps (64-bit HKLM)
  WriteRegStr HKLM "${UNINST_REG_KEY}" "DisplayName" "${DISPLAY_NAME} (${MODULE_NAME}) for OBS Studio 33+"
  WriteRegStr HKLM "${UNINST_REG_KEY}" "DisplayVersion" "${APP_VERSION}"
  WriteRegStr HKLM "${UNINST_REG_KEY}" "Publisher" "der12300"
  WriteRegStr HKLM "${UNINST_REG_KEY}" "URLInfoAbout" "https://github.com/der12300/obs-sonicmorph"
  WriteRegStr HKLM "${UNINST_REG_KEY}" "InstallLocation" "$ResolvedPluginDir"
  WriteRegStr HKLM "${UNINST_REG_KEY}" "UninstallString" '"${UNINST_DIR}\Uninstall-${MODULE_NAME}.exe"'
  WriteRegStr HKLM "${UNINST_REG_KEY}" "QuietUninstallString" '"${UNINST_DIR}\Uninstall-${MODULE_NAME}.exe" /S'
  WriteRegDWORD HKLM "${UNINST_REG_KEY}" "NoModify" 1
  WriteRegDWORD HKLM "${UNINST_REG_KEY}" "NoRepair" 1

  ${GetSize} "$ResolvedPluginDir" "/S=0K" $0 $1 $2
  IntFmt $0 "0x%08X" $0
  WriteRegDWORD HKLM "${UNINST_REG_KEY}" "EstimatedSize" "$0"
SectionEnd

Section "Uninstall"
  SetRegView 64
  SetShellVarContext all

  ReadRegStr $0 HKLM "${UNINST_REG_KEY}" "InstallLocation"
  ${If} $0 != ""
    RMDir /r "$0"
  ${Else}
    RMDir /r "$APPDATA\obs-studio\plugins\${MODULE_NAME}"
  ${EndIf}

  Delete "${UNINST_DIR}\Uninstall-${MODULE_NAME}.exe"
  RMDir "${UNINST_DIR}"
  RMDir "$APPDATA\obs-studio\plugin-uninstallers"
  DeleteRegKey HKLM "${UNINST_REG_KEY}"
SectionEnd
