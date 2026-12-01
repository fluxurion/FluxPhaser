@echo off
setlocal
echo === FluxPhaser C++20 / RmlUi Build ===

cmake -B build -S . -G "Visual Studio 17 2022" -A x64
if errorlevel 1 (
    echo CMake configure failed!
    pause
    exit /b 1
)

cmake --build build --config Release --parallel
if errorlevel 1 (
    echo Build failed!
    pause
    exit /b 1
)

echo.
echo Build succeeded! Executable: build\Release\FluxPhaser.exe
if exist "%USERPROFILE%\Desktop" (
    copy /Y "build\Release\FluxPhaser.exe" "%USERPROFILE%\Desktop\FluxPhaser.exe" >nul
    copy /Y "build\Release\libmysql.dll" "%USERPROFILE%\Desktop\libmysql.dll" >nul 2>&1
    xcopy /E /I /Y "build\Release\ui" "%USERPROFILE%\Desktop\ui" >nul
    echo Copied FluxPhaser.exe + ui\ to Desktop.
)
pause
