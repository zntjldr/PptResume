@echo off
rem Build PptResume with MinGW-w64 (g++). Output: ..\dist\PptResume.exe
rem The workspace ships a portable MinGW-w64 (..\tools\w64devkit-sfx.exe); it is
rem extracted to ..\tools\w64devkit automatically on the first build.
setlocal enabledelayedexpansion
set "ROOT=%~dp0"
set "SRC=%ROOT%src"
set "BUILD=%ROOT%build"
set "OUT=%ROOT%..\dist"
set "TOOLS=%ROOT%..\tools"
set "MINGW="
if exist "%TOOLS%\w64devkit\bin\g++.exe" set "MINGW=%TOOLS%\w64devkit\bin"
if not defined MINGW if exist "%TOOLS%\w64devkit\w64devkit\bin\g++.exe" set "MINGW=%TOOLS%\w64devkit\w64devkit\bin"

if not defined MINGW if exist "%TOOLS%\w64devkit-sfx.exe" (
  echo [info] first build: extracting portable MinGW-w64 toolchain...
  "%TOOLS%\w64devkit-sfx.exe" -y -o"%TOOLS%" >nul
  if exist "%TOOLS%\w64devkit\bin\g++.exe" set "MINGW=%TOOLS%\w64devkit\bin"
  if not defined MINGW if exist "%TOOLS%\w64devkit\w64devkit\bin\g++.exe" set "MINGW=%TOOLS%\w64devkit\w64devkit\bin"
)
if defined MINGW set "PATH=%MINGW%;%PATH%"
where g++ >nul 2>nul || (echo [error] g++ not found. Install MinGW-w64 or add it to PATH. & exit /b 1)
where windres >nul 2>nul || (echo [error] windres not found. & exit /b 1)

if not exist "%BUILD%" mkdir "%BUILD%"
if not exist "%OUT%" mkdir "%OUT%"

echo [1/2] compiling resources...
windres --codepage=65001 -I "%SRC%" "%SRC%\app.rc" -O coff -o "%BUILD%\app.res.o" || exit /b 1

echo [2/2] compiling and linking...
g++ -std=c++20 -O2 -s -municode -mwindows -DUNICODE -D_UNICODE -D_WIN32_WINNT=0x0A00 -DWINVER=0x0A00 ^
  -finput-charset=UTF-8 -fexec-charset=UTF-8 -fwide-exec-charset=UTF-16LE ^
  -Wall -Wextra -Wno-unused-parameter ^
  "%SRC%\main.cpp" "%SRC%\util.cpp" "%SRC%\store.cpp" "%SRC%\wps_host.cpp" ^
  "%SRC%\prompt_window.cpp" "%SRC%\tray.cpp" "%SRC%\app_icon.cpp" "%SRC%\autostart.cpp" ^
  "%SRC%\settings.cpp" "%SRC%\compat.cpp" "%SRC%\settings_window.cpp" ^
  "%SRC%\presentation_gate.cpp" "%SRC%\com_worker.cpp" ^
  "%BUILD%\app.res.o" ^
  -o "%OUT%\PptResume.exe" ^
  -static -static-libgcc -static-libstdc++ ^
  -lole32 -loleaut32 -luuid -lshell32 -lshlwapi -luser32 -lgdi32 -ladvapi32 -lgdiplus -lmsimg32 || exit /b 1

echo Built: %OUT%\PptResume.exe
exit /b 0
