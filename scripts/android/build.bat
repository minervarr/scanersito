@echo off
rem Forwards to the self-contained Gradle project in android/.
rem   build.bat            debug APK
rem   build.bat install    debug APK + adb install on the connected device
rem   build.bat release    release APK
call "%~dp0..\..\android\build_android.bat" %*
