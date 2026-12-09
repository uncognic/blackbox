/* bbx: the Blackbox virtual machine. Usage: bbx program.bcx [arguments...] */
#define _POSIX_C_SOURCE 200809L
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <fcntl.h>
#include "opcodes.h"

#ifdef _WIN32
#include <windows.h>
#include <bcrypt.h>
#include <conio.h>
#include <io.h>
#else
#include <termios.h>
#include <unistd.h>
#endif

#define MAX_FILES 16

static int64_t *mem;
static int64_t regs[REGISTERS];
static uint64_t pc, op_pc;
static int zf, sf, cf, of;
static FILE *files[MAX_FILES];
static uint64_t start_ms;
static int prog_argc; /* argument 0 is the .bcx path, like argv[0] in C */
static char **prog_argv;

static void fail(const char *fmt, ...)
{
    va_list ap;
    fflush(stdout);
    fprintf(stderr, "bbx: error at %llu: ", (unsigned long long)op_pc);
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fputc('\n', stderr);
    exit(1);
}

static int64_t *cell(int64_t addr)
{
    if (addr < 0 || addr >= (int64_t)MEM_CELLS)
        fail("address %lld is outside memory (0-%u)", (long long)addr, MEM_CELLS - 1);
    return &mem[addr];
}

static void push(int64_t v)
{
    regs[REG_SP]--;
    *cell(regs[REG_SP]) = v;
}

static int64_t pop(void)
{
    if (regs[REG_SP] >= (int64_t)MEM_CELLS)
        fail("stack underflow");
    return *cell(regs[REG_SP]++);
}

static int condition(int cc)
{
    switch (cc)
    {
    case CC_E: return zf;
    case CC_NE: return !zf;
    case CC_L: return sf != of;
    case CC_LE: return zf || sf != of;
    case CC_G: return !zf && sf == of;
    case CC_GE: return sf == of;
    case CC_B: return cf;
    case CC_BE: return cf || zf;
    case CC_A: return !cf && !zf;
    case CC_AE: return !cf;
    }
    fail("invalid condition code %d", cc);
    return 0;
}

/* platform */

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

static uint64_t now_ms(void)
{
#ifdef _WIN32
    return GetTickCount64();
#else
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000 + (uint64_t)ts.tv_nsec / 1000000;
#endif
}

static void sleep_ms(int64_t ms)
{
    if (ms <= 0)
        return;
#ifdef _WIN32
    Sleep((DWORD)ms);
#else
    struct timespec ts = {(time_t)(ms / 1000), (long)(ms % 1000) * 1000000L};
    nanosleep(&ts, NULL);
#endif
}

static int64_t get_key(void)
{
#ifdef _WIN32
    return _kbhit() ? _getch() : -1;
#else
    struct termios oldt, newt;
    int is_tty = tcgetattr(STDIN_FILENO, &oldt) == 0;
    if (is_tty)
    {
        newt = oldt;
        newt.c_lflag &= ~(tcflag_t)(ICANON | ECHO);
        tcsetattr(STDIN_FILENO, TCSANOW, &newt);
    }
    int oldf = fcntl(STDIN_FILENO, F_GETFL, 0);
    fcntl(STDIN_FILENO, F_SETFL, oldf | O_NONBLOCK);
    int ch = getchar();
    fcntl(STDIN_FILENO, F_SETFL, oldf);
    if (is_tty)
        tcsetattr(STDIN_FILENO, TCSANOW, &oldt);
    if (ch == EOF)
    {
        clearerr(stdin);
        return -1;
    }
    return ch;
#endif
}

/* system calls */

static FILE *file(int64_t fd)
{
    if (fd < 0 || fd >= MAX_FILES || !files[fd])
        fail("file descriptor %lld is not open", (long long)fd);
    return files[fd];
}

/* Reads a 0-terminated string from memory, one character per cell. */
static void read_string(int64_t addr, char *buf, size_t size)
{
    size_t i = 0;
    for (; i + 1 < size; i++)
        if ((buf[i] = (char)*cell(addr + (int64_t)i)) == '\0')
            return;
    fail("string at %lld is too long", (long long)addr);
}

static void sys(int64_t n)
{
    int64_t a = regs[0], b = regs[1], c = regs[2];
    switch (n)
    {
    case BBX_EXIT:
        exit((int)a);
    case BBX_READ:
    {
        FILE *f = file(a);
        int64_t i = 0;
        if (f == stdin)
            fflush(stdout);
        while (i < c)
        {
            int ch = fgetc(f);
            if (ch == EOF)
                break;
            *cell(b + i++) = ch;
            if (f == stdin && ch == '\n') /* like a terminal: return after each line */
                break;
        }
        regs[0] = i;
        break;
    }
    case BBX_WRITE:
    {
        FILE *f = file(a);
        if (f == stderr)
            fflush(stdout);
        for (int64_t i = 0; i < c; i++)
            fputc((int)(*cell(b + i) & 0xFF), f);
        regs[0] = c;
        break;
    }
    case BBX_OPEN:
    {
        static const char *modes[] = {"rb", "wb", "ab"};
        char path[4096];
        read_string(a, path, sizeof path);
        if (b < 0 || b > 2)
            fail("OPEN: mode must be 0 (read), 1 (write) or 2 (append)");
        regs[0] = -1;
        for (int fd = 3; fd < MAX_FILES; fd++)
        {
            if (!files[fd])
            {
                files[fd] = fopen(path, modes[b]);
                if (files[fd])
                    regs[0] = fd;
                break;
            }
        }
        break;
    }
    case BBX_CLOSE:
        if (a > 2)
        {
            fclose(file(a));
            files[a] = NULL;
        }
        break;
    case BBX_SEEK:
        regs[0] = fseek(file(a), (long)b, SEEK_SET) == 0 ? 0 : -1;
        break;
    case BBX_SLEEP:
        fflush(stdout);
        sleep_ms(a);
        break;
    case BBX_RANDOM:
        regs[0] = (int64_t)random_u64();
        break;
    case BBX_GETKEY:
        fflush(stdout);
        regs[0] = get_key();
        break;
    case BBX_TIME:
        regs[0] = (int64_t)(now_ms() - start_ms);
        break;
    case BBX_ARG: /* copies as much as fits, always 0-terminated; returns the full length */
    {
        if (a < 0 || a >= prog_argc)
        {
            regs[0] = -1;
            break;
        }
        const char *s = prog_argv[a];
        int64_t len = (int64_t)strlen(s);
        for (int64_t i = 0; i < c && i <= len; i++)
            *cell(b + i) = i < len && i < c - 1 ? (unsigned char)s[i] : 0;
        regs[0] = len;
        break;
    }
    default:
        fail("unknown system call %lld", (long long)n);
    }
}

/* execution */

static void run(void)
{
    for (;;)
    {
        if (pc >= MEM_CELLS) /* op_pc still points at the jump that got us here */
            fail("jumped outside memory, to %lld", (long long)pc);
        op_pc = pc;
        uint64_t ins = (uint64_t)mem[pc++];
        unsigned op = ins & 0xFF;
        unsigned a = (ins >> 8) & 0xFF;
        unsigned b = (ins >> 16) & 0xFF;
        unsigned flags = (ins >> 24) & 0xFF;
        int64_t value = (int32_t)(uint32_t)(ins >> 32);

        if (a >= REGISTERS || b >= REGISTERS)
            fail("invalid register in instruction 0x%016llx", (unsigned long long)ins);
        if (flags & F_REG)
            value = (int64_t)((uint64_t)value + (uint64_t)regs[b]);
        int64_t *r = &regs[a];

        switch (op)
        {
        case OP_HALT: return;
        case OP_MOV: *r = value; break;
        case OP_LOAD: *r = *cell(value); break;
        case OP_STORE: *cell(value) = *r; break;
        /* + - * via unsigned so overflow wraps instead of being undefined */
        case OP_ADD: *r = (int64_t)((uint64_t)*r + (uint64_t)value); break;
        case OP_SUB: *r = (int64_t)((uint64_t)*r - (uint64_t)value); break;
        case OP_MUL: *r = (int64_t)((uint64_t)*r * (uint64_t)value); break;
        case OP_DIV:
        case OP_MOD:
            if (value == 0)
                fail("division by zero");
            if (value == -1) /* INT64_MIN / -1 would overflow */
                *r = op == OP_DIV ? (int64_t)(0 - (uint64_t)*r) : 0;
            else
                *r = op == OP_DIV ? *r / value : *r % value;
            break;
        case OP_AND: *r &= value; break;
        case OP_OR: *r |= value; break;
        case OP_XOR: *r ^= value; break;
        case OP_SHL: *r = (int64_t)((uint64_t)*r << (value & 63)); break;
        case OP_SHR: *r = (int64_t)((uint64_t)*r >> (value & 63)); break;
        case OP_NOT: *r = ~*r; break;
        case OP_CMP:
        {
            int64_t res = (int64_t)((uint64_t)*r - (uint64_t)value);
            zf = res == 0;
            sf = res < 0;
            cf = (uint64_t)*r < (uint64_t)value;
            of = ((*r ^ value) & (*r ^ res)) < 0;
            break;
        }
        case OP_JMP: pc = (uint64_t)value; break;
        case OP_JCC: if (condition((int)a)) pc = (uint64_t)value; break;
        case OP_CALL: push((int64_t)pc); pc = (uint64_t)value; break;
        case OP_RET: pc = (uint64_t)pop(); break;
        case OP_PUSH: push(value); break;
        case OP_POP: *r = pop(); break;
        case OP_SYS: sys(value); break;
        default: fail("unknown opcode %u (running into data? check for a missing HALT or RET)", op);
        }
    }
}

static uint32_t read_u32(FILE *f)
{
    uint8_t b[4];
    if (fread(b, 1, 4, f) != 4)
        return UINT32_MAX;
    return (uint32_t)b[0] | (uint32_t)b[1] << 8 | (uint32_t)b[2] << 16 | (uint32_t)b[3] << 24;
}

static void load(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f)
    {
        perror(path);
        exit(1);
    }
    char magic[BCX_MAGIC_SIZE];
    uint32_t entry = 0, count = 0;
    int ok = fread(magic, 1, BCX_MAGIC_SIZE, f) == BCX_MAGIC_SIZE &&
             memcmp(magic, BCX_MAGIC, BCX_MAGIC_SIZE) == 0;
    if (ok)
    {
        entry = read_u32(f);
        count = read_u32(f);
        ok = count <= MEM_CELLS && entry < MEM_CELLS;
    }
    for (uint32_t i = 0; ok && i < count; i++)
    {
        uint8_t b[8];
        ok = fread(b, 1, 8, f) == 8;
        uint64_t v = 0;
        for (int k = 0; k < 8; k++)
            v |= (uint64_t)b[k] << (8 * k);
        mem[i] = (int64_t)v;
    }
    fclose(f);
    if (!ok)
    {
        fprintf(stderr, "bbx: %s is not a valid .bcx program\n", path);
        exit(1);
    }
    pc = entry;
}

int main(int argc, char *argv[])
{
    if (argc < 2)
    {
        fprintf(stderr, "usage: %s program.bcx [arguments...]\n", argv[0]);
        return 1;
    }
    prog_argc = argc - 1;
    prog_argv = argv + 1;
    mem = calloc(MEM_CELLS, sizeof *mem);
    if (!mem)
    {
        fputs("bbx: out of memory\n", stderr);
        return 1;
    }
#ifdef _WIN32
    { /* let ANSI escape sequences (colors, clear screen) work in the Windows console */
        HANDLE h = GetStdHandle(STD_OUTPUT_HANDLE);
        DWORD mode;
        if (GetConsoleMode(h, &mode))
            SetConsoleMode(h, mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING);
    }
    _setmode(_fileno(stdin), _O_BINARY); /* read input byte for byte, no CRLF translation */
#endif
    files[0] = stdin;
    files[1] = stdout;
    files[2] = stderr;
    regs[REG_SP] = MEM_CELLS;
    start_ms = now_ms();
    load(argv[1]);
    run();
    return 0;
}
