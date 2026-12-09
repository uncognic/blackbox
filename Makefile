CC ?= cc
CFLAGS ?= -std=c99 -Wall -Wextra -O2

ifeq ($(OS),Windows_NT)
EXE := .exe
VM_LIBS := -lbcrypt
endif

all: bbx$(EXE) bbxc$(EXE)

bbx$(EXE): src/vm.c src/opcodes.h
	$(CC) $(CFLAGS) src/vm.c -o $@ $(VM_LIBS)

bbxc$(EXE): src/asm.c src/opcodes.h
	$(CC) $(CFLAGS) src/asm.c -o $@

# Assembles every example and checks the output of the ones in tests/.
test: all
	sh tests/run.sh

clean:
	rm -f bbx bbxc bbx.exe bbxc.exe *.pdb

.PHONY: all test clean
