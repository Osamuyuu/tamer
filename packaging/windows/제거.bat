@echo off
setlocal
rem Tamer VST3 uninstaller
set "DST=%CommonProgramW6432%\VST3\Tamer.vst3"
rem (see the installer: the path reaches PowerShell through the environment)
set "TAMER_SELF=%~f0"
if not exist "%DST%" (
    echo Not installed: %DST%
    goto :end
)

rem "/elevated" marks the copy of this script that was started with administrator rights below (it never asks again)
if /i "%~1"=="/elevated" goto :remove

rem set while the outcome depends on a copy that was started with administrator rights
set "ASKED=1"
net session >nul 2>&1
if %errorlevel% neq 0 (
    echo Asking for administrator permission - click "Yes" in the Windows prompt...
    powershell -NoProfile -Command "try { Start-Process -FilePath $env:TAMER_SELF -ArgumentList '/elevated' -Verb RunAs -Wait -ErrorAction Stop } catch { Write-Host ('  reason: ' + $_.Exception.Message); exit 1 }"
    if errorlevel 1 (
        echo [FAIL] Administrator permission was not granted. Nothing was removed.
        goto :end
    )
    goto :verify
)
set "ASKED="

:remove
rem The Tamer.vst3 folder or, from another way of installing, one file of that name. A program that has Tamer
rem loaded keeps the plug-in file locked: then nothing is removed (not the rest of the folder around it either).
set "OLD=%DST%\Contents\x86_64-win\Tamer.vst3"
if not exist "%DST%\" set "OLD=%DST%"
if exist "%OLD%" (
    rem a file copied by hand can be read-only: it could not be opened below either, and is not in use
    attrib -r "%OLD%" >nul 2>&1
    2>nul ( >>"%OLD%" (call ) ) || goto :removed
)
if exist "%DST%\" (rmdir /s /q "%DST%" >nul 2>&1) else (del /f /q "%DST%" >nul 2>&1)
:removed
if /i "%~1"=="/elevated" exit /b

:verify
if not exist "%DST%" goto :ok
echo [FAIL] Could not remove %DST%
echo        Close Studio One and any other program that has Tamer loaded, then run this again.
if defined ASKED echo        If no program has Tamer open: Windows may not have started the administrator step from this folder.
if defined ASKED echo        Copy this folder to a simple path such as C:\Tamer and run it again.
goto :end
:ok
echo [OK] Removed %DST%
:end
if /i not "%~1"=="/nopause" pause
