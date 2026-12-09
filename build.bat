@echo off
rem Builds bbx.exe and bbxc.exe. Uses "zig cc" by default; override with e.g. "set CC=clang".
if "%CC%"=="" set CC=zig cc
%CC% -std=c99 -Wall -Wextra -O2 src\vm.c -lbcrypt -o bbx.exe || exit /b 1
%CC% -std=c99 -Wall -Wextra -O2 src\asm.c -o bbxc.exe || exit /b 1
echo Built bbx.exe and bbxc.exe
