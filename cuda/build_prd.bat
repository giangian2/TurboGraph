@echo off
rem Windows build of PRD-MST and of the .egr generator. Run from the project root:
rem   cuda\build_prd.bat                    builds bin\prd_mst.exe and bin\gen_egr.exe
rem   set ARCH=sm_86 & cuda\build_prd.bat   for another GPU (default sm_52)
setlocal
if not defined ARCH set ARCH=sm_52
if not defined VCVARS set VCVARS=C:\Program Files (x86)\Microsoft Visual Studio\2019\Community\VC\Auxiliary\Build\vcvars64.bat
if not defined GCC64 set GCC64=C:\Users\Utente\tools\winlibs\mingw64\bin
if not exist bin mkdir bin

call "%VCVARS%" >nul || exit /b 1
nvcc -O3 -arch=%ARCH% -Wno-deprecated-gpu-targets -o bin\prd_mst.exe cuda\prd_mst.cu || exit /b 1
"%GCC64%\gcc" -std=gnu11 -O2 -o bin\gen_egr.exe tools\gen_egr.c -lm || exit /b 1
echo built bin\prd_mst.exe (%ARCH%) and bin\gen_egr.exe
