@echo off
setlocal
title TapDeck build
pushd "%~dp0"

if not exist "src\main.cpp" (
  echo Please extract the whole zip first: right-click it and choose Extract All.
  goto :fail
)

call :findcompiler
if not defined GXX (
  echo A free C++ compiler is needed. It will now be downloaded with winget.
  echo This happens only once and can take several minutes.
  echo.
  winget install --id BrechtSanders.WinLibs.POSIX.UCRT -e --source winget
  call :findcompiler
)
if not defined GXX (
  echo.
  echo The compiler was not found. Close this window and run BUILD.bat once more.
  goto :fail
)

echo Building TapDeck, please wait...
"%GXX%" -std=c++17 -O2 -D_WIN32_WINNT=0x0A00 -DUNICODE -D_UNICODE src/main.cpp src/controls.cpp src/mover.cpp src/overlay.cpp src/taskbar.cpp src/touchpad.cpp src/app_res.o -o TapDeck.exe -municode -mwindows -static -s -ld3d11 -ldxgi -ld2d1 -ldwmapi -ldcomp -ldwrite -lhid -lole32 -loleaut32 -ldxva2 -luuid -lgdi32 -luser32 -lshell32 -ladvapi32
if errorlevel 1 (
  echo.
  echo The build failed. If TapDeck is already running, quit it first and try again.
  goto :fail
)
echo.
echo Done! TapDeck.exe is now in this folder.
popd
pause
exit /b 0

:fail
echo.
popd
pause
exit /b 1

:findcompiler
set "GXX="
if exist "%LOCALAPPDATA%\Microsoft\WinGet\Packages" (
  pushd "%LOCALAPPDATA%\Microsoft\WinGet\Packages"
  for /d %%D in (BrechtSanders.WinLibs*) do if exist "%%D\mingw64\bin\g++.exe" set "GXX=%LOCALAPPDATA%\Microsoft\WinGet\Packages\%%D\mingw64\bin\g++.exe"
  popd
)
if defined GXX for %%P in ("%GXX%") do set "PATH=%%~dpP;%PATH%"
if defined GXX goto :eof
if exist "C:\msys64\ucrt64\bin\g++.exe" set "GXX=C:\msys64\ucrt64\bin\g++.exe"
if defined GXX set "PATH=C:\msys64\ucrt64\bin;%PATH%"
goto :eof
