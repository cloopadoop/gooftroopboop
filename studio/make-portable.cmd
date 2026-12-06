@echo off
rem Build the portable ZIP: release exe + minimal sidecar set + VC++ runtime.
rem Prereqs: populate-sidecars.cmd, then npm run build + `npx tauri build`
rem (or at least a release exe).
rem Output: dist-portable\GoofTroopBoop-<version>-portable.zip; log in
rem make-portable.log. The version comes from src-tauri\tauri.conf.json.
rem
rem The minimal sidecar set was determined empirically:
rem   gtb-engine.exe + Qt6Core.dll                  -> editor engine
rem The user's compatible soundbank is supplied separately, never distributed.
rem   GTBoop-cli.exe (no Qt dependency)              -> generic MIDI import
rem   msvcp140(_1).dll, vcruntime140(_1).dll         -> VC++ runtime for the
rem     engine/Qt (bin\) and the app exe (next to it); a clean Windows lacks them
rem ffmpeg.exe (217 MB) is deliberately NOT bundled; MP3 export falls back
rem to PATH and the UI explains. WAV export needs nothing.
setlocal EnableExtensions
cd /d "%~dp0"
set "LOG=%~dp0make-portable.log"
set "PORTABLE_ROOT=dist-portable"
if defined GTB_PORTABLE_ROOT set "PORTABLE_ROOT=%GTB_PORTABLE_ROOT%"
set "OUT=%PORTABLE_ROOT%\Goof Troop Boop"
set "APP_EXE=src-tauri\target\release\goof-troop-boop.exe"
if defined GTB_PACKAGE_APP set "APP_EXE=%GTB_PACKAGE_APP%"
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
set "MISSING=0"
echo [%date% %time%] make-portable > "%LOG%"

set "VER="
for /f "usebackq delims=" %%V in (`node -p "require('./src-tauri/tauri.conf.json').version"`) do set "VER=%%V"
if not defined VER (
  echo ERROR: could not read the version from src-tauri\tauri.conf.json >> "%LOG%"
  goto :fail
)
echo version %VER% >> "%LOG%"

rem Required notices are supplied alongside the app; a build alone is not enough.
set "PRODUCT_LICENSE=%~dp0..\LICENSE"
if defined GTB_PRODUCT_LICENSE set "PRODUCT_LICENSE=%GTB_PRODUCT_LICENSE%"
if not exist "%PRODUCT_LICENSE%" (
  echo ERROR: product license missing >> "%LOG%"
  goto :fail
)
if not exist "public\fonts\LICENSE.txt" (
  echo ERROR: bundled font license missing >> "%LOG%"
  goto :fail
)
if not exist "package-notices\THIRD-PARTY-NOTICES.txt" (
  echo ERROR: third-party distribution notices missing >> "%LOG%"
  goto :fail
)
if not exist "package-notices\SOURCE-AND-RELINKING.md" (
  echo ERROR: library source and replacement instructions missing >> "%LOG%"
  goto :fail
)
if not defined GTB_APP_SOURCE_ARCHIVE (
  echo ERROR: set GTB_APP_SOURCE_ARCHIVE to the matching complete application source ZIP >> "%LOG%"
  goto :fail
)
if not exist "%GTB_APP_SOURCE_ARCHIVE%" (
  echo ERROR: corresponding application source ZIP missing >> "%LOG%"
  goto :fail
)
if not defined GTB_QT_SOURCE_ARCHIVE (
  echo ERROR: set GTB_QT_SOURCE_ARCHIVE to the matching QtBase source archive >> "%LOG%"
  goto :fail
)
if not exist "%GTB_QT_SOURCE_ARCHIVE%" (
  echo ERROR: corresponding QtBase source archive missing >> "%LOG%"
  goto :fail
)

if not exist "%APP_EXE%" (
  echo ERROR: release exe missing - run: npx tauri build >> "%LOG%"
  goto :fail
)

call :find_vcrt
if not defined VCRT (
  echo ERROR: VC++ runtime DLLs not found in an installed Visual Studio redist >> "%LOG%"
  goto :fail
)

rem Never remove an earlier package or user-added files implicitly.
if exist "%PORTABLE_ROOT%" (
  echo ERROR: dist-portable already exists; preserve or remove it explicitly before packaging >> "%LOG%"
  goto :fail
)
mkdir "%OUT%\bin"
call :copy "%APP_EXE%" "%OUT%\Goof Troop Boop.exe"
for %%F in (gtb-engine.exe Qt6Core.dll GTBoop-cli.exe) do call :copy "src-tauri\bin\%%F" "%OUT%\bin\%%F"
for %%F in (msvcp140.dll msvcp140_1.dll vcruntime140.dll vcruntime140_1.dll) do call :copy "%VCRT%\%%F" "%OUT%\bin\%%F"
rem the app exe itself imports the vcruntime pair
for %%F in (vcruntime140.dll vcruntime140_1.dll) do call :copy "%VCRT%\%%F" "%OUT%\%%F"
call :copy BETA-NOTES.md "%OUT%\BETA-NOTES.md"
call :copy "%PRODUCT_LICENSE%" "%OUT%\LICENSE.txt"
call :copy "public\fonts\LICENSE.txt" "%OUT%\LICENSE-RobotoMono.txt"
call :copy "package-notices\THIRD-PARTY-NOTICES.txt" "%OUT%\THIRD-PARTY-NOTICES.txt"
call :copy "package-notices\SOURCE-AND-RELINKING.md" "%OUT%\SOURCE-AND-RELINKING.md"
call :copy "%GTB_APP_SOURCE_ARCHIVE%" "%OUT%\gooftroopboop-source.zip"
call :copy "%GTB_QT_SOURCE_ARCHIVE%" "%OUT%\qtbase-source.tar.gz"
if not "%MISSING%"=="0" goto :fail
(
  echo On first run the app asks for your own Goof Troop ^(USA^) ROM and builds the instrument sounds from it.
  echo They are saved in %%APPDATA%%\Goof Troop Boop, so later versions reuse them.
  echo No game soundbank, ROM, tester project or music pack is included.
  echo.
  echo MP3 export needs ffmpeg: install it on PATH or drop ffmpeg.exe into the bin folder.
  echo WAV export works out of the box.
) > "%OUT%\README.txt"

rem Refuse to package build-machine paths: the exes must be built with
rem build-release.cmd (Rust path remap) and an engine build that trims
rem __FILE__ (the top-level CMakeLists does this for MSVC).
set "LEAK=0"
for %%E in ("%OUT%\Goof Troop Boop.exe" "%OUT%\bin\gtb-engine.exe" "%OUT%\bin\GTBoop-cli.exe") do (
  findstr /m /i /c:"%USERPROFILE%" "%%~E" >nul 2>&1 && (
    echo ERROR: %%~nxE contains this machine's user-profile path - rebuild it with build-release.cmd / build-engine.bat >> "%LOG%"
    set "LEAK=1"
  )
)
if not "%LEAK%"=="0" goto :fail
echo path check: no user-profile paths in the packaged exes >> "%LOG%"

"%SystemRoot%\System32\tar.exe" -a -c -f "%PORTABLE_ROOT%\GoofTroopBoop-%VER%-portable.zip" -C "%PORTABLE_ROOT%" "Goof Troop Boop" >> "%LOG%" 2>&1
if errorlevel 1 (
  echo ERROR: zip failed >> "%LOG%"
  goto :fail
)
echo Done: %PORTABLE_ROOT%\GoofTroopBoop-%VER%-portable.zip >> "%LOG%"
echo Done: %PORTABLE_ROOT%\GoofTroopBoop-%VER%-portable.zip
exit /b 0

:fail
echo FAILED >> "%LOG%"
echo FAILED - see %LOG%
type "%LOG%"
exit /b 1

rem ---- helpers -----------------------------------------------------------------
rem copy <source> <destination file>, logging; a miss fails the build.
:copy
if not exist "%~1" (
  echo MISSING: %~1 - run populate-sidecars.cmd >> "%LOG%"
  set "MISSING=1"
  exit /b 1
)
copy /y "%~1" "%~2" >nul 2>> "%LOG%"
if errorlevel 1 (
  echo COPY FAILED: %~nx1 >> "%LOG%"
  set "MISSING=1"
  exit /b 1
)
echo copied %~nx2 [%~z1 bytes] >> "%LOG%"
exit /b 0

rem find_vcrt: x64 CRT redist of the newest Visual Studio install (vswhere
rem -sort lists newest first; -latest can pick a VS-shell product without
rem one). Runtime DLLs must never be sourced from System32.
:find_vcrt
set "VCRT="
rem vswhere's path contains "(x86)", which breaks cmd's parenthesized blocks
rem and for /f commands, so its answer goes through a temp file.
set "VCRT_LIST=%TEMP%\gtb-vcrt-%RANDOM%.txt"
if not exist "%VSWHERE%" exit /b 0
"%VSWHERE%" -all -sort -products * -find "VC\Redist\MSVC\*\x64\Microsoft.VC*.CRT" > "%VCRT_LIST%" 2>> "%LOG%"
for /f "usebackq delims=" %%D in ("%VCRT_LIST%") do if not defined VCRT if exist "%%D\vcruntime140_1.dll" set "VCRT=%%D"
del "%VCRT_LIST%" 2>nul
if defined VCRT echo VC++ runtime: installed Visual Studio redist >> "%LOG%"
exit /b 0
