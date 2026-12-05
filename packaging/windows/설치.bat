@echo off
setlocal
rem Tamer VST3 installer: copies the Tamer.vst3 folder next to this file into C:\Program Files\Common Files\VST3
set "SRC=%~dp0Tamer.vst3"
set "DST=%CommonProgramW6432%\VST3\Tamer.vst3"
set "DLL=Contents\x86_64-win\Tamer.vst3"
rem the elevation below gets this file's path from the environment, not pasted into the PowerShell command
rem (a ' in the path would end the PowerShell string there)
set "TAMER_SELF=%~f0"

if not exist "%SRC%\%DLL%" (
    echo [FAIL] Tamer.vst3 folder not found next to this file.
    goto :end
)

net session >nul 2>&1
if %errorlevel% neq 0 (
    echo Asking for administrator permission - click "Yes" in the Windows prompt...
    powershell -NoProfile -Command "try { Start-Process -FilePath $env:TAMER_SELF -ArgumentList '/elevated' -Verb RunAs -Wait -ErrorAction Stop } catch { Write-Host ('  reason: ' + $_.Exception.Message); exit 1 }"
    if errorlevel 1 (
        echo [FAIL] Administrator permission was not granted. Nothing was installed.
        goto :end
    )
    goto :verify
)

rem a host that has Tamer loaded keeps the file open: leave the old install whole instead of replacing half of it
if exist "%DST%\%DLL%" (
    2>nul (>>"%DST%\%DLL%" echo off) || goto :busy
)
if exist "%DST%" rmdir /s /q "%DST%"
xcopy "%SRC%" "%DST%\" /e /i /q /y >nul
:busy
if /i "%~1"=="/elevated" exit /b

:verify
if not exist "%DST%\%DLL%" (
    echo [FAIL] Not found after install: %DST%
    goto :end
)
rem "installed" means: the file in place is the one from this folder, byte for byte
fc /b "%SRC%\%DLL%" "%DST%\%DLL%" >nul 2>&1
if errorlevel 1 (
    echo [FAIL] The Tamer in %DST% is not this version.
    echo        It is probably in use: close Studio One ^(and any other program that has Tamer loaded^), then run this again.
    goto :end
)
echo [OK] Installed: %DST%
echo Start or restart Studio One. Look for Tamer ^(vendor: Osamuyuu^).
:end
if /i not "%~1"=="/nopause" pause
