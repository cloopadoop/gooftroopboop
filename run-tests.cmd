@echo off
rem Goof Troop Boop engine test lane: regression suite, driver profile/reader, ASM,
rem source repair and every tests\test_*.py. Builds nothing - run
rem build-engine.bat first if the engine changed.
rem Log: tests\run-tests.log   (the regression suite also writes tests\regression.log)
setlocal
cd /d "%~dp0"
set "LOG=tests\run-tests.log"
if defined GTB_ENGINE_TEST_LOG set "LOG=%GTB_ENGINE_TEST_LOG%"
type nul > "%LOG%" 2>nul || (
  echo ERROR: cannot open engine test log.
  exit /b 1
)
call :run > "%LOG%" 2>&1
set "TEST_EXIT=%ERRORLEVEL%"
type "%LOG%"
exit /b %TEST_EXIT%

:run
rem ffmpeg for the MP3 export test: an explicit GTB_FFMPEG wins, then the copy
rem the studio keeps beside its sidecar, then PATH (the engine's own fallback).
if not defined GTB_FFMPEG if exist "studio\src-tauri\bin\ffmpeg.exe" set "GTB_FFMPEG=%CD%\studio\src-tauri\bin\ffmpeg.exe"
if not defined GTB_SOUNDBANK (
  echo ERROR: set GTB_SOUNDBANK to your compatible local SPC fixture.
  exit /b 1
)
if not exist "%GTB_SOUNDBANK%" (
  echo ERROR: GTB_SOUNDBANK fixture is missing.
  exit /b 1
)
if not defined GTB_TEST_ROM (
  echo ERROR: set GTB_TEST_ROM to your compatible local ROM fixture.
  exit /b 1
)
if not exist "%GTB_TEST_ROM%" (
  echo ERROR: GTB_TEST_ROM fixture is missing.
  exit /b 1
)
echo [1/5] regression suite
call python tests\regression.py || exit /b 1
echo Generic MIDI timing, ties and control boundaries
if not defined GTB_CLI set "GTB_CLI=%CD%\build\win-x64\bin\Release\GTBoop-cli.exe"
if not exist build\test-artifacts\midi-converter-current mkdir build\test-artifacts\midi-converter-current
call python tests\midi_conversion_regression.py --work build\test-artifacts\midi-converter-current || exit /b 1
echo [2/5] driver profile
build\win-x64\bin\gtb-driver-profile-test.exe || exit /b 1
echo Compatibility policy validation and persistence contract
build\win-x64\bin\gtb-compatibility-policy-test.exe || exit /b 1
echo Early driver patch installation and rejection
build\win-x64\bin\gtb-early-driver-patch-test.exe "%GTB_SOUNDBANK%" || exit /b 1
echo Legacy reader operand and family controls
build\win-x64\bin\gtb-model-test.exe --legacy-noops || exit /b 1
echo [3/5] ASM parser + engine
call python tests\asm_regression.py --parser-only || exit /b 1
call python tests\asm_regression.py --engine || exit /b 1
echo [4/5] source repair
call python tests\source_repair_regression.py || exit /b 1
echo [5/5] engine test_*.py
for %%T in ("tests\test_*.py") do (
  echo Running %%~nxT
  call python "%%~fT" || exit /b 1
)
echo All engine test lanes passed.
exit /b 0
