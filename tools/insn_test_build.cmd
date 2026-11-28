@echo off
rem Compiles the C++ that tests/insn_semantics.py had XenonRecomp generate (build/insn_test/gen) for the PC.
setlocal
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
set R=%~dp0..
set X=%R%\XenonRecomp
cd /d "%R%\build\insn_test" || exit /b 1
"C:\Program Files\LLVM\bin\clang-cl.exe" /nologo /std:c++20 /O1 /EHsc /w /clang:-msse4.2 /DFMT_HEADER_ONLY ^
  /I "%X%\XenonUtils" /I "%X%\thirdparty\simde" /I "%X%\thirdparty\fmt\include" ^
  /FI climits gen\lotr_insn.cpp gen\main.cpp /Fe:insn_test.exe || exit /b 1
