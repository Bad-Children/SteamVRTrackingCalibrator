@echo off
setlocal EnableExtensions
chcp 65001 >nul
set "ROOT=%~dp0"
set "ROOT_CLEAN=%ROOT:~0,-1%"

echo [SVT] SteamVR Tracking Calibrator - source build
echo [SVT] Source root: %ROOT%
echo [SVT] Build tree:  %ROOT%build\native
echo [SVT] Release out: %ROOT%build\Release
echo.

rem --- Locate CMake -----------------------------------------------------------
set "CMAKE_EXE="
if defined CMAKE_EXE_OVERRIDE set "CMAKE_EXE=%CMAKE_EXE_OVERRIDE%"
if defined CMAKE_EXE goto :cmake_ready
if exist "D:\Program Files\CMake\bin\cmake.exe" set "CMAKE_EXE=D:\Program Files\CMake\bin\cmake.exe"
if defined CMAKE_EXE goto :cmake_ready
if exist "%ProgramFiles%\CMake\bin\cmake.exe" set "CMAKE_EXE=%ProgramFiles%\CMake\bin\cmake.exe"
if defined CMAKE_EXE goto :cmake_ready
if exist "%ProgramFiles(x86)%\CMake\bin\cmake.exe" set "CMAKE_EXE=%ProgramFiles(x86)%\CMake\bin\cmake.exe"
if defined CMAKE_EXE goto :cmake_ready
for %%I in (cmake.exe) do if not "%%~$PATH:I"=="" set "CMAKE_EXE=%%~$PATH:I"
if defined CMAKE_EXE goto :cmake_ready
echo [SVT] ERROR: CMake was not found.
echo       Add CMake to PATH, or set CMAKE_EXE_OVERRIDE to cmake.exe.
exit /b 1

:cmake_ready
echo [SVT] CMake: %CMAKE_EXE%

rem --- Local build dependencies (large caches are not stored in Git) ---------
set "MISSING="
if not exist "%ROOT%resources\sdk\openvr\headers\openvr.h" set "MISSING=%MISSING% resources/sdk/openvr"
if not exist "%ROOT%resources\third_party\imgui\imgui.h" set "MISSING=%MISSING% resources/third_party/imgui"
if not exist "%ROOT%resources\third_party\nlohmann-json-3.12.0\nlohmann\json.hpp" set "MISSING=%MISSING% resources/third_party/nlohmann-json-3.12.0"
if defined MISSING (
  echo [SVT] ERROR: local build dependencies are missing:%MISSING%
  echo       Put the pinned third-party files under resources\ and retry.
  echo       See README.md "Source build" for required dependency versions.
  exit /b 1
)

rem --- Configure: root CMakeLists -> src\, outputs under build\ ---------------
"%CMAKE_EXE%" -S "%ROOT_CLEAN%" -B "%ROOT%build\native" -G "Visual Studio 17 2022" -A x64
if errorlevel 1 (
  echo [SVT] CMake configure failed. Ensure Visual Studio Build Tools C++ x64 are installed.
  exit /b 1
)

rem --- Compile Release into build\Release -------------------------------------
"%CMAKE_EXE%" --build "%ROOT%build\native" --config Release --parallel 8
if errorlevel 1 (
  echo [SVT] Build failed.
  exit /b 1
)

echo.
echo [SVT] Build completed. Runnable products:
echo       %ROOT%build\Release\svt_overlay.exe
echo       %ROOT%build\Release\openvr_api.dll
echo       %ROOT%build\Release\pico_proxy_driver\bin\win64\driver_pico.dll
echo       %ROOT%build\Release\install.cmd (install/start/uninstall/README staged)
echo [SVT] build\Release is the complete runnable package; ZIP it for GitHub Releases.
echo [SVT] build\ is regenerable and ignored by Git. Source, scripts and root README are the repo.
exit /b 0
