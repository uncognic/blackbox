# C-style C++: no exceptions, no RTTI, no standard library containers.
CXX ?= c++
CXXFLAGS ?= -std=c++17 -Wall -Wextra -O2 -fno-exceptions -fno-rtti

ifeq ($(OS),Windows_NT)
EXE := .exe
VM_LIBS := -lbcrypt
endif

all: bbx$(EXE) bbxc$(EXE)

bbx$(EXE): src/vm.cpp src/opcodes.h
	$(CXX) $(CXXFLAGS) src/vm.cpp -o $@ $(VM_LIBS)

bbxc$(EXE): src/asm.cpp src/opcodes.h
	$(CXX) $(CXXFLAGS) src/asm.cpp -o $@

# Assembles every example and checks the output of the ones in tests/.
test: all
	sh tests/run.sh

clean:
	rm -f bbx bbxc bbx.exe bbxc.exe *.pdb

.PHONY: all test clean
