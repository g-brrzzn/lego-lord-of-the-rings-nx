@echo off
rem Builds this repo's XenonRecomp copy (XenonRecomp/) into XenonRecomp/build (ignored).
rem Same settings as TCS's reference build (TCS docs/BUILDING.md): clang-cl 20.1.8, VS2022 tools,
rem Release, C /clang:-msse2, C++ /clang:-mmmx /clang:-msse2. At most 2 jobs (15 GB RAM).
setlocal
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
set ROOT=%~dp0..\XenonRecomp
if not exist "%ROOT%\build\build.ninja" (
  cmake -G Ninja -S "%ROOT%" -B "%ROOT%\build" -DCMAKE_BUILD_TYPE=Release ^
    "-DCMAKE_C_COMPILER=C:/Program Files/LLVM/bin/clang-cl.exe" ^
    "-DCMAKE_CXX_COMPILER=C:/Program Files/LLVM/bin/clang-cl.exe" ^
    "-DCMAKE_C_FLAGS=/clang:-msse2" "-DCMAKE_CXX_FLAGS=/clang:-mmmx /clang:-msse2" || exit /b 1
)
cmake --build "%ROOT%\build" --parallel 2 %* || exit /b 1
