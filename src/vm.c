/* bbx: the Blackbox virtual machine. Usage: bbx program.bcx */
#define _POSIX_C_SOURCE 200809L
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "opcodes.h"

#ifdef _WIN32
#include <windows.h>
#include <bcrypt.h>
#include <conio.h>
#else
#include <fcntl.h>
#include <termios.h>
#include <unistd.h>
#endif

/* machine state */

static uint8_t *prog;        /* whole .bcx file */
static size_t prog_size;
static const uint8_t *data;  /* data table, inside prog */
static uint32_t data_size;
static size_t code_start;

static size_t pc;
static size_t op_pc;         /* address of the instruction being executed */
static int64_t regs[REGISTERS];
static int zf, sf, cf, of;

static int64_t *stack;
static size_t sp, stack_cap;

static size_t *calls;
static size_t csp, calls_cap;

static FILE *files[FILE_DESCRIPTORS];
static int files_owned[FILE_DESCRIPTORS];

/* errors */

static void fail(const char *fmt, ...)
{
    va_list ap;
    fflush(stdout);
    fprintf(stderr, "bbx: error at pc=%zu: ", op_pc);
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fputc('\n', stderr);
    exit(1);
}

/* fetching operands */

static const uint8_t *fetch(size_t n)
{
    if (n > prog_size - pc)
        fail("truncated instruction");
    const uint8_t *p = &prog[pc];
    pc += n;
    return p;
}

static uint8_t fetch8(void) { return *fetch(1); }

static uint16_t fetch16(void)
{
    const uint8_t *p = fetch(2);
    return (uint16_t)(p[0] | p[1] << 8);
}

static uint32_t fetch32(void)
{
    const uint8_t *p = fetch(4);
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static int64_t fetch_imm(void) { return (int32_t)fetch32(); }

static int64_t *fetch_reg(void)
{
    uint8_t r = fetch8();
    if (r >= REGISTERS)
        fail("invalid register R%u", r);
    return &regs[r];
}

static FILE **fetch_file(void)
{
    uint8_t fd = fetch8();
    if (fd >= FILE_DESCRIPTORS)
        fail("invalid file descriptor F%u", fd);
    return &files[fd];
}

static FILE *fetch_open_file(void)
{
    FILE **f = fetch_file();
    if (!*f)
        fail("file descriptor F%u is not open", (unsigned)(f - files));
    return *f;
}

/* Reads `len` bytes from the data table at `off` as an unsigned little-endian value. */
static uint64_t data_read(uint32_t off, unsigned len)
{
    if (off > data_size || len > data_size - off)
        fail("data offset %u out of bounds", off);
    uint64_t v = 0;
    for (unsigned i = 0; i < len; i++)
        v |= (uint64_t)data[off + i] << (8 * i);
    return v;
}

/* control flow */

static void jump(uint32_t addr)
{
    if (addr < code_start || addr >= prog_size)
        fail("jump target %u out of bounds", addr);
    pc = addr;
}

/* stack */

static void stack_resize(size_t cap)
{
    int64_t *p = realloc(stack, (cap ? cap : 1) * sizeof *stack);
    if (!p)
        fail("out of memory");
    stack = p;
    if (cap > stack_cap)
        memset(stack + stack_cap, 0, (cap - stack_cap) * sizeof *stack);
    stack_cap = cap;
    if (sp > stack_cap)
        sp = stack_cap;
}

static void push(int64_t v)
{
    if (sp >= stack_cap)
        stack_resize(stack_cap + stack_cap / 2 + 1);
    stack[sp++] = v;
}

static int64_t *stack_at(int64_t index)
{
    if (index < 0 || (uint64_t)index >= stack_cap)
        fail("stack index %lld out of bounds (capacity %zu)", (long long)index, stack_cap);
    return &stack[index];
}

/* platform helpers */

static uint64_t random_u64(void)
{
    uint64_t v = 0;
#ifdef _WIN32
    if (!BCRYPT_SUCCESS(BCryptGenRandom(NULL, (PUCHAR)&v, sizeof v, BCRYPT_USE_SYSTEM_PREFERRED_RNG)))
        fail("random number generation failed");
#else
    FILE *f = fopen("/dev/urandom", "rb");
    if (!f || fread(&v, sizeof v, 1, f) != 1)
        fail("cannot read /dev/urandom");
    fclose(f);
#endif
    return v;
}

static void sleep_ms(uint32_t ms)
{
#ifdef _WIN32
    Sleep(ms);
#else
    struct timespec ts = {ms / 1000, (long)(ms % 1000) * 1000000L};
    nanosleep(&ts, NULL);
#endif
}

static void clear_screen(void)
{
#ifdef _WIN32
    fflush(stdout);
    system("cls");
#else
    fputs("\x1b[2J\x1b[H", stdout);
    fflush(stdout);
#endif
}

/* Non-blocking key read. Returns -1 if no key is waiting. */
static int64_t get_key(void)
{
#ifdef _WIN32
    return _kbhit() ? _getch() : -1;
#else
    struct termios oldt, newt;
    tcgetattr(STDIN_FILENO, &oldt);
    newt = oldt;
    newt.c_lflag &= ~(ICANON | ECHO);
    tcsetattr(STDIN_FILENO, TCSANOW, &newt);
    int oldf = fcntl(STDIN_FILENO, F_GETFL, 0);
    fcntl(STDIN_FILENO, F_SETFL, oldf | O_NONBLOCK);

    int ch = getchar();

    tcsetattr(STDIN_FILENO, TCSANOW, &oldt);
    fcntl(STDIN_FILENO, F_SETFL, oldf);
    if (ch == EOF)
    {
        clearerr(stdin);
        return -1;
    }
    return ch;
#endif
}

static void set_flags(int64_t a, int64_t b)
{
    int64_t res = (int64_t)((uint64_t)a - (uint64_t)b);
    zf = res == 0;
    sf = res < 0;
    cf = (uint64_t)a < (uint64_t)b;
    of = ((a ^ b) & (a ^ res)) < 0;
}

/* loading */

static void load_program(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f)
    {
        perror(path);
        exit(1);
    }
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (size < 0)
    {
        perror(path);
        exit(1);
    }
    prog_size = (size_t)size;
    prog = malloc(prog_size ? prog_size : 1);
    if (!prog || fread(prog, 1, prog_size, f) != prog_size)
    {
        fprintf(stderr, "bbx: cannot read %s\n", path);
        exit(1);
    }
    fclose(f);

    if (prog_size < BCX_HEADER_SIZE || memcmp(prog, BCX_MAGIC, BCX_MAGIC_SIZE) != 0)
    {
        fprintf(stderr, "bbx: %s is not a .bcx program\n", path);
        exit(1);
    }
    pc = BCX_MAGIC_SIZE;
    data_size = fetch32();
    if (data_size > prog_size - BCX_HEADER_SIZE)
    {
        fprintf(stderr, "bbx: %s: data table runs past end of file\n", path);
        exit(1);
    }
    data = prog + BCX_HEADER_SIZE;
    code_start = BCX_HEADER_SIZE + data_size;
    pc = code_start;
}

/* main loop */

static void run(void)
{
    while (pc < prog_size)
    {
        op_pc = pc;
        uint8_t op = fetch8();
        switch (op)
        {
        case OP_HALT:
            return;
        case OP_NOP:
            break;

        /* data movement */
        case OP_MOV_REG: { int64_t *d = fetch_reg(); *d = *fetch_reg(); break; }
        case OP_MOV_IMM: { int64_t *d = fetch_reg(); *d = fetch_imm(); break; }
        case OP_PUSH_REG: push(*fetch_reg()); break;
        case OP_PUSH_IMM: push(fetch_imm()); break;
        case OP_POP:
        {
            int64_t *d = fetch_reg();
            if (sp == 0)
                fail("stack underflow");
            *d = stack[--sp];
            break;
        }
        case OP_LOAD: { int64_t *d = fetch_reg(); *d = *stack_at(fetch32()); break; }
        case OP_LOAD_REG: { int64_t *d = fetch_reg(); *d = *stack_at(*fetch_reg()); break; }
        case OP_STORE: { int64_t *s = fetch_reg(); *stack_at(fetch32()) = *s; break; }
        case OP_STORE_REG: { int64_t *s = fetch_reg(); *stack_at(*fetch_reg()) = *s; break; }
        case OP_LOADSTR:
        {
            uint32_t off = fetch32();
            if (off >= data_size)
                fail("data offset %u out of bounds", off);
            *fetch_reg() = off;
            break;
        }
        case OP_LOADBYTE: { uint32_t off = fetch32(); *fetch_reg() = (int64_t)data_read(off, 1); break; }
        case OP_LOADWORD: { uint32_t off = fetch32(); *fetch_reg() = (int64_t)data_read(off, 2); break; }
        case OP_LOADDWORD: { uint32_t off = fetch32(); *fetch_reg() = (int64_t)data_read(off, 4); break; }
        case OP_LOADQWORD: { uint32_t off = fetch32(); *fetch_reg() = (int64_t)data_read(off, 8); break; }

        /* arithmetic / logic (unsigned math for + - * so overflow wraps instead of being UB) */
        case OP_ADD: { int64_t *d = fetch_reg(); *d = (int64_t)((uint64_t)*d + (uint64_t)*fetch_reg()); break; }
        case OP_SUB: { int64_t *d = fetch_reg(); *d = (int64_t)((uint64_t)*d - (uint64_t)*fetch_reg()); break; }
        case OP_MUL: { int64_t *d = fetch_reg(); *d = (int64_t)((uint64_t)*d * (uint64_t)*fetch_reg()); break; }
        case OP_DIV:
        case OP_MOD:
        {
            int64_t *d = fetch_reg();
            int64_t s = *fetch_reg();
            if (s == 0)
                fail("division by zero");
            if (s == -1) /* avoid INT64_MIN / -1 overflow */
                *d = op == OP_DIV ? (int64_t)(0 - (uint64_t)*d) : 0;
            else
                *d = op == OP_DIV ? *d / s : *d % s;
            break;
        }
        case OP_AND: { int64_t *d = fetch_reg(); *d &= *fetch_reg(); break; }
        case OP_OR: { int64_t *d = fetch_reg(); *d |= *fetch_reg(); break; }
        case OP_XOR: { int64_t *d = fetch_reg(); *d ^= *fetch_reg(); break; }
        case OP_NOT: { int64_t *d = fetch_reg(); *d = ~*d; break; }
        case OP_INC: { int64_t *d = fetch_reg(); *d = (int64_t)((uint64_t)*d + 1); break; }
        case OP_DEC: { int64_t *d = fetch_reg(); *d = (int64_t)((uint64_t)*d - 1); break; }
        case OP_CMP: { int64_t a = *fetch_reg(); set_flags(a, *fetch_reg()); break; }

        /* control flow */
        case OP_JMP: jump(fetch32()); break;
        case OP_JE: { uint32_t t = fetch32(); if (zf) jump(t); break; }
        case OP_JNE: { uint32_t t = fetch32(); if (!zf) jump(t); break; }
        case OP_JL: { uint32_t t = fetch32(); if (sf != of) jump(t); break; }
        case OP_JGE: { uint32_t t = fetch32(); if (sf == of) jump(t); break; }
        case OP_JB: { uint32_t t = fetch32(); if (cf) jump(t); break; }
        case OP_JAE: { uint32_t t = fetch32(); if (!cf) jump(t); break; }
        case OP_CALL:
        {
            uint32_t t = fetch32();
            if (csp >= calls_cap)
            {
                calls_cap = calls_cap ? calls_cap * 2 : 256;
                calls = realloc(calls, calls_cap * sizeof *calls);
                if (!calls)
                    fail("out of memory");
            }
            calls[csp++] = pc;
            jump(t);
            break;
        }
        case OP_RET:
            if (csp == 0)
                fail("RET with empty call stack");
            pc = calls[--csp];
            break;

        /* stack capacity */
        case OP_ALLOC: { uint32_t n = fetch32(); if (n > stack_cap) stack_resize(n); break; }
        case OP_GROW: stack_resize(stack_cap + fetch32()); break;
        case OP_RESIZE: stack_resize(fetch32()); break;
        case OP_FREE:
        {
            uint32_t n = fetch32();
            if (n > stack_cap)
                fail("FREE %u is larger than the stack (%zu)", n, stack_cap);
            stack_resize(stack_cap - n);
            break;
        }
        case OP_PRINT_STACKSIZE: printf("%zu", stack_cap); break;

        /* console I/O */
        case OP_WRITE:
        {
            uint8_t fd = fetch8();
            uint16_t len = fetch16();
            const uint8_t *s = fetch(len);
            if (fd != 1 && fd != 2)
                fail("WRITE fd must be 1 (stdout) or 2 (stderr), got %u", fd);
            if (fd == 2)
                fflush(stdout);
            fwrite(s, 1, len, fd == 1 ? stdout : stderr);
            break;
        }
        case OP_PRINT: putchar(fetch8()); break;
        case OP_NEWLINE: putchar('\n'); break;
        case OP_PRINTREG: printf("%lld", (long long)*fetch_reg()); break;
        case OP_PRINTSTR:
        {
            uint64_t addr = (uint64_t)*fetch_reg();
            if (addr & STACK_ADDR_FLAG)
            {
                for (int64_t i = (int64_t)(addr & ~(uint64_t)STACK_ADDR_FLAG); *stack_at(i) != 0; i++)
                    putchar((int)*stack_at(i));
            }
            else
            {
                if (addr >= data_size || !memchr(data + addr, 0, data_size - addr))
                    fail("PRINTSTR: no string at data offset %llu", (unsigned long long)addr);
                fputs((const char *)data + addr, stdout);
            }
            break;
        }
        case OP_READ:
        {
            int64_t *d = fetch_reg();
            long long v;
            fflush(stdout);
            *d = scanf("%lld", &v) == 1 ? v : 0;
            break;
        }
        case OP_READCHAR:
        {
            int64_t *d = fetch_reg();
            int c;
            fflush(stdout);
            while ((c = getchar()) == ' ' || c == '\t' || c == '\n' || c == '\r')
                ;
            *d = c == EOF ? 0 : c;
            if (c != EOF) /* discard the rest of the line */
                while ((c = getchar()) != EOF && c != '\n')
                    ;
            break;
        }
        case OP_READSTR:
        {
            int64_t *d = fetch_reg();
            size_t start = sp;
            int c;
            fflush(stdout);
            while ((c = getchar()) != EOF && c != '\n')
                if (c != '\r')
                    push(c);
            push(0);
            *d = (int64_t)(start | STACK_ADDR_FLAG);
            break;
        }
        case OP_GETKEY: { int64_t *d = fetch_reg(); *d = get_key(); break; }
        case OP_CLRSCR: clear_screen(); break;

        /* files */
        case OP_FOPEN:
        {
            static const char *modes[] = {"rb", "wb", "ab"};
            uint8_t mode = fetch8();
            FILE **f = fetch_file();
            uint16_t len = fetch16();
            static char name[UINT16_MAX + 1];
            memcpy(name, fetch(len), len);
            name[len] = '\0';
            if (mode > 2)
                fail("FOPEN: invalid mode %u", mode);
            if (*f && files_owned[f - files])
                fclose(*f);
            files_owned[f - files] = 0;
            if (strcmp(name, "/dev/stdout") == 0)
                *f = stdout;
            else if (strcmp(name, "/dev/stderr") == 0)
                *f = stderr;
            else if (strcmp(name, "/dev/stdin") == 0)
                *f = stdin;
            else
            {
                *f = fopen(name, modes[mode]);
                if (!*f)
                    fail("FOPEN: cannot open '%s'", name);
                files_owned[f - files] = 1;
            }
            break;
        }
        case OP_FCLOSE:
        {
            FILE **f = fetch_file();
            if (*f && files_owned[f - files])
                fclose(*f);
            *f = NULL;
            files_owned[f - files] = 0;
            break;
        }
        case OP_FREAD:
        {
            FILE *f = fetch_open_file();
            int64_t *d = fetch_reg();
            int c = fgetc(f);
            if (c == EOF && ferror(f))
                fail("FREAD: read error");
            *d = c == EOF ? -1 : c;
            break;
        }
        case OP_FWRITE_REG:
        case OP_FWRITE_IMM:
        {
            FILE *f = fetch_open_file();
            int64_t v = op == OP_FWRITE_REG ? *fetch_reg() : fetch_imm();
            if (fputc((int)(v & 0xFF), f) == EOF)
                fail("FWRITE: write error");
            break;
        }
        case OP_FSEEK_REG:
        case OP_FSEEK_IMM:
        {
            FILE *f = fetch_open_file();
            int64_t off = op == OP_FSEEK_REG ? *fetch_reg() : fetch_imm();
            if (fseek(f, (long)off, SEEK_SET) != 0)
                fail("FSEEK: cannot seek to %lld", (long long)off);
            break;
        }

        /* misc */
        case OP_SLEEP:
            fflush(stdout);
            sleep_ms(fetch32());
            break;
        case OP_RAND: { int64_t *d = fetch_reg(); *d = (int64_t)random_u64(); break; }
        case OP_RAND_RANGE:
        {
            int64_t *d = fetch_reg();
            int64_t lo = fetch_imm(), hi = fetch_imm();
            if (lo > hi)
            {
                int64_t t = lo;
                lo = hi;
                hi = t;
            }
            *d = lo + (int64_t)(random_u64() % (uint64_t)(hi - lo + 1));
            break;
        }

        default:
            fail("unknown opcode 0x%02X", op);
        }
    }
}

int main(int argc, char *argv[])
{
    if (argc != 2)
    {
        fprintf(stderr, "usage: %s program.bcx\n", argv[0]);
        return 1;
    }
    load_program(argv[1]);
    stack_resize(STACK_SIZE);
    run();
    return 0;
}
