/* Shared between the assembler (bbxc) and the VM (bbx). */
#ifndef BBX_OPCODES_H
#define BBX_OPCODES_H

/*
 * .bcx file layout (all integers little-endian):
 *
 *   "bcx"            3 bytes  magic
 *   data_size        u32      size of the data table in bytes
 *   data table       data_size bytes
 *   code             rest of the file
 *
 * Jump/call targets are absolute byte offsets into the file.
 */
#define BCX_MAGIC "bcx"
#define BCX_MAGIC_SIZE 3
#define BCX_HEADER_SIZE (BCX_MAGIC_SIZE + 4)

#define REGISTERS 99         /* R0 .. R98 */
#define FILE_DESCRIPTORS 99  /* F0 .. F98 */
#define STACK_SIZE 16384     /* initial stack capacity, in int64 slots */

/* READSTR returns stack addresses with this bit set so PRINTSTR can tell
 * them apart from data-table offsets. */
#define STACK_ADDR_FLAG 0x80000000u

/* Operand notation used below:
 *   r   register        1 byte
 *   f   file descriptor 1 byte
 *   b   byte            1 byte
 *   i   immediate       4 bytes, signed
 *   a   address/offset  4 bytes, unsigned
 *   s   string          2 byte length + bytes
 */
enum
{
    OP_HALT = 0x00,      /*                                              */
    OP_NOP,              /* (CONTINUE)                                   */

    /* data movement */
    OP_MOV_REG,          /* r dst, r src                                 */
    OP_MOV_IMM,          /* r dst, i                                     */
    OP_PUSH_REG,         /* r                                            */
    OP_PUSH_IMM,         /* i                                            */
    OP_POP,              /* r                                            */
    OP_LOAD,             /* r dst, a index                               */
    OP_LOAD_REG,         /* r dst, r index                               */
    OP_STORE,            /* r src, a index                               */
    OP_STORE_REG,        /* r src, r index                               */
    OP_LOADSTR,          /* a data offset, r dst                         */
    OP_LOADBYTE,         /* a data offset, r dst                         */
    OP_LOADWORD,         /* a data offset, r dst                         */
    OP_LOADDWORD,        /* a data offset, r dst                         */
    OP_LOADQWORD,        /* a data offset, r dst                         */

    /* arithmetic / logic: dst = dst <op> src */
    OP_ADD,              /* r dst, r src                                 */
    OP_SUB,
    OP_MUL,
    OP_DIV,
    OP_MOD,
    OP_AND,
    OP_OR,
    OP_XOR,
    OP_NOT,              /* r                                            */
    OP_INC,              /* r                                            */
    OP_DEC,              /* r                                            */
    OP_CMP,              /* r a, r b      sets flags from a - b          */

    /* control flow */
    OP_JMP,              /* a target                                     */
    OP_JE,
    OP_JNE,
    OP_JL,
    OP_JGE,
    OP_JB,
    OP_JAE,
    OP_CALL,             /* a target                                     */
    OP_RET,              /*                                              */

    /* stack capacity */
    OP_ALLOC,            /* a n      ensure capacity >= n                */
    OP_GROW,             /* a n      capacity += n                       */
    OP_RESIZE,           /* a n      capacity = n                        */
    OP_FREE,             /* a n      capacity -= n                       */
    OP_PRINT_STACKSIZE,  /*                                              */

    /* console I/O */
    OP_WRITE,            /* b fd (1 or 2), s                             */
    OP_PRINT,            /* b char                                       */
    OP_NEWLINE,          /*                                              */
    OP_PRINTREG,         /* r                                            */
    OP_PRINTSTR,         /* r                                            */
    OP_READ,             /* r      integer                               */
    OP_READCHAR,         /* r                                            */
    OP_READSTR,          /* r      line onto the stack, address into r   */
    OP_GETKEY,           /* r      non-blocking, -1 if no key            */
    OP_CLRSCR,           /*                                              */

    /* files */
    OP_FOPEN,            /* b mode (0=r 1=w 2=a), f, s filename          */
    OP_FCLOSE,           /* f                                            */
    OP_FREAD,            /* f, r      one byte, -1 on EOF                */
    OP_FWRITE_REG,       /* f, r      one byte                           */
    OP_FWRITE_IMM,       /* f, i      one byte                           */
    OP_FSEEK_REG,        /* f, r                                         */
    OP_FSEEK_IMM,        /* f, i                                         */

    /* misc */
    OP_SLEEP,            /* a milliseconds                               */
    OP_RAND,             /* r               full 64-bit range            */
    OP_RAND_RANGE,       /* r, i min, i max      inclusive               */
};

#endif
