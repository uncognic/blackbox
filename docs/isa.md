# Blackbox instruction set

`reg` is a register. `value` is a register, a constant, or a register plus a constant (see [docs.md](docs.md#values)). `[value]` is a memory address.
Two-operand instructions write to the first operand: `ADD R1, 5` means `R1 = R1 + 5`.

| Instruction | Effect |
| --- | --- |
| `MOV reg, value` | `reg = value` |
| `LOAD reg, [value]` | `reg = memory[value]` |
| `STORE reg, [value]` | `memory[value] = reg` |
| `ADD`, `SUB`, `MUL` `reg, value` | arithmetic; wraps around on overflow |
| `DIV`, `MOD` `reg, value` | signed; rounds toward zero; dividing by 0 is an error |
| `AND`, `OR`, `XOR` `reg, value` | bitwise |
| `SHL`, `SHR` `reg, value` | shift left / logical shift right |
| `NOT reg` | flip all bits |
| `CMP reg, value` | compare, for the conditional jumps below |
| `JMP value` | jump |
| `JE` `JNE` `value` | jump if equal / not equal |
| `JL` `JLE` `JG` `JGE` `value` | jump if less / less-or-equal / greater / greater-or-equal (signed) |
| `JB` `JBE` `JA` `JAE` `value` | the same, unsigned ("below" / "above") |
| `CALL value` | push the return address and jump |
| `RET` | pop an address and jump to it |
| `PUSH value` | `SP = SP - 1; memory[SP] = value` |
| `POP reg` | `reg = memory[SP]; SP = SP + 1` |
| `SYS value` | system call (below) |
| `HALT` | stop |

Conditional jumps use the result of the last `CMP a, b`. For example, `JL` jumps if `a < b`.

## System calls

`SYS` is the only way to reach the outside world. Arguments go in `R0`, `R1` and `R2`, and the result comes back in `R0`. The names are built-in constants.

| Call | Arguments | Result |
| --- | --- | --- |
| `SYS EXIT` | `R0` = exit status | does not return |
| `SYS READ` | `R0` = file, `R1` = address, `R2` = count | cells read; 0 at end of input. Reading stdin stops after a newline |
| `SYS WRITE` | `R0` = file, `R1` = address, `R2` = count | cells written. Each cell is written as one byte |
| `SYS OPEN` | `R0` = path (0-terminated string), `R1` = 0 read / 1 write / 2 append | file number, or -1 |
| `SYS CLOSE` | `R0` = file | |
| `SYS SEEK` | `R0` = file, `R1` = byte offset | 0, or -1 |
| `SYS SLEEP` | `R0` = milliseconds | |
| `SYS RANDOM` | | a random 64-bit number |
| `SYS GETKEY` | | the key being pressed, or -1. Doesn't wait |
| `SYS TIME` | | milliseconds since the program started |
| `SYS ARG` | `R0` = n, `R1` = address, `R2` = size | length of command-line argument n, or -1 if there is none. Copies it as a 0-terminated string, cut short if it doesn't fit. Argument 0 is the program's own path |

Files `STDIN` (0), `STDOUT` (1) and `STDERR` (2) are always open.

## Binary format

An instruction is one 64-bit cell:

| Bits | Field |
| --- | --- |
| 0-7 | opcode |
| 8-15 | `A`: the `reg` operand, or the condition for a conditional jump |
| 16-23 | `B`: the register in the value, if any |
| 24-31 | flags: bit 0 set means the value includes register `B` |
| 32-63 | the value's constant, signed 32-bit |

A `.bcx` file is the magic `bcx`, the entry address (u32), the number of cells (u32), then the cells (8 bytes each, little-endian). Opcode numbers are in [src/opcodes.h](../src/opcodes.h).
