/* bbxc: the Blackbox assembler. Usage: bbxc input.bbx output.bcx */
#define _POSIX_C_SOURCE 200809L
#include <ctype.h>
#include <errno.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "opcodes.h"

#define MAX_OPERANDS 8
#define MAX_MACRO_DEPTH 32

/* errors */

static const char *src_path;

static void error_at(int line, const char *fmt, ...)
{
    va_list ap;
    if (line > 0)
        fprintf(stderr, "%s:%d: error: ", src_path, line);
    else
        fprintf(stderr, "%s: error: ", src_path);
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fputc('\n', stderr);
    exit(1);
}

static void *xrealloc(void *p, size_t n)
{
    p = realloc(p, n ? n : 1);
    if (!p)
    {
        fputs("bbxc: out of memory\n", stderr);
        exit(1);
    }
    return p;
}

static char *xstrdup(const char *s)
{
    size_t n = strlen(s) + 1;
    return memcpy(xrealloc(NULL, n), s, n);
}

/* growable byte buffer */

typedef struct
{
    uint8_t *data;
    size_t len, cap;
} Buf;

static void buf_put(Buf *b, const void *p, size_t n)
{
    if (b->len + n > b->cap)
    {
        b->cap = (b->len + n) * 2;
        b->data = xrealloc(b->data, b->cap);
    }
    memcpy(b->data + b->len, p, n);
    b->len += n;
}

static void buf_u8(Buf *b, uint8_t v) { buf_put(b, &v, 1); }

/* little-endian */
static void buf_uint(Buf *b, uint64_t v, unsigned bytes)
{
    for (unsigned i = 0; i < bytes; i++)
        buf_u8(b, (uint8_t)(v >> (8 * i)));
}

static void buf_str(Buf *b, const char *s) { buf_put(b, s, strlen(s)); }

/* source lines */

typedef struct
{
    char *text;
    int line;
} Line;

typedef struct
{
    Line *items;
    size_t count, cap;
} Lines;

static void lines_add(Lines *ls, const char *text, int line)
{
    if (ls->count == ls->cap)
    {
        ls->cap = ls->cap ? ls->cap * 2 : 256;
        ls->items = xrealloc(ls->items, ls->cap * sizeof *ls->items);
    }
    ls->items[ls->count].text = xstrdup(text);
    ls->items[ls->count].line = line;
    ls->count++;
}

static int ci_equal(const char *a, const char *b)
{
    while (*a && tolower((unsigned char)*a) == tolower((unsigned char)*b))
        a++, b++;
    return tolower((unsigned char)*a) == tolower((unsigned char)*b);
}

/* True if `s` starts with the word `w` (case-insensitive) followed by end or whitespace. */
static int starts_with_word(const char *s, const char *w)
{
    for (; *w; s++, w++)
        if (tolower((unsigned char)*s) != *w)
            return 0;
    return *s == '\0' || isspace((unsigned char)*s);
}

static int is_ident_char(int c) { return isalnum(c) || c == '_'; }

/* Removes a trailing comment (outside quotes) and surrounding whitespace, in place. */
static char *clean_line(char *s)
{
    char quote = 0;
    for (char *p = s; *p; p++)
    {
        if (quote)
        {
            if (*p == '\\' && p[1])
                p++;
            else if (*p == quote)
                quote = 0;
        }
        else if (*p == '"' || *p == '\'')
            quote = *p;
        else if (*p == ';')
        {
            *p = '\0';
            break;
        }
    }
    while (isspace((unsigned char)*s))
        s++;
    size_t n = strlen(s);
    while (n > 0 && isspace((unsigned char)s[n - 1]))
        s[--n] = '\0';
    return s;
}

static Lines read_source(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f)
    {
        perror(path);
        exit(1);
    }
    Lines ls = {0};
    Buf cur = {0};
    int lineno = 1, c;
    do
    {
        c = fgetc(f);
        if (c == '\n' || c == EOF)
        {
            buf_u8(&cur, 0);
            lines_add(&ls, clean_line((char *)cur.data), lineno++);
            cur.len = 0;
        }
        else
            buf_u8(&cur, (uint8_t)c);
    } while (c != EOF);
    fclose(f);
    free(cur.data);
    return ls;
}

/* macros */

typedef struct
{
    char *name;
    char **params;
    int paramc;
    Line *body;
    int bodyc;
} Macro;

static Macro *macros;
static size_t macro_count;
static unsigned long expansion_id;

static Macro *find_macro(const char *name)
{
    for (size_t i = 0; i < macro_count; i++)
        if (strcmp(macros[i].name, name) == 0)
            return &macros[i];
    return NULL;
}

static int is_directive(const char *name)
{
    return ci_equal(name, "asm") || ci_equal(name, "data") || ci_equal(name, "main") ||
           ci_equal(name, "entry") || ci_equal(name, "macro") || ci_equal(name, "endmacro");
}

/* Splits `s` on whitespace into at most `max` words, in place. */
static int split_words(char *s, char **words, int max)
{
    int n = 0;
    for (char *w = strtok(s, " \t"); w; w = strtok(NULL, " \t"))
    {
        if (n == max)
            return -1;
        words[n++] = w;
    }
    return n;
}

static void expand_line(const char *text, int line, Lines *out, int depth);

static void expand_macro(Macro *m, char **args, int argc, int line, Lines *out, int depth)
{
    if (depth > MAX_MACRO_DEPTH)
        error_at(line, "macro expansion nested too deeply (recursive macro '%s'?)", m->name);
    if (argc < m->paramc) /* extra arguments are allowed; they're reachable as $N */
        error_at(line, "macro '%s' expects %d argument(s), got %d", m->name, m->paramc, argc);

    char id[32];
    snprintf(id, sizeof id, "M%lu_", ++expansion_id);

    Buf b = {0};
    for (int i = 0; i < m->bodyc; i++)
    {
        b.len = 0;
        for (const char *p = m->body[i].text; *p;)
        {
            if (p[0] == '$' && is_ident_char((unsigned char)p[1]))
            {
                const char *start = ++p;
                while (is_ident_char((unsigned char)*p))
                    p++;
                size_t n = (size_t)(p - start);
                const char *repl = NULL;
                if (isdigit((unsigned char)*start))
                {
                    int k = atoi(start);
                    if (k < 1 || k > argc)
                        error_at(line, "macro '%s' uses $%d but got %d argument(s)", m->name, k, argc);
                    repl = args[k - 1];
                }
                for (int k = 0; !repl && k < m->paramc; k++)
                    if (strlen(m->params[k]) == n && strncmp(m->params[k], start, n) == 0)
                        repl = args[k];
                if (repl)
                    buf_str(&b, repl);
                else /* not a parameter (e.g. a $data reference): keep as is */
                    buf_put(&b, start - 1, n + 1);
            }
            else if (p[0] == '@' && p[1] == '@')
            {
                buf_str(&b, id); /* local label: @@name -> M<n>_name */
                p += 2;
            }
            else
                buf_u8(&b, (uint8_t)*p++);
        }
        buf_u8(&b, 0);
        expand_line((char *)b.data, line, out, depth + 1);
    }
    free(b.data);
}

static void expand_line(const char *text, int line, Lines *out, int depth)
{
    if (text[0] != '%')
    {
        lines_add(out, text, line);
        return;
    }
    char *copy = xstrdup(text + 1);
    char *words[MAX_OPERANDS * 4 + 1];
    int n = split_words(copy, words, (int)(sizeof words / sizeof *words));
    if (n < 0)
        error_at(line, "too many macro arguments");
    if (n == 0)
        error_at(line, "expected a directive or macro name after '%%'");
    Macro *m = find_macro(words[0]);
    if (m)
        expand_macro(m, words + 1, n - 1, line, out, depth);
    else if (is_directive(words[0]))
        lines_add(out, text, line);
    else
        error_at(line, "unknown directive or macro '%%%s'", words[0]);
    free(copy);
}

/* Pulls %macro definitions out of `src` and expands every invocation. */
static Lines preprocess(Lines *src)
{
    Lines out = {0};
    for (size_t i = 0; i < src->count; i++)
    {
        char *t = src->items[i].text;
        int line = src->items[i].line;
        if (!(t[0] == '%' && starts_with_word(t + 1, "macro")))
        {
            expand_line(t, line, &out, 0);
            continue;
        }

        char *words[MAX_OPERANDS * 4 + 2];
        int n = split_words(t + 1, words, (int)(sizeof words / sizeof *words));
        if (n < 2)
            error_at(line, "expected %%macro <name> [params...]");
        if (is_directive(words[1]) || find_macro(words[1]))
            error_at(line, "cannot define macro '%s': name already in use", words[1]);

        macros = xrealloc(macros, (macro_count + 1) * sizeof *macros);
        Macro *m = &macros[macro_count++];
        m->name = words[1];
        m->paramc = n - 2;
        m->params = xrealloc(NULL, (size_t)m->paramc * sizeof(char *));
        for (int k = 0; k < m->paramc; k++)
            m->params[k] = words[k + 2];
        m->body = NULL;
        m->bodyc = 0;

        for (i++; i < src->count && !ci_equal(src->items[i].text, "%endmacro"); i++)
        {
            m->body = xrealloc(m->body, (size_t)(m->bodyc + 1) * sizeof *m->body);
            m->body[m->bodyc++] = src->items[i];
        }
        if (i == src->count)
            error_at(line, "%%macro '%s' has no matching %%endmacro", m->name);
    }
    return out;
}

/* operands */

typedef enum
{
    K_REG,   /* R0..R98      */
    K_FILE,  /* F0..F98      */
    K_NUM,   /* 42, -1, 0x2A, 0b101, 'a' */
    K_STR,   /* "text"       */
    K_DATA,  /* $name        */
    K_IDENT, /* label or keyword */
} Kind;

typedef struct
{
    char *text;
    Kind kind;
    int64_t num;
} Operand;

/* Decodes the body of a "..." or '...' token into out; returns its length. */
static size_t unquote(const char *tok, char *out, int line)
{
    char q = tok[0];
    size_t n = 0;
    const char *p = tok + 1;
    for (; *p && *p != q; p++)
    {
        char c = *p;
        if (c == '\\')
        {
            switch (*++p)
            {
            case 'n': c = '\n'; break;
            case 't': c = '\t'; break;
            case 'r': c = '\r'; break;
            case '0': c = '\0'; break;
            case 'e': c = 27; break;
            case '\\': case '"': case '\'': c = *p; break;
            default: error_at(line, "unknown escape sequence '\\%c'", *p);
            }
        }
        out[n++] = c;
    }
    if (*p != q || p[1] != '\0')
        error_at(line, "malformed quoted literal %s", tok);
    return n;
}

static int parse_number(const char *s, int64_t *out)
{
    int neg = *s == '-';
    const char *p = s + (neg || *s == '+');
    int base = 10;
    if (p[0] == '0' && (p[1] == 'x' || p[1] == 'X'))
        base = 16, p += 2;
    else if (p[0] == '0' && (p[1] == 'b' || p[1] == 'B'))
        base = 2, p += 2;
    if (!isalnum((unsigned char)*p))
        return 0;
    char *end;
    errno = 0;
    unsigned long long v = strtoull(p, &end, base);
    if (*end != '\0' || errno == ERANGE || v > (unsigned long long)INT64_MAX + neg)
        return 0;
    *out = neg ? (int64_t)(0 - v) : (int64_t)v;
    return 1;
}

static int parse_indexed(const char *s, char prefix, int64_t *out)
{
    if (toupper((unsigned char)s[0]) != prefix || !isdigit((unsigned char)s[1]))
        return 0;
    for (const char *p = s + 1; *p; p++)
        if (!isdigit((unsigned char)*p))
            return 0;
    *out = atoi(s + 1);
    return 1;
}

static Operand classify(char *tok, int line)
{
    Operand o = {tok, K_IDENT, 0};
    if (tok[0] == '"')
        o.kind = K_STR;
    else if (tok[0] == '\'')
    {
        char c[256];
        if (unquote(tok, c, line) != 1)
            error_at(line, "character literal %s must be exactly one character", tok);
        o.kind = K_NUM;
        o.num = (unsigned char)c[0];
    }
    else if (tok[0] == '$')
        o.kind = K_DATA;
    else if (parse_indexed(tok, 'R', &o.num))
    {
        if (o.num >= REGISTERS)
            error_at(line, "register %s does not exist (R0-R%d)", tok, REGISTERS - 1);
        o.kind = K_REG;
    }
    else if (parse_indexed(tok, 'F', &o.num))
    {
        if (o.num >= FILE_DESCRIPTORS)
            error_at(line, "file descriptor %s does not exist (F0-F%d)", tok, FILE_DESCRIPTORS - 1);
        o.kind = K_FILE;
    }
    else if (isdigit((unsigned char)tok[0]) || tok[0] == '-' || tok[0] == '+')
    {
        if (!parse_number(tok, &o.num))
            error_at(line, "invalid number '%s'", tok);
        o.kind = K_NUM;
    }
    return o;
}

/* Splits "MNEM a, b c" into the mnemonic and operands (commas and/or spaces separate
 * operands; quoted literals stay whole). Modifies `s`. Returns operand count. */
static int tokenize(char *s, char **mnem, Operand *ops, int line)
{
    char *p = s;
    while (*p && !isspace((unsigned char)*p))
        p++;
    if (*p)
        *p++ = '\0';
    *mnem = s;

    int n = 0;
    for (;;)
    {
        while (*p == ',' || isspace((unsigned char)*p))
            p++;
        if (!*p)
            break;
        if (n == MAX_OPERANDS)
            error_at(line, "too many operands");
        char *start = p;
        if (*p == '"' || *p == '\'')
        {
            char q = *p++;
            while (*p && *p != q)
                p += (*p == '\\' && p[1]) ? 2 : 1;
            if (!*p)
                error_at(line, "missing closing %c", q);
            p++;
        }
        else
            while (*p && *p != ',' && !isspace((unsigned char)*p))
                p++;
        char end = *p;
        *p = '\0';
        ops[n++] = classify(start, line);
        if (end)
            p++;
    }
    return n;
}

/* instruction table
 *
 * Operand signature letters (source order == encoding order):
 *   r register        -> 1 byte
 *   f file (F<n>)     -> 1 byte
 *   i number, int32   -> 4 bytes
 *   a number, uint32  -> 4 bytes
 *   b number, 0..255  -> 1 byte
 *   l label           -> 4-byte address
 *   d $data name      -> 4-byte data-table offset
 *   s "string"        -> 2-byte length + bytes
 *   m file mode r/w/a -> 1 byte
 *
 * When a mnemonic has several entries, the first whose operand kinds match is used.
 */
typedef struct
{
    const char *name;
    uint8_t op;
    const char *sig;
} Instr;

static const Instr instrs[] = {
    {"HALT", OP_HALT, ""},
    {"CONTINUE", OP_NOP, ""},
    {"NOP", OP_NOP, ""},

    {"MOV", OP_MOV_REG, "rr"},
    {"MOV", OP_MOV_IMM, "ri"},
    {"PUSH", OP_PUSH_REG, "r"},
    {"PUSH", OP_PUSH_IMM, "i"},
    {"POP", OP_POP, "r"},
    {"LOAD", OP_LOAD_REG, "rr"},
    {"LOAD", OP_LOAD, "ra"},
    {"STORE", OP_STORE_REG, "rr"},
    {"STORE", OP_STORE, "ra"},
    {"LOADSTR", OP_LOADSTR, "dr"},
    {"LOADBYTE", OP_LOADBYTE, "dr"},
    {"LOADWORD", OP_LOADWORD, "dr"},
    {"LOADDWORD", OP_LOADDWORD, "dr"},
    {"LOADQWORD", OP_LOADQWORD, "dr"},

    {"ADD", OP_ADD, "rr"},
    {"SUB", OP_SUB, "rr"},
    {"MUL", OP_MUL, "rr"},
    {"DIV", OP_DIV, "rr"},
    {"MOD", OP_MOD, "rr"},
    {"AND", OP_AND, "rr"},
    {"OR", OP_OR, "rr"},
    {"XOR", OP_XOR, "rr"},
    {"NOT", OP_NOT, "r"},
    {"INC", OP_INC, "r"},
    {"DEC", OP_DEC, "r"},
    {"CMP", OP_CMP, "rr"},

    {"JMP", OP_JMP, "l"},
    {"JE", OP_JE, "l"},
    {"JNE", OP_JNE, "l"},
    {"JL", OP_JL, "l"},
    {"JGE", OP_JGE, "l"},
    {"JB", OP_JB, "l"},
    {"JAE", OP_JAE, "l"},
    {"CALL", OP_CALL, "l"},
    {"RET", OP_RET, ""},

    {"ALLOC", OP_ALLOC, "a"},
    {"GROW", OP_GROW, "a"},
    {"RESIZE", OP_RESIZE, "a"},
    {"FREE", OP_FREE, "a"},
    {"PRINT_STACKSIZE", OP_PRINT_STACKSIZE, ""},

    {"WRITE", OP_WRITE, "bs"},
    {"PRINT", OP_PRINT, "b"},
    {"NEWLINE", OP_NEWLINE, ""},
    {"PRINTREG", OP_PRINTREG, "r"},
    {"PRINTSTR", OP_PRINTSTR, "r"},
    {"READ", OP_READ, "r"},
    {"READCHAR", OP_READCHAR, "r"},
    {"READSTR", OP_READSTR, "r"},
    {"GETKEY", OP_GETKEY, "r"},
    {"CLRSCR", OP_CLRSCR, ""},

    {"FOPEN", OP_FOPEN, "mfs"},
    {"FCLOSE", OP_FCLOSE, "f"},
    {"FREAD", OP_FREAD, "fr"},
    {"FWRITE", OP_FWRITE_REG, "fr"},
    {"FWRITE", OP_FWRITE_IMM, "fi"},
    {"FSEEK", OP_FSEEK_REG, "fr"},
    {"FSEEK", OP_FSEEK_IMM, "fi"},

    {"SLEEP", OP_SLEEP, "a"},
    {"RAND", OP_RAND, "r"},
    {"RAND", OP_RAND_RANGE, "rii"},
};
#define INSTR_COUNT (sizeof instrs / sizeof *instrs)

static int sig_accepts(char c, const Operand *o)
{
    switch (c)
    {
    case 'r': return o->kind == K_REG;
    case 'f': return o->kind == K_FILE;
    case 'i': case 'a': case 'b': return o->kind == K_NUM;
    case 'l': case 'm': return o->kind == K_IDENT;
    case 'd': return o->kind == K_DATA;
    case 's': return o->kind == K_STR;
    }
    return 0;
}

static const char *sig_name(char c)
{
    switch (c)
    {
    case 'r': return "register";
    case 'f': return "file";
    case 'i': case 'a': case 'b': return "number";
    case 'l': return "label";
    case 'd': return "$data";
    case 's': return "\"string\"";
    case 'm': return "r|w|a";
    }
    return "?";
}

/* symbols */

typedef struct
{
    char *name;
    uint32_t value;
} Symbol;

typedef struct
{
    Symbol *items;
    size_t count;
} Symbols;

static Symbol *sym_find(Symbols *t, const char *name)
{
    for (size_t i = 0; i < t->count; i++)
        if (strcmp(t->items[i].name, name) == 0)
            return &t->items[i];
    return NULL;
}

static void sym_add(Symbols *t, const char *name, uint32_t value, int line, const char *what)
{
    if (sym_find(t, name))
        error_at(line, "%s '%s' is defined twice", what, name);
    t->items = xrealloc(t->items, (t->count + 1) * sizeof *t->items);
    t->items[t->count].name = xstrdup(name);
    t->items[t->count].value = value;
    t->count++;
}

/* assembling */

static Buf data_table;
static Buf code;
static Symbols data_syms; /* $name -> data-table offset */
static Symbols labels;    /* name  -> code offset       */

static void check_range(const Operand *o, int64_t lo, int64_t hi, int line)
{
    if (o->num < lo || o->num > hi)
        error_at(line, "%s is out of range (%lld to %lld)", o->text, (long long)lo, (long long)hi);
}

/* %data directives: STR / BYTE / WORD / DWORD / QWORD $name, value */
static int data_directive(const char *mnem, Operand *ops, int n, int line)
{
    static const struct { const char *name; unsigned size; } types[] = {
        {"BYTE", 1}, {"WORD", 2}, {"DWORD", 4}, {"QWORD", 8}, {"STR", 0},
    };
    for (size_t t = 0; t < sizeof types / sizeof *types; t++)
    {
        if (!ci_equal(mnem, types[t].name))
            continue;
        unsigned size = types[t].size;
        if (n != 2 || ops[0].kind != K_DATA || ops[1].kind != (size ? K_NUM : K_STR))
            error_at(line, "expected %s $name, %s", types[t].name, size ? "number" : "\"string\"");
        sym_add(&data_syms, ops[0].text + 1, (uint32_t)data_table.len, line, "data");
        if (size == 0)
        {
            char *s = xrealloc(NULL, strlen(ops[1].text));
            buf_put(&data_table, s, unquote(ops[1].text, s, line));
            buf_u8(&data_table, 0);
            free(s);
        }
        else
        {
            if (size < 8)
                check_range(&ops[1], -((int64_t)1 << (size * 8 - 1)), ((int64_t)1 << (size * 8)) - 1, line);
            buf_uint(&data_table, (uint64_t)ops[1].num, size);
        }
        return 1;
    }
    return 0;
}

static void emit_instruction(const char *mnem, Operand *ops, int n, int line, int final_pass)
{
    const Instr *in = NULL;
    int known = 0;
    for (size_t i = 0; i < INSTR_COUNT && !in; i++)
    {
        if (!ci_equal(instrs[i].name, mnem))
            continue;
        known = 1;
        if ((int)strlen(instrs[i].sig) != n)
            continue;
        int ok = 1;
        for (int k = 0; k < n && ok; k++)
            ok = sig_accepts(instrs[i].sig[k], &ops[k]);
        if (ok)
            in = &instrs[i];
    }

    if (!known)
        error_at(line, "unknown instruction '%s'", mnem);
    if (!in)
    {
        fprintf(stderr, "%s:%d: error: wrong operands for %s; expected one of:\n", src_path, line, mnem);
        for (size_t i = 0; i < INSTR_COUNT; i++)
        {
            if (!ci_equal(instrs[i].name, mnem))
                continue;
            fprintf(stderr, "    %s", instrs[i].name);
            for (const char *c = instrs[i].sig; *c; c++)
                fprintf(stderr, "%s%s", c == instrs[i].sig ? " " : ", ", sig_name(*c));
            fputc('\n', stderr);
        }
        exit(1);
    }

    buf_u8(&code, in->op);
    for (int k = 0; k < n; k++)
    {
        Operand *o = &ops[k];
        switch (in->sig[k])
        {
        case 'r':
        case 'f':
            buf_u8(&code, (uint8_t)o->num);
            break;
        case 'i':
            check_range(o, INT32_MIN, INT32_MAX, line);
            buf_uint(&code, (uint64_t)o->num, 4);
            break;
        case 'a':
            check_range(o, 0, UINT32_MAX, line);
            buf_uint(&code, (uint64_t)o->num, 4);
            break;
        case 'b':
            check_range(o, 0, 255, line);
            buf_u8(&code, (uint8_t)o->num);
            break;
        case 'l':
        {
            const char *name = o->text[0] == '.' ? o->text + 1 : o->text;
            Symbol *s = sym_find(&labels, name);
            if (!s && final_pass)
                error_at(line, "unknown label '%s'", name);
            uint64_t addr = s ? BCX_HEADER_SIZE + data_table.len + s->value : 0;
            buf_uint(&code, addr, 4);
            break;
        }
        case 'd':
        {
            Symbol *s = sym_find(&data_syms, o->text + 1);
            if (!s)
                error_at(line, "unknown data '%s'", o->text);
            buf_uint(&code, s->value, 4);
            break;
        }
        case 's':
        {
            char *s = xrealloc(NULL, strlen(o->text));
            size_t len = unquote(o->text, s, line);
            if (len > UINT16_MAX)
                error_at(line, "string is %zu bytes long; the limit is %d", len, UINT16_MAX);
            buf_uint(&code, len, 2);
            buf_put(&code, s, len);
            free(s);
            break;
        }
        case 'm':
        {
            const char *modes = "rwa";
            const char *m = strchr(modes, tolower((unsigned char)o->text[0]));
            if (!m || o->text[1])
                error_at(line, "file mode must be r, w or a (got '%s')", o->text);
            buf_u8(&code, (uint8_t)(m - modes));
            break;
        }
        }
    }
}

enum { SEC_NONE, SEC_DATA, SEC_CODE };

/* Pass 1 records data and label addresses; pass 2 (final_pass) emits code with
 * labels resolved. Both passes run the same encoder, so sizes always agree. */
static void assemble(Lines *ls, int final_pass)
{
    int section = SEC_NONE;
    code.len = 0;

    for (size_t i = 0; i < ls->count; i++)
    {
        char *s = xstrdup(ls->items[i].text);
        int line = ls->items[i].line;

        if (*s == '\0')
            ;
        else if (s[0] == '%')
        {
            const char *d = s + 1;
            if (ci_equal(d, "data"))
            {
                if (section == SEC_CODE)
                    error_at(line, "%%data must come before %%main");
                section = SEC_DATA;
            }
            else if (ci_equal(d, "main") || ci_equal(d, "entry"))
                section = SEC_CODE;
            else if (!ci_equal(d, "asm")) /* %asm is accepted for compatibility */
                error_at(line, "unknown directive '%s'", s);
        }
        else if (section == SEC_NONE)
            error_at(line, "code outside of a section; start with %%data or %%main");
        else if (s[0] == '.' && s[strlen(s) - 1] == ':')
        {
            if (section != SEC_CODE)
                error_at(line, "labels must be inside %%main");
            s[strlen(s) - 1] = '\0';
            if (!final_pass)
                sym_add(&labels, s + 1, (uint32_t)code.len, line, "label");
        }
        else
        {
            char *mnem;
            Operand ops[MAX_OPERANDS];
            int n = tokenize(s, &mnem, ops, line);
            if (section == SEC_DATA)
            {
                if (!final_pass && !data_directive(mnem, ops, n, line))
                    error_at(line, "only STR/BYTE/WORD/DWORD/QWORD are allowed in %%data");
            }
            else if (data_directive(mnem, ops, n, line))
                error_at(line, "%s must be inside %%data", mnem);
            else
                emit_instruction(mnem, ops, n, line, final_pass);
        }
        free(s);
    }
    if (section != SEC_CODE)
        error_at(0, "missing %%main section");
}

int main(int argc, char *argv[])
{
    if (argc != 3 || argv[1][0] == '-')
    {
        fprintf(stderr, "usage: %s input.bbx output.bcx\n", argv[0]);
        return 1;
    }
    src_path = argv[1];

    Lines raw = read_source(argv[1]);
    Lines lines = preprocess(&raw);
    assemble(&lines, 0);
    assemble(&lines, 1);

    if (data_table.len > UINT32_MAX || BCX_HEADER_SIZE + data_table.len + code.len > UINT32_MAX)
        error_at(0, "program too large");

    Buf out = {0};
    buf_put(&out, BCX_MAGIC, BCX_MAGIC_SIZE);
    buf_uint(&out, data_table.len, 4);
    buf_put(&out, data_table.data, data_table.len);
    buf_put(&out, code.data, code.len);

    FILE *f = fopen(argv[2], "wb");
    if (!f || fwrite(out.data, 1, out.len, f) != out.len || fclose(f) != 0)
    {
        perror(argv[2]);
        return 1;
    }
    return 0;
}
