@echo off
setlocal
if not "%~1"=="--no-kill" taskkill /F /IM fire.exe >nul 2>&1
call "C:\Program Files\Microsoft Visual Studio\18\Professional\VC\Auxiliary\Build\vcvars64.bat" >nul
if errorlevel 1 exit /b 1

set "CLANG_BIN=C:/Program Files/Microsoft Visual Studio/18/Professional/VC/Tools/Llvm/x64/bin"

cmake -S "%~dp0." -B "%~dp0build" -G Ninja ^
  -DCMAKE_BUILD_TYPE=Release ^
  -DCMAKE_CXX_COMPILER="%CLANG_BIN%/clang-cl.exe" ^
  -DCMAKE_LINKER="%CLANG_BIN%/lld-link.exe"
if errorlevel 1 exit /b 1

cmake --build "%~dp0build"
if errorlevel 1 exit /b 1
