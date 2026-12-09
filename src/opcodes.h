/* Shared between the assembler (bbxc) and the VM (bbx). */
#ifndef BBX_OPCODES_H
#define BBX_OPCODES_H

/*
 * Memory is an array of MEM_CELLS signed 64-bit cells. Code and data share it:
 * the program is loaded at address 0 and each instruction is exactly one cell.
 *
 * .bcx file (little-endian):
 *   "bcx"        3 bytes magic
 *   entry        u32   address where execution starts
 *   count        u32   number of cells that follow
 *   cells        count * 8 bytes, loaded at address 0
 *
 * Instruction cell:
 *   bits  0-7   opcode
 *   bits  8-15  A   destination register, or condition code for JCC
 *   bits 16-23  B   source register (used only if F_REG is set)
 *   bits 24-31  flags
 *   bits 32-63  imm signed 32-bit constant
 *
 * Every instruction has at most one "value" operand, computed as
 *   value = imm + (flags & F_REG ? R[B] : 0)
 * so `R2`, `42`, `label` and `R2+label` are all the same kind of operand.
 * LOAD/STORE use the value as a memory address.
 */
#define BCX_MAGIC "bcx"
#define BCX_MAGIC_SIZE 3
#define BCX_HEADER_SIZE (BCX_MAGIC_SIZE + 4 + 4)

#define MEM_CELLS (1u << 20)
#define REGISTERS 16
#define REG_SP 15

#define F_REG 0x01

enum
{
    OP_HALT,  /*                                         */
    OP_MOV,   /* A = value                               */
    OP_LOAD,  /* A = mem[value]                          */
    OP_STORE, /* mem[value] = A                          */
    OP_ADD,   /* A = A + value                           */
    OP_SUB,
    OP_MUL,
    OP_DIV,   /* signed                                  */
    OP_MOD,   /* signed                                  */
    OP_AND,
    OP_OR,
    OP_XOR,
    OP_SHL,
    OP_SHR,   /* logical                                 */
    OP_NOT,   /* A = ~A                                  */
    OP_CMP,   /* set flags from A - value                */
    OP_JMP,   /* pc = value                              */
    OP_JCC,   /* if condition A holds: pc = value        */
    OP_CALL,  /* push pc; pc = value                     */
    OP_RET,   /* pc = pop                                */
    OP_PUSH,  /* SP -= 1; mem[SP] = value                */
    OP_POP,   /* A = mem[SP]; SP += 1                    */
    OP_SYS,   /* system call number `value`              */
    OP_COUNT
};

/* Conditions for OP_JCC, after CMP a, b. */
enum
{
    CC_E,  /* a == b                 */
    CC_NE, /* a != b                 */
    CC_L,  /* a <  b   signed        */
    CC_LE, /* a <= b   signed        */
    CC_G,  /* a >  b   signed        */
    CC_GE, /* a >= b   signed        */
    CC_B,  /* a <  b   unsigned      */
    CC_BE, /* a <= b   unsigned      */
    CC_A,  /* a >  b   unsigned      */
    CC_AE, /* a >= b   unsigned      */
};

/* System calls: arguments in R0, R1, R2; result in R0. */
enum
{
    BBX_EXIT,   /* R0 = exit code                                              */
    BBX_READ,   /* R0 = fd, R1 = addr, R2 = count -> cells read (0 at EOF)     */
    BBX_WRITE,  /* R0 = fd, R1 = addr, R2 = count -> cells written             */
    BBX_OPEN,   /* R0 = path addr (0-terminated), R1 = 0 r / 1 w / 2 a -> fd or -1 */
    BBX_CLOSE,  /* R0 = fd                                                     */
    BBX_SEEK,   /* R0 = fd, R1 = byte offset -> 0 or -1                        */
    BBX_SLEEP,  /* R0 = milliseconds                                           */
    BBX_RANDOM, /* -> random 64-bit value                                      */
    BBX_GETKEY, /* -> key code, or -1 if no key is waiting (non-blocking)      */
    BBX_TIME,   /* -> milliseconds since the VM started                        */
    BBX_ARG,    /* R0 = n, R1 = addr, R2 = size -> length of argument n, or -1  */
};

#endif
