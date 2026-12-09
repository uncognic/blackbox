# Blackbox instruction set

`reg` is a register (`R0` to `R98`), `num` a number, `label` a label name, `$name` a `%data` constant, `Fn` a file descriptor.
For two-register instructions the first operand is the destination: `ADD R1, R2` means `R1 = R1 + R2`.

## Data movement

| Instruction | Effect |
| --- | --- |
| `MOV reg, reg` / `MOV reg, num` | copy a register or a 32-bit immediate into `reg` |
| `PUSH reg` / `PUSH num` | push onto the stack |
| `POP reg` | pop from the stack (error if empty) |
| `LOAD reg, index` | `reg = stack[index]`; `index` is a number or a register |
| `STORE reg, index` | `stack[index] = reg`; `index` is a number or a register |
| `LOADSTR $name, reg` | put the address of a `STR` constant in `reg` (for `PRINTSTR`) |
| `LOADBYTE` / `LOADWORD` / `LOADDWORD` / `LOADQWORD $name, reg` | load a numeric constant |

## Arithmetic and logic

| Instruction | Effect |
| --- | --- |
| `ADD`, `SUB`, `MUL` `reg, reg` | 64-bit, wraps on overflow |
| `DIV`, `MOD` `reg, reg` | signed; division by zero is an error |
| `AND`, `OR`, `XOR` `reg, reg` | bitwise |
| `NOT reg` | bitwise NOT |
| `INC reg` / `DEC reg` | add / subtract 1 |
| `CMP reg_a, reg_b` | set flags from `a - b` (registers unchanged) |

## Control flow

| Instruction | Jumps when (after `CMP a, b`) |
| --- | --- |
| `JMP label` | always |
| `JE label` / `JNE label` | `a == b` / `a != b` |
| `JL label` / `JGE label` | `a < b` / `a >= b`, signed |
| `JB label` / `JAE label` | `a < b` / `a >= b`, unsigned |
| `CALL label` | push return address on the call stack and jump |
| `RET` | return to the address on top of the call stack |
| `HALT` | stop the program (exit status 0) |
| `NOP` (or `CONTINUE`) | do nothing |

Running off the end of the code also stops the program.

## Stack capacity

| Instruction | Effect |
| --- | --- |
| `ALLOC n` | make capacity at least `n` slots |
| `GROW n` | add `n` slots |
| `RESIZE n` | set capacity to exactly `n` slots |
| `FREE n` | remove `n` slots |
| `PRINT_STACKSIZE` | print the current capacity |

## Console I/O

| Instruction | Effect |
| --- | --- |
| `WRITE fd, "text"` | write a string to stdout (`1`) or stderr (`2`) |
| `PRINT 'c'` | print one character (also accepts a number 0-255) |
| `NEWLINE` | print `\n` |
| `PRINTREG reg` | print a register as a signed decimal |
| `PRINTSTR reg` | print the string at the address in `reg` (from `LOADSTR` or `READSTR`) |
| `READ reg` | read an integer from stdin (0 if none) |
| `READCHAR reg` | read the first non-blank character of a line (0 on EOF) |
| `READSTR reg` | read a line onto the stack (one character per slot, NUL-terminated) and put its address in `reg` |
| `GETKEY reg` | non-blocking key read; `-1` if no key is waiting |
| `CLRSCR` | clear the terminal |

`READSTR` addresses have bit 31 set (`0x80000000`) so `PRINTSTR` can tell them from data addresses. To index the characters with `LOAD`, clear it: `AND reg, R_mask` with `R_mask = 0x7FFFFFFF`.

## Files

| Instruction | Effect |
| --- | --- |
| `FOPEN mode, Fn, "path"` | open a file; `mode` is `r`, `w` or `a`. `/dev/stdin`, `/dev/stdout` and `/dev/stderr` map to the console on every platform |
| `FCLOSE Fn` | close |
| `FREAD Fn, reg` | read one byte into `reg` (`-1` at end of file) |
| `FWRITE Fn, reg` / `FWRITE Fn, num` | write one byte |
| `FSEEK Fn, reg` / `FSEEK Fn, num` | seek to an absolute byte offset |

Files are opened in binary mode.

## Misc

| Instruction | Effect |
| --- | --- |
| `SLEEP ms` | pause for `ms` milliseconds |
| `RAND reg` | random 64-bit value |
| `RAND reg, min, max` | random value in `min..max`, inclusive |
