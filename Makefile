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

# Assemble every example (doesn't run them: several need keyboard input).
check: all
	@for f in examples/*.bbx; do ./bbxc$(EXE) $$f check.bcx || exit 1; done; rm -f check.bcx
	@echo "all examples assemble"

clean:
	rm -f bbx bbxc bbx.exe bbxc.exe *.pdb check.bcx

.PHONY: all check clean
