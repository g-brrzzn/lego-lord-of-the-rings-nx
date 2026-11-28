@echo off
rem Builds and runs tests/lzx_oracle.cpp: the runtime's LZX decoder and XEX image builder against libmspack (PC only).
rem Needs private/default.xex and this repo's XenonRecomp build (tools/build_xenonrecomp.cmd) for XenonUtils.lib.
setlocal
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
set R=%~dp0..
set X=%R%\XenonRecomp
set RT=%R%\source\LSWTCSRuntime
set AES=%X%\thirdparty\tiny-AES-c
if not exist "%R%\build\lzx" mkdir "%R%\build\lzx"
cd /d "%R%\build\lzx" || exit /b 1
"C:\Program Files\LLVM\bin\clang-cl.exe" /nologo /std:c++20 /O2 /EHsc /w /MT /I "%RT%\include" /I "%AES%" ^
  "%R%\tests\lzx_oracle.cpp" "%RT%\source\lsw_lzx.cpp" "%RT%\source\lsw_xex_image.cpp" "%AES%\aes.c" ^
  "%X%\build\XenonUtils\XenonUtils.lib" "%X%\build\thirdparty\fmt\fmt.lib" /Fe:lzx_oracle.exe || exit /b 1
cd /d "%R%"
"%R%\build\lzx\lzx_oracle.exe" private\default.xex
