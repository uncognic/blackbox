# Blackbox

Blackbox is a small virtual computer. `bbxc` assembles a `.bbx` source file into a `.bcx` program, and `bbx` runs it.

```sh
./bbxc examples/hello.bbx hello.bcx
./bbx hello.bcx
```

Anything after the program name is passed to the program, which reads it with `SYS ARG`:

```sh
./bbx hexdump.bcx somefile
```

## The machine

- Memory is 1,048,576 cells. Each cell holds a signed 64-bit number. There are no bytes: a character, a number and an address all take one cell.
- Code and data share memory. The program is loaded at address 0. Each instruction takes exactly one cell, and a label is just the address of whatever follows it, whether that's code or data.
- Registers: `R0` to `R15`, 64-bit. `R15` is the stack pointer, also called `SP`.
- Stack: starts at the top of memory and grows down. `PUSH`, `POP`, `CALL` and `RET` use it.
- Execution starts at the label `main` (or at address 0 if there's no `main`) and stops at `HALT`, at `SYS EXIT`, or when it runs into an empty (zero) cell.

## Source files

```asm
; a comment
.include "../lib/std.bbx"       ; pull in the standard library

main:   MOV R0, msg             ; R0 = address of msg
        CALL println
        HALT

msg:    .str "Hello, world!"
```

- One instruction per line. A label (`name:`) can sit on its own line or in front of an instruction.
- Mnemonics and register names are case-insensitive. Labels and constants are case-sensitive.
- Local labels start with a dot (`.loop`) and belong to the label above them, so every routine can have its own `.loop`. From elsewhere they're reachable as `routine.loop`.

### Values

Most instructions take one value operand. A value is a sum of:

- numbers: `42`, `-7`, `0x2A`, `0b101010`
- characters: `'A'`, `'\n'`
- labels and constants: `msg`, `COUNT`
- at most one register: `R2`

So `R2`, `42`, `msg`, `msg+1` and `R2+msg-1` are all values. The constant part must fit in 32 bits; put bigger numbers in `.data` and `LOAD` them.

`LOAD` and `STORE` take a value in brackets, which is used as an address: `[R2]`, `[msg]`, `[msg+R2]`, `[SP+1]`.

### Directives

| Directive | Meaning |
| --- | --- |
| `.data a, b, ...` | one cell per item; a `"string"` item becomes one cell per character |
| `.str "text", ...` | like `.data`, plus a terminating 0 |
| `.zero n` | `n` cells of 0 |
| `.equ NAME, value` | define a constant |
| `.include "file"` | insert another file (path relative to the current file); a file already included is skipped |
| `.macro` / `.endm` | define a macro |

Strings support the escapes `\n \t \r \0 \e \\ \" \'`.

### Macros

```asm
.macro repeat_char char, times
        MOV R8, $times
@@loop: MOV R0, $char
        CALL putc
        SUB R8, 1
        CMP R8, 0
        JG @@loop
.endm

main:   repeat_char '*', 10
        HALT
```

- Use a macro by writing its name like an instruction. Arguments are separated by commas.
- `$name` is replaced by the argument; `$1`, `$2` and so on refer to arguments by position.
- `@@name` becomes a label unique to each use, so a macro can be used many times.

## The standard library

The library is written in Blackbox itself, in [lib/](../lib/). Arguments go in `R0` to `R3` and the result comes back in `R0`. A routine may change `R0` to `R7` and leaves `R8` to `R14` alone.

`.include "../lib/std.bbx"` brings in all of it. To include less, include just the files you need; each one includes what it depends on.

| File | Routine | |
| --- | --- | --- |
| io.bbx | `putc(R0 = char)` | print a character |
| | `newline()` | print `
` |
| | `puts(R0 = string)` | print a string |
| | `println(R0 = string)` | print a string and `
` |
| | `print_int(R0 = n)` | print a signed number |
| | `print_hex(R0 = n, R1 = digits)` | print in hex, zero-padded to `digits` (1 to 16) |
| | `read_line(R0 = buffer, R1 = size) -> length` | read a line (without the `
`); `-1` at end of input |
| | `read_int() -> n` | read a line and parse it |
| string.bbx | `strlen(R0 = s) -> length` | |
| | `strcmp(R0 = a, R1 = b) -> 0, <0 or >0` | |
| | `parse_int(R0 = s) -> n` | |
| mem.bbx | `memcpy(R0 = dest, R1 = src, R2 = count)` | |
| | `memset(R0 = dest, R1 = value, R2 = count)` | |
| math.bbx | `abs(R0 = n) -> n` | |
| | `min(R0 = a, R1 = b) -> n` | |
| | `max(R0 = a, R1 = b) -> n` | |
| | `rand_range(R0 = low, R1 = high) -> n` | random number, inclusive |
| term.bbx | `clear_screen()` | clear the terminal |
| | `cursor_home()` | move the cursor to the top-left corner |
| | `move_to(R0 = x, R1 = y)` | move the cursor; the top-left corner is 0, 0 |
| | `hide_cursor()`, `show_cursor()` | |

Strings end with a 0 cell, one character per cell.

## Errors

The assembler reports errors as `file:line: error: ...`. The VM reports runtime errors as `bbx: error at <address>: ...` and exits with status 1.

## More

- [isa.md](isa.md): every instruction and system call, and the binary format
- [examples/](../examples/): example programs
- `make test`: runs the examples and checks their output against [tests/](../tests/)
