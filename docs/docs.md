# Blackbox documentation

Blackbox is two programs:

- `bbxc` assembles a `.bbx` source file into a `.bcx` bytecode file.
- `bbx` runs a `.bcx` file.

```sh
./bbxc program.bbx program.bcx
./bbx program.bcx
```

## Source files

```asm
; comments start with a semicolon
%data                       ; optional, must come before %main
    STR $greeting, "Hello\n"
    DWORD $answer, 42

%main                       ; %entry also works
    LOADSTR $greeting, R0
    PRINTSTR R0
    LOADDWORD $answer, R1
    PRINTREG R1
    NEWLINE
    HALT
```

- Sections: `%data` holds constants, `%main` (or `%entry`) holds code. Execution starts at the top of `%main`. A leading `%asm` line is accepted but no longer required.
- Case: mnemonics, registers and file descriptors are case-insensitive (`mov r1, 5` works). Labels and `$data` names are case-sensitive.
- Operands are separated by commas and/or spaces.
- Registers: `R0` to `R98`, each a signed 64-bit integer. `R1` and `R01` are the same register.
- File descriptors: `F0` to `F98`.
- Numbers: decimal (`42`, `-7`), hex (`0x2A`), binary (`0b101010`), or a character (`'A'`). Instruction immediates are 32-bit signed; out-of-range values are an error.
- Strings: double-quoted. Escapes: `\n \t \r \0 \e \\ \" \'`. A `;` inside quotes is not a comment.
- Labels: defined as `.name:` on their own line, referenced as `name` (e.g. `JMP name`).

## Data section

| Directive | Stores |
| --- | --- |
| `STR $name, "text"` | NUL-terminated string |
| `BYTE $name, n` | 1 byte |
| `WORD $name, n` | 2 bytes |
| `DWORD $name, n` | 4 bytes |
| `QWORD $name, n` | 8 bytes |

Values may be given signed or unsigned (`BYTE $x, -1` and `BYTE $x, 255` are the same byte). They are always loaded back as unsigned.

## Macros

```asm
%macro countdown n
    MOV R0, $n
.@@loop:
    PRINTREG R0
    NEWLINE
    DEC R0
    MOV R1, 0
    CMP R0, R1
    JNE @@loop
%endmacro

%main
    %countdown 3
    HALT
```

- Define with `%macro <name> [params...]` ... `%endmacro`; invoke with `%name [args...]` (arguments are space-separated).
- `$param` is replaced by the matching argument; `$1`, `$2`, ... refer to arguments by position. Extra arguments are allowed.
- `@@name` becomes a label unique to each expansion, so a macro can be used more than once.
- Macros can invoke other macros (up to 32 levels deep).
- `$name` that isn't a parameter is left alone, so data references work inside macros.

## Memory model

- Stack: an array of 64-bit slots, initially 16384 slots. `PUSH`/`POP` use it as a stack; `LOAD`/`STORE` index it directly like memory. Its capacity can be changed with `ALLOC`, `GROW`, `RESIZE` and `FREE`. New slots start at 0.
- Call stack: separate from the stack above, used only by `CALL`/`RET`.
- Data table: the read-only constants from `%data`.
- Flags: `CMP a, b` computes `a - b` and sets zero, sign, carry and overflow flags for the conditional jumps.

## Errors

The assembler reports errors as `file:line: error: message`. The VM reports runtime errors as `bbx: error at pc=N: message` and exits with status 1.

## File format

All integers are little-endian.

| Bytes | Contents |
| --- | --- |
| 3 | magic `bcx` |
| 4 | data table size |
| n | data table |
| rest | code |

Jump and call targets are absolute byte offsets into the file. Opcode numbers are in [src/opcodes.h](../src/opcodes.h).

## Instruction set

See [isa.md](isa.md).
