@echo off
setlocal
cd /d "%~dp0.."
set "GTB_TEST_RELEASE=1"
rem Match packaged release builds; never embed build-machine source locations.
set "RUSTFLAGS=%RUSTFLAGS% --remap-path-prefix=%USERPROFILE%=~"
call tests-tauri\run.cmd
exit /b %ERRORLEVEL%
