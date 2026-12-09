/* bbxc: the Blackbox assembler. Usage: bbxc input.bbx output.bcx */
#define _XOPEN_SOURCE 700 /* realpath */
#include <ctype.h>
#include <errno.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "opcodes.h"

#define MAX_OPERANDS 64
#define MAX_DEPTH 32

/* errors and memory */

static const char *err_file;
static int err_line;

static void error(const char *fmt, ...)
{
    va_list ap;
    if (err_line > 0)
        fprintf(stderr, "%s:%d: error: ", err_file, err_line);
    else
        fprintf(stderr, "%s: error: ", err_file);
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

/* Growable string. */
typedef struct
{
    char *s;
    size_t len, cap;
} Str;

static void str_putn(Str *b, const char *p, size_t n)
{
    if (b->len + n + 1 > b->cap)
    {
        b->cap = (b->len + n + 1) * 2;
        b->s = xrealloc(b->s, b->cap);
    }
    memcpy(b->s + b->len, p, n);
    b->len += n;
    b->s[b->len] = '\0';
}

static void str_puts(Str *b, const char *p) { str_putn(b, p, strlen(p)); }

/* text helpers */

static int ci_equal(const char *a, const char *b)
{
    while (*a && tolower((unsigned char)*a) == tolower((unsigned char)*b))
        a++, b++;
    return tolower((unsigned char)*a) == tolower((unsigned char)*b);
}

static int is_ident_start(int c) { return isalpha(c) || c == '_' || c == '.'; }
static int is_ident_char(int c) { return isalnum(c) || c == '_' || c == '.'; }

static char *trim(char *s)
{
    while (isspace((unsigned char)*s))
        s++;
    size_t n = strlen(s);
    while (n > 0 && isspace((unsigned char)s[n - 1]))
        s[--n] = '\0';
    return s;
}

/* Skips a quoted literal starting at p; returns the position after the closing quote. */
static const char *skip_quoted(const char *p)
{
    char q = *p++;
    while (*p && *p != q)
        p += (*p == '\\' && p[1]) ? 2 : 1;
    if (!*p)
        error("missing closing %c", q);
    return p + 1;
}

/* Cuts off a ';' comment (ignoring ones inside quotes) and trims, in place. */
static char *strip_comment(char *s)
{
    for (char *p = s; *p;)
    {
        if (*p == '"' || *p == '\'')
            p = (char *)skip_quoted(p);
        else if (*p == ';')
        {
            *p = '\0';
            break;
        }
        else
            p++;
    }
    return trim(s);
}

/* Splits s at top-level commas (not inside quotes or brackets), in place. */
static int split_operands(char *s, char **out)
{
    int n = 0, depth = 0;
    char *start = s;
    s = trim(s);
    if (!*s)
        return 0;
    for (char *p = start = s;; )
    {
        if (*p == '"' || *p == '\'')
        {
            p = (char *)skip_quoted(p);
            continue;
        }
        if (*p == '[')
            depth++;
        else if (*p == ']')
            depth--;
        if (*p == '\0' || (*p == ',' && depth == 0))
        {
            int end = *p == '\0';
            *p = '\0';
            if (n == MAX_OPERANDS)
                error("too many operands");
            out[n] = trim(start);
            if (!*out[n])
                error("empty operand");
            n++;
            if (end)
                break;
            start = ++p;
            continue;
        }
        p++;
    }
    return n;
}

/* Splits "WORD rest" into its first word and the remainder, in place. */
static char *first_word(char *s, char **rest)
{
    char *p = s;
    while (*p && !isspace((unsigned char)*p))
        p++;
    if (*p)
        *p++ = '\0';
    *rest = trim(p);
    return s;
}

/* Decodes the body of a "..." or '...' literal into out (which needs strlen(tok) bytes). */
static size_t unquote(const char *tok, char *out)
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
            default: error("unknown escape sequence '\\%c'", *p);
            }
        }
        out[n++] = c;
    }
    if (*p != q || p[1] != '\0')
        error("malformed literal %s", tok);
    return n;
}

/* preprocessing: .include and macros */

typedef struct
{
    char *text;
    const char *file;
    int line;
} Line;

static Line *lines;
static size_t line_count, line_cap;

static void add_line(const char *text)
{
    if (line_count == line_cap)
    {
        line_cap = line_cap ? line_cap * 2 : 1024;
        lines = xrealloc(lines, line_cap * sizeof *lines);
    }
    lines[line_count].text = xstrdup(text);
    lines[line_count].file = err_file;
    lines[line_count].line = err_line;
    line_count++;
}

typedef struct
{
    char *name;
    char *params[MAX_OPERANDS];
    int paramc;
    char **body;
    int bodyc;
} Macro;

static Macro *macros;
static size_t macro_count;
static unsigned expansion_count;

static Macro *find_macro(const char *name)
{
    for (size_t i = 0; i < macro_count; i++)
        if (ci_equal(macros[i].name, name))
            return &macros[i];
    return NULL;
}

static void process_file(const char *path, int depth);
static void process_line(const char *text, int depth);

static void expand_macro(Macro *m, char *args_text, int depth)
{
    char *args[MAX_OPERANDS];
    int argc = split_operands(args_text, args);
    if (argc < m->paramc)
        error("macro %s expects %d argument(s), got %d", m->name, m->paramc, argc);

    char local[32];
    snprintf(local, sizeof local, ".m%u_", ++expansion_count);

    for (int i = 0; i < m->bodyc; i++)
    {
        Str out = {0};
        for (const char *p = m->body[i]; *p;)
        {
            if (p[0] == '$' && isalnum((unsigned char)p[1]))
            {
                const char *start = ++p;
                while (isalnum((unsigned char)*p) || *p == '_')
                    p++;
                size_t n = (size_t)(p - start);
                const char *repl = NULL;
                if (isdigit((unsigned char)*start))
                {
                    int k = atoi(start);
                    if (k < 1 || k > argc)
                        error("macro %s uses $%d but got %d argument(s)", m->name, k, argc);
                    repl = args[k - 1];
                }
                for (int k = 0; !repl && k < m->paramc; k++)
                    if (strlen(m->params[k]) == n && strncmp(m->params[k], start, n) == 0)
                        repl = args[k];
                if (!repl)
                    error("macro %s has no parameter $%.*s", m->name, (int)n, start);
                str_puts(&out, repl);
            }
            else if (p[0] == '@' && p[1] == '@') /* @@name: a label unique to this expansion */
            {
                str_puts(&out, local);
                p += 2;
            }
            else
                str_putn(&out, p++, 1);
        }
        process_line(out.s ? out.s : "", depth + 1);
        free(out.s);
    }
}

static void process_line(const char *text, int depth)
{
    if (depth > MAX_DEPTH)
        error("macros or includes nested too deeply (recursion?)");
    char *copy = xstrdup(text);
    char *s = copy;

    /* Put each leading "label:" on its own line. */
    for (;;)
    {
        char *p = s;
        if (!is_ident_start((unsigned char)*p))
            break;
        while (is_ident_char((unsigned char)*p))
            p++;
        if (*p != ':')
            break;
        *p = '\0';
        Str label = {0};
        str_puts(&label, s);
        str_puts(&label, ":");
        add_line(label.s);
        free(label.s);
        s = trim(p + 1);
    }

    if (*s)
    {
        char *rest;
        char *word = first_word(s, &rest);
        Macro *m = find_macro(word);
        if (ci_equal(word, ".include"))
        {
            if (rest[0] != '"')
                error("expected .include \"file\"");
            char *name = xrealloc(NULL, strlen(rest));
            name[unquote(rest, name)] = '\0';
            /* resolve relative to the including file */
            Str path = {0};
            const char *slash = strrchr(err_file, '/');
            const char *bslash = strrchr(err_file, '\\');
            if (bslash > slash)
                slash = bslash;
            if (slash && name[0] != '/' && name[0] != '\\' && !(name[0] && name[1] == ':'))
                str_putn(&path, err_file, (size_t)(slash - err_file + 1));
            str_puts(&path, name);
            free(name);
            process_file(path.s, depth + 1);
        }
        else if (ci_equal(word, ".macro"))
            error("a macro can't define another macro");
        else if (ci_equal(word, ".endm"))
            error(".endm without .macro");
        else if (m)
            expand_macro(m, rest, depth);
        else
        {
            Str full = {0};
            str_puts(&full, word);
            if (*rest)
            {
                str_puts(&full, " ");
                str_puts(&full, rest);
            }
            add_line(full.s);
            free(full.s);
        }
    }
    free(copy);
}

/* Each file is only included once, so library files can include what they
   need without clashing. Files are compared by their full path. */
static int already_included(const char *path)
{
    static char **seen;
    static size_t n_seen;
    char full[4096];
#ifdef _WIN32
    if (!_fullpath(full, path, sizeof full))
        return 0;
#else
    if (!realpath(path, full))
        return 0; /* doesn't exist: let fopen report it */
#endif
    for (size_t i = 0; i < n_seen; i++)
#ifdef _WIN32
        if (_stricmp(seen[i], full) == 0)
#else
        if (strcmp(seen[i], full) == 0)
#endif
            return 1;
    seen = xrealloc(seen, (n_seen + 1) * sizeof *seen);
    seen[n_seen++] = xstrdup(full);
    return 0;
}

static void process_file(const char *path, int depth)
{
    if (already_included(path))
        return;
    FILE *f = fopen(path, "rb");
    if (!f)
    {
        if (err_line > 0)
            error("cannot open '%s'", path);
        perror(path);
        exit(1);
    }

    /* read all lines */
    char **text = NULL;
    size_t n = 0;
    Str cur = {0};
    for (int c = 0; c != EOF;)
    {
        c = fgetc(f);
        if (c == '\n' || c == EOF)
        {
            text = xrealloc(text, (n + 1) * sizeof *text);
            text[n++] = xstrdup(cur.s ? cur.s : "");
            cur.len = 0;
            if (cur.s)
                cur.s[0] = '\0';
        }
        else
        {
            char ch = (char)c;
            str_putn(&cur, &ch, 1);
        }
    }
    fclose(f);
    free(cur.s);

    const char *saved_file = err_file;
    int saved_line = err_line;
    err_file = xstrdup(path);

    for (size_t i = 0; i < n; i++)
    {
        err_line = (int)i + 1;
        char *s = strip_comment(text[i]);
        char *rest;
        char *copy = xstrdup(s);
        char *word = first_word(copy, &rest);
        if (!ci_equal(word, ".macro"))
        {
            process_line(s, depth);
            free(copy);
            continue;
        }

        /* .macro name [params] ... .endm */
        char *params[MAX_OPERANDS + 1];
        int pc = 0;
        for (char *t = strtok(rest, " \t,"); t; t = strtok(NULL, " \t,"))
        {
            if (pc == MAX_OPERANDS + 1)
                error("too many macro parameters");
            params[pc++] = t;
        }
        if (pc == 0)
            error("expected .macro name [params...]");
        if (find_macro(params[0]))
            error("macro %s is already defined", params[0]);

        macros = xrealloc(macros, (macro_count + 1) * sizeof *macros);
        Macro *m = &macros[macro_count++];
        memset(m, 0, sizeof *m);
        m->name = params[0];
        m->paramc = pc - 1;
        for (int k = 1; k < pc; k++)
            m->params[k - 1] = params[k];

        int start_line = err_line;
        for (i++; i < n; i++)
        {
            char *b = strip_comment(text[i]);
            char *r;
            char *c2 = xstrdup(b);
            int is_end = ci_equal(first_word(c2, &r), ".endm");
            free(c2);
            if (is_end)
                break;
            m->body = xrealloc(m->body, (size_t)(m->bodyc + 1) * sizeof *m->body);
            m->body[m->bodyc++] = b;
        }
        if (i == n)
        {
            err_line = start_line;
            error("macro %s has no matching .endm", m->name);
        }
    }
    err_file = saved_file;
    err_line = saved_line;
}

/* symbols */

typedef struct
{
    char *name;
    int64_t value;
} Symbol;

static Symbol *symbols;
static size_t symbol_count;
static char scope[256]; /* last non-local label, for .local labels */

static Symbol *find_symbol(const char *name)
{
    for (size_t i = 0; i < symbol_count; i++)
        if (strcmp(symbols[i].name, name) == 0)
            return &symbols[i];
    return NULL;
}

static void define_symbol(const char *name, int64_t value)
{
    if (find_symbol(name))
        error("'%s' is already defined", name);
    symbols = xrealloc(symbols, (symbol_count + 1) * sizeof *symbols);
    symbols[symbol_count].name = xstrdup(name);
    symbols[symbol_count].value = value;
    symbol_count++;
}

/* ".loop" -> "function.loop"; other names unchanged. Returns a static buffer. */
static const char *full_name(const char *name)
{
    static char buf[512];
    if (name[0] == '.')
        snprintf(buf, sizeof buf, "%s%s", scope, name);
    else
        snprintf(buf, sizeof buf, "%s", name);
    return buf;
}

/* expressions */

static int parse_register(const char *s)
{
    if (ci_equal(s, "SP"))
        return REG_SP;
    if (toupper((unsigned char)s[0]) != 'R' || !isdigit((unsigned char)s[1]))
        return -1;
    for (const char *p = s + 1; *p; p++)
        if (!isdigit((unsigned char)*p))
            return -1;
    int r = atoi(s + 1);
    if (r >= REGISTERS)
        error("register %s does not exist (R0-R%d)", s, REGISTERS - 1);
    return r;
}

typedef struct
{
    int reg;     /* -1 if none */
    int64_t num;
} Value;

static int final_pass;

/* Parses: [-] term { (+|-) term }, where a term is a number, 'c', a symbol, or
 * (if allow_reg) at most one register added with +. */
static Value eval(const char *s, int allow_reg)
{
    Value v = {-1, 0};
    const char *p = s;
    int sign = 1, first = 1;
    for (;;)
    {
        while (isspace((unsigned char)*p))
            p++;
        if (first && (*p == '-' || *p == '+'))
            sign = *p++ == '-' ? -1 : 1;
        while (isspace((unsigned char)*p))
            p++;

        int64_t term = 0;
        if (*p == '\'')
        {
            const char *end = skip_quoted(p);
            char tok[64], c[64];
            if ((size_t)(end - p) >= sizeof tok)
                error("bad character literal");
            memcpy(tok, p, (size_t)(end - p));
            tok[end - p] = '\0';
            if (unquote(tok, c) != 1)
                error("character literal %s must be one character", tok);
            term = (unsigned char)c[0];
            p = end;
        }
        else if (isdigit((unsigned char)*p))
        {
            int base = 10;
            if (p[0] == '0' && (p[1] == 'x' || p[1] == 'X'))
                base = 16, p += 2;
            else if (p[0] == '0' && (p[1] == 'b' || p[1] == 'B'))
                base = 2, p += 2;
            char *end;
            errno = 0;
            unsigned long long u = strtoull(p, &end, base);
            if (end == p || isalnum((unsigned char)*end) || errno == ERANGE || u > (unsigned long long)INT64_MAX)
                error("invalid number in '%s'", s);
            term = (int64_t)u;
            p = end;
        }
        else if (is_ident_start((unsigned char)*p))
        {
            char name[256];
            size_t n = 0;
            while (is_ident_char((unsigned char)*p))
            {
                if (n + 1 < sizeof name)
                    name[n++] = *p;
                p++;
            }
            name[n] = '\0';
            int r = parse_register(name);
            if (r >= 0)
            {
                if (!allow_reg)
                    error("a register can't be used here");
                if (v.reg >= 0 || sign < 0)
                    error("only one register can be added in '%s'", s);
                v.reg = r;
                term = 0;
            }
            else
            {
                Symbol *sym = find_symbol(full_name(name));
                if (!sym && final_pass)
                    error("unknown symbol '%s'", name);
                term = sym ? sym->value : 0;
            }
        }
        else
            error("expected a value in '%s'", s);

        v.num = (int64_t)((uint64_t)v.num + (uint64_t)(sign * term));
        first = 0;
        while (isspace((unsigned char)*p))
            p++;
        if (!*p)
            return v;
        if (*p != '+' && *p != '-')
            error("unexpected '%c' in '%s'", *p, s);
        sign = *p++ == '-' ? -1 : 1;
    }
}

/* Evaluates a constant that must be known during the first pass. */
static int64_t eval_now(const char *s)
{
    int saved = final_pass;
    final_pass = 1;
    int64_t v = eval(s, 0).num;
    final_pass = saved;
    return v;
}

/* output */

static int64_t *cells;
static size_t cell_count, cell_cap;

static void emit(int64_t v)
{
    if (cell_count >= MEM_CELLS)
        error("program does not fit in memory (%u cells)", MEM_CELLS);
    if (cell_count == cell_cap)
    {
        cell_cap = cell_cap ? cell_cap * 2 : 4096;
        cells = xrealloc(cells, cell_cap * sizeof *cells);
    }
    cells[cell_count++] = v;
}

/* instructions
 * Operand signature letters:
 *   r  a register          -> A
 *   v  a value (reg+const) -> B/flags/imm
 *   m  [value]             -> B/flags/imm, used as an address
 */
typedef struct
{
    const char *name;
    uint8_t op;
    const char *sig;
    uint8_t cc;
} Instr;

static const Instr instrs[] = {
    {"HALT", OP_HALT, "", 0},
    {"MOV", OP_MOV, "rv", 0},
    {"LOAD", OP_LOAD, "rm", 0},
    {"STORE", OP_STORE, "rm", 0},
    {"ADD", OP_ADD, "rv", 0},
    {"SUB", OP_SUB, "rv", 0},
    {"MUL", OP_MUL, "rv", 0},
    {"DIV", OP_DIV, "rv", 0},
    {"MOD", OP_MOD, "rv", 0},
    {"AND", OP_AND, "rv", 0},
    {"OR", OP_OR, "rv", 0},
    {"XOR", OP_XOR, "rv", 0},
    {"SHL", OP_SHL, "rv", 0},
    {"SHR", OP_SHR, "rv", 0},
    {"NOT", OP_NOT, "r", 0},
    {"CMP", OP_CMP, "rv", 0},
    {"JMP", OP_JMP, "v", 0},
    {"JE", OP_JCC, "v", CC_E},
    {"JNE", OP_JCC, "v", CC_NE},
    {"JL", OP_JCC, "v", CC_L},
    {"JLE", OP_JCC, "v", CC_LE},
    {"JG", OP_JCC, "v", CC_G},
    {"JGE", OP_JCC, "v", CC_GE},
    {"JB", OP_JCC, "v", CC_B},
    {"JBE", OP_JCC, "v", CC_BE},
    {"JA", OP_JCC, "v", CC_A},
    {"JAE", OP_JCC, "v", CC_AE},
    {"CALL", OP_CALL, "v", 0},
    {"RET", OP_RET, "", 0},
    {"PUSH", OP_PUSH, "v", 0},
    {"POP", OP_POP, "r", 0},
    {"SYS", OP_SYS, "v", 0},
};

static void usage_error(const Instr *in)
{
    static const char *names[] = {['r'] = "register", ['v'] = "value", ['m'] = "[address]"};
    Str u = {0};
    str_puts(&u, in->name);
    for (const char *c = in->sig; *c; c++)
    {
        str_puts(&u, c == in->sig ? " " : ", ");
        str_puts(&u, names[(unsigned char)*c]);
    }
    error("usage: %s", u.s);
}

static void instruction(const char *mnem, char *rest)
{
    const Instr *in = NULL;
    for (size_t i = 0; i < sizeof instrs / sizeof *instrs && !in; i++)
        if (ci_equal(instrs[i].name, mnem))
            in = &instrs[i];
    if (!in)
        error("unknown instruction '%s'", mnem);

    char *ops[MAX_OPERANDS];
    int n = split_operands(rest, ops);
    if (n != (int)strlen(in->sig))
        usage_error(in);

    unsigned a = in->cc;
    Value v = {-1, 0};
    for (int k = 0; k < n; k++)
    {
        char *o = ops[k];
        switch (in->sig[k])
        {
        case 'r':
        {
            int r = parse_register(o);
            if (r < 0)
                usage_error(in);
            a = (unsigned)r;
            break;
        }
        case 'm':
        {
            size_t len = strlen(o);
            if (o[0] != '[' || o[len - 1] != ']')
                usage_error(in);
            o[len - 1] = '\0';
            v = eval(o + 1, 1);
            break;
        }
        case 'v':
            if (o[0] == '[')
                error("%s takes a value, not a memory operand (use LOAD to read memory)", in->name);
            v = eval(o, 1);
            break;
        }
    }
    if (v.num < INT32_MIN || v.num > INT32_MAX)
        error("%lld doesn't fit in an instruction (32-bit limit); put it in .data and LOAD it", (long long)v.num);

    uint64_t flags = v.reg >= 0 ? F_REG : 0;
    uint64_t b = v.reg >= 0 ? (uint64_t)v.reg : 0;
    emit((int64_t)(in->op | (uint64_t)a << 8 | b << 16 | flags << 24 | (uint64_t)(uint32_t)(int32_t)v.num << 32));
}

/* .data / .str items: numbers, symbols, or "strings" (one cell per character). */
static void data_items(char *rest)
{
    char *ops[MAX_OPERANDS];
    int n = split_operands(rest, ops);
    for (int k = 0; k < n; k++)
    {
        if (ops[k][0] == '"')
        {
            char *s = xrealloc(NULL, strlen(ops[k]));
            size_t len = unquote(ops[k], s);
            for (size_t i = 0; i < len; i++)
                emit((unsigned char)s[i]);
            free(s);
        }
        else
            emit(eval(ops[k], 0).num);
    }
}

static void directive(const char *name, char *rest)
{
    if (ci_equal(name, ".data"))
        data_items(rest);
    else if (ci_equal(name, ".str"))
    {
        data_items(rest);
        emit(0);
    }
    else if (ci_equal(name, ".zero"))
    {
        int64_t n = eval_now(rest);
        if (n < 0 || n > (int64_t)MEM_CELLS)
            error(".zero count %lld is out of range", (long long)n);
        for (int64_t i = 0; i < n; i++)
            emit(0);
    }
    else if (ci_equal(name, ".equ"))
    {
        char *value;
        char *sym = first_word(rest, &value);
        size_t len = strlen(sym);
        if (len && sym[len - 1] == ',')
            sym[len - 1] = '\0';
        if (*value == ',')
            value = trim(value + 1);
        if (!is_ident_start((unsigned char)sym[0]) || sym[0] == '.' || !*value)
            error("expected .equ NAME, value");
        if (!final_pass)
            define_symbol(sym, eval_now(value));
    }
    else if (ci_equal(name, ".endm"))
        error(".endm without .macro");
    else
        error("unknown directive '%s'", name);
}

/* Both passes run the same code, so addresses always agree. The first pass
 * defines labels (unknown symbols count as 0); the second resolves them. */
static void assemble(int pass)
{
    final_pass = pass == 2;
    cell_count = 0;
    scope[0] = '\0';
    for (size_t i = 0; i < line_count; i++)
    {
        err_file = lines[i].file;
        err_line = lines[i].line;
        char *s = xstrdup(lines[i].text);
        size_t len = strlen(s);

        if (s[len - 1] == ':') /* label (process_line put each one on its own line) */
        {
            s[len - 1] = '\0';
            if (parse_register(s) >= 0)
                error("'%s' is a register name and can't be a label", s);
            if (s[0] != '.')
                snprintf(scope, sizeof scope, "%s", s);
            if (!final_pass)
                define_symbol(full_name(s), (int64_t)cell_count);
        }
        else
        {
            char *rest;
            char *word = first_word(s, &rest);
            if (word[0] == '.')
                directive(word, rest);
            else
                instruction(word, rest);
        }
        free(s);
    }
    err_line = 0;
}

static void write_u32(FILE *f, uint32_t v)
{
    for (int i = 0; i < 4; i++)
        fputc((int)(v >> (8 * i)) & 0xFF, f);
}

int main(int argc, char *argv[])
{
    if (argc != 3)
    {
        fprintf(stderr, "usage: %s input.bbx output.bcx\n", argv[0]);
        return 1;
    }

    /* built-in constants */
    static const struct { const char *name; int64_t value; } builtins[] = {
        {"EXIT", BBX_EXIT}, {"READ", BBX_READ}, {"WRITE", BBX_WRITE}, {"OPEN", BBX_OPEN},
        {"CLOSE", BBX_CLOSE}, {"SEEK", BBX_SEEK}, {"SLEEP", BBX_SLEEP}, {"RANDOM", BBX_RANDOM},
        {"GETKEY", BBX_GETKEY}, {"TIME", BBX_TIME}, {"ARG", BBX_ARG},
        {"STDIN", 0}, {"STDOUT", 1}, {"STDERR", 2},
    };
    for (size_t i = 0; i < sizeof builtins / sizeof *builtins; i++)
        define_symbol(builtins[i].name, builtins[i].value);

    err_file = argv[1];
    process_file(argv[1], 0);
    assemble(1);
    assemble(2);

    err_file = argv[1];
    Symbol *main_sym = find_symbol("main");
    int64_t entry = main_sym ? main_sym->value : 0;

    FILE *f = fopen(argv[2], "wb");
    if (!f)
    {
        perror(argv[2]);
        return 1;
    }
    fwrite(BCX_MAGIC, 1, BCX_MAGIC_SIZE, f);
    write_u32(f, (uint32_t)entry);
    write_u32(f, (uint32_t)cell_count);
    for (size_t i = 0; i < cell_count; i++)
    {
        uint64_t v = (uint64_t)cells[i];
        for (int k = 0; k < 8; k++)
            fputc((int)(v >> (8 * k)) & 0xFF, f);
    }
    if (fclose(f) != 0)
    {
        perror(argv[2]);
        return 1;
    }
    return 0;
}
