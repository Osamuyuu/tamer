@echo off
setlocal
rem Tamer VST3 uninstaller
set "DST=%CommonProgramW6432%\VST3\Tamer.vst3"
set "DLL=Contents\x86_64-win\Tamer.vst3"
rem (see the installer: the path reaches PowerShell through the environment)
set "TAMER_SELF=%~f0"
if not exist "%DST%" (
    echo Not installed: %DST%
    goto :end
)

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

rem a host that has Tamer loaded keeps the file open: remove everything or nothing
if exist "%DST%\%DLL%" (
    2>nul (>>"%DST%\%DLL%" echo off) || goto :busy
)
rmdir /s /q "%DST%"
:busy
if /i "%~1"=="/elevated" exit /b

:verify
if exist "%DST%" (
    echo [FAIL] Could not remove %DST%
    echo        It is probably in use: close Studio One ^(and any other program that has Tamer loaded^), then run this again.
) else (
    echo [OK] Removed %DST%
)
:end
if /i not "%~1"=="/nopause" pause
