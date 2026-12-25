@echo off
rem Builds bbx.exe and bbxc.exe. Uses "zig c++" by default; override with e.g. "set CXX=clang++".
if "%CXX%"=="" set CXX=zig c++
set FLAGS=-std=c++17 -Wall -Wextra -O2 -fno-exceptions -fno-rtti
%CXX% %FLAGS% src\vm.cpp -lbcrypt -o bbx.exe || exit /b 1
%CXX% %FLAGS% src\asm.cpp -o bbxc.exe || exit /b 1
echo Built bbx.exe and bbxc.exe
