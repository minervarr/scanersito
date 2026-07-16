@echo off
setlocal
rem scanersito Android client — one-run CLI build (no Android Studio).
rem   build_android.bat            debug APK
rem   build_android.bat install    debug APK + adb install on the connected device
rem   build_android.bat release    release APK
rem Requires: JDK 21, Android SDK + NDK 29.0.14206865, CMake, slangc (Vulkan SDK).

cd /d "%~dp0"

set TASK=assembleDebug
if /i "%1"=="release" set TASK=assembleRelease

call gradlew.bat %TASK%
if errorlevel 1 exit /b 1

set OUT=..\..\build\android\app\outputs\apk

echo.
echo APKs:
dir /s /b %OUT%\*.apk

if /i "%1"=="install" (
    for /f "delims=" %%f in ('dir /s /b %OUT%\debug\*arm64*.apk') do (
        echo Installing %%f
        adb install -r "%%f"
    )
)
endlocal
