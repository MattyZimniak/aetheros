/*
 * AetherOS C:Shell — the AmigaDOS command interpreter.
 * SPDX-License-Identifier: LicenseRef-LCL-1.5
 *
 *   Shell                       interactive, from the console
 *   Shell script [args...]      runs a script (Startup-Sequence, Execute) and ends
 *   Shell -c "command line"     runs one line and ends (used by Run)
 *
 * Lines are AmigaDOS: "Copy FROM a TO b ALL", quotes with '*' escapes (*N newline, *" quote,
 * ** star, *E escape), redirection >file >>file <file with Amiga paths, $var and ${var} (local
 * variables from Set, then ENV:), `command` replaced by its output, ";" starts a comment.
 * Built in: Alias, Ask, CD, Echo, Else, EndCLI, EndIf, EndShell, EndSkip, Execute, FailAt, Get,
 * GetEnv, If, Lab, Path, Prompt, Quit, Resident, Run, Set, SetEnv, Skip, Stack, Unalias, Unset,
 * UnsetEnv, Why. Everything else is a program found on the command path (C:, then the current
 * directory) or given by its Amiga path.
 */
#define _GNU_SOURCE
#include <aether/dos.h>

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#define MAXARGS   128
#define LINE_MAX_ 4096

struct var { char *name, *value; struct var *next; };

struct script
{
    char **lines;
    int    nlines;
    int    pc;                 /* next line */
    char  *name;
};

static struct var *locals, *aliases;
static char  paths[16][AETHER_PATH_MAX];      /* command path, Amiga form */
static int   npaths;
static char  prompt[128] = "%N.%S> ";
static int   cli_num;
static int   failat = RETURN_ERROR;
static int   last_rc, last_err;
static char  last_fault[160];
static int   if_skip[32];      /* nested If: 1 = this level skips */
static int   if_depth;
static int   quit_req = -1;
static int   endcli;                   /* EndCLI: the Shell ends, even from inside a script */
static volatile sig_atomic_t break_req;

/* ---------------------------------------------------------------- variables */

static struct var *var_find(struct var *list, const char *name)
{
    for (; list; list = list->next)
        if (!strcasecmp(list->name, name))
            return list;
    return NULL;
}

static void var_set(struct var **list, const char *name, const char *value)
{
    struct var *v = var_find(*list, name);
    if (!v)
    {
        v = calloc(1, sizeof(*v));
        v->name = strdup(name);
        v->next = *list;
        *list = v;
    }
    free(v->value);
    v->value = strdup(value);
}

static void var_unset(struct var **list, const char *name)
{
    for (struct var **pp = list; *pp; pp = &(*pp)->next)
        if (!strcasecmp((*pp)->name, name))
        {
            struct var *v = *pp;
            *pp = v->next;
            free(v->name);
            free(v->value);
            free(v);
            return;
        }
}

/* ENV:name — a file per variable, as on the Amiga */
static int env_get(const char *name, char *out, size_t sz)
{
    char apath[128], host[AETHER_PATH_MAX];
    snprintf(apath, sizeof(apath), "ENV:%s", name);
    if (aeth_resolve(apath, ARF_EXISTING, host, sizeof(host)) < 0)
        return -1;
    FILE *f = fopen(host, "r");
    if (!f)
        return -1;
    size_t n = fread(out, 1, sz - 1, f);
    fclose(f);
    out[n] = 0;
    while (n && (out[n - 1] == '\n' || out[n - 1] == '\r'))
        out[--n] = 0;
    return 0;
}

static int env_set(const char *name, const char *value)
{
    char apath[128], host[AETHER_PATH_MAX];
    snprintf(apath, sizeof(apath), "ENV:%s", name);
    if (aeth_resolve(apath, ARF_PARENT, host, sizeof(host)) < 0)
        return -1;
    FILE *f = fopen(host, "w");
    if (!f)
        return -1;
    fputs(value, f);
    return fclose(f);
}

static const char *var_value(const char *name, char *buf, size_t sz)
{
    struct var *v = var_find(locals, name);
    if (v)
        return v->value;
    if (env_get(name, buf, sz) == 0)
        return buf;
    return NULL;
}

/* ---------------------------------------------------------------- CLI numbers */

static void cli_register(const char *what)
{
    char dir[AETHER_PATH_MAX], p[AETHER_PATH_MAX + 16];
    snprintf(dir, sizeof(dir), "%s/cli", aeth_rundir());
    mkdir(aeth_rundir(), 0755);
    mkdir(dir, 01777);
    for (int n = 1; n < 1000; n++)
    {
        snprintf(p, sizeof(p), "%s/%d", dir, n);
        int fd = open(p, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0644);
        if (fd < 0)
        {
            /* a number left by a process that is gone can be taken again */
            FILE *f = fopen(p, "r");
            int pid = 0;
            if (f)
            {
                if (fscanf(f, "%d", &pid) != 1)
                    pid = 0;
                fclose(f);
            }
            if (pid > 0 && kill(pid, 0) == 0)
                continue;
            unlink(p);
            fd = open(p, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0644);
            if (fd < 0)
                continue;
        }
        dprintf(fd, "%d %s\n", (int)getpid(), what);
        close(fd);
        cli_num = n;
        return;
    }
}

static void cli_unregister(void)
{
    char p[AETHER_PATH_MAX + 16];
    if (!cli_num)
        return;
    snprintf(p, sizeof(p), "%s/cli/%d", aeth_rundir(), cli_num);
    unlink(p);
    cli_num = 0;
}

static void cli_update(const char *what)
{
    char p[AETHER_PATH_MAX + 16];
    if (!cli_num)
        return;
    snprintf(p, sizeof(p), "%s/cli/%d", aeth_rundir(), cli_num);
    FILE *f = fopen(p, "w");
    if (f)
    {
        fprintf(f, "%d %s\n", (int)getpid(), what);
        fclose(f);
    }
}

/* ---------------------------------------------------------------- the line */

struct cmdline
{
    char *argv[MAXARGS + 1];
    int   argc;
    char *in, *out;
    int   append;
    char  store[LINE_MAX_ * 2];
    size_t used;
};

static char *store(struct cmdline *c, const char *s, size_t n)
{
    if (c->used + n + 1 > sizeof(c->store))
        return NULL;
    char *p = c->store + c->used;
    memcpy(p, s, n);
    p[n] = 0;
    c->used += n + 1;
    return p;
}

static int run_line(const char *line, int capture_fd);

/* `command` -> its output, on one line */
static void backtick(const char *cmd, char *out, size_t sz)
{
    int pfd[2];
    out[0] = 0;
    if (pipe(pfd) < 0)
        return;
    fflush(NULL);
    pid_t pid = fork();
    if (pid == 0)
    {
        close(pfd[0]);
        exit(run_line(cmd, pfd[1]));
    }
    close(pfd[1]);
    size_t n = 0;
    ssize_t r;
    while (n < sz - 1 && (r = read(pfd[0], out + n, sz - 1 - n)) > 0)
        n += (size_t)r;
    close(pfd[0]);
    waitpid(pid, NULL, 0);
    out[n] = 0;
    for (size_t i = 0; i < n; i++)
        if (out[i] == '\n')
            out[i] = ' ';
    while (n && out[n - 1] == ' ')
        out[--n] = 0;
}

/* Expand $vars and `commands`, split into words, pick out redirection. 0 = ok */
static int parse(const char *src, struct cmdline *c)
{
    char word[LINE_MAX_];
    const char *p = src;
    memset(c, 0, offsetof(struct cmdline, store));
    c->used = 0;

    for (;;)
    {
        size_t w = 0;
        int quoted = 0, any = 0;
        while (*p == ' ' || *p == '\t')
            p++;
        if (!*p || *p == ';' || *p == '\n')
            break;
        while (*p && *p != '\n')
        {
            if (!quoted && (*p == ' ' || *p == '\t' || *p == ';'))
                break;
            if (*p == '"')
            {
                quoted = !quoted;
                any = 1;
                p++;
                continue;
            }
            if (quoted && *p == '*' && p[1])
            {
                char e = p[1];
                p += 2;
                char ch = (e == 'N' || e == 'n') ? '\n' : (e == 'E' || e == 'e') ? 27 : e;
                if (w < sizeof(word) - 1)
                    word[w++] = ch;
                continue;
            }
            if (*p == '$' && (isalnum((unsigned char)p[1]) || p[1] == '_' || p[1] == '{'))
            {
                char name[64], buf[1024];
                size_t n = 0;
                int brace = (p[1] == '{');
                p += brace ? 2 : 1;
                while (*p && n < sizeof(name) - 1 && (brace ? *p != '}' : (isalnum((unsigned char)*p) || *p == '_' || *p == '.')))
                    name[n++] = *p++;
                name[n] = 0;
                if (brace && *p == '}')
                    p++;
                const char *v = var_value(name, buf, sizeof(buf));
                if (!v)
                {
                    /* unknown: stays as written, as on the Amiga */
                    char raw[80];
                    snprintf(raw, sizeof(raw), brace ? "${%s}" : "$%s", name);
                    v = raw;
                    for (const char *q = v; *q && w < sizeof(word) - 1; q++)
                        word[w++] = *q;
                }
                else
                    for (const char *q = v; *q && w < sizeof(word) - 1; q++)
                        word[w++] = *q;
                any = 1;
                continue;
            }
            if (*p == '`')
            {
                const char *end = strchr(p + 1, '`');
                if (end)
                {
                    char cmd[LINE_MAX_], res[LINE_MAX_];
                    snprintf(cmd, sizeof(cmd), "%.*s", (int)(end - p - 1), p + 1);
                    backtick(cmd, res, sizeof(res));
                    for (const char *q = res; *q && w < sizeof(word) - 1; q++)
                        word[w++] = *q;
                    p = end + 1;
                    any = 1;
                    continue;
                }
            }
            if (w < sizeof(word) - 1)
                word[w++] = *p;
            p++;
            any = 1;
        }
        if (!any)
            continue;
        word[w] = 0;
        char *s;
        if (!quoted && (word[0] == '>' || word[0] == '<') && w > 0)
        {
            /* >file, >>file, <file; or the name in the next word */
            int append = (word[0] == '>' && word[1] == '>');
            int skip = append ? 2 : 1;
            int is_in = (word[0] == '<');
            const char *name = word + skip;
            char next[LINE_MAX_];
            if (!*name)
            {
                while (*p == ' ' || *p == '\t')
                    p++;
                size_t n = 0;
                while (*p && *p != ' ' && *p != '\t' && *p != '\n' && n < sizeof(next) - 1)
                    next[n++] = *p++;
                next[n] = 0;
                name = next;
            }
            s = store(c, name, strlen(name));
            if (!s)
                return -1;
            if (is_in)
                c->in = s;
            else
            {
                c->out = s;
                c->append = append;
            }
            continue;
        }
        if (c->argc == MAXARGS || !(s = store(c, word, w)))
            return -1;
        c->argv[c->argc++] = s;
    }
    c->argv[c->argc] = NULL;
    return 0;
}

/* ---------------------------------------------------------------- finding programs */

static int find_program(const char *name, char *host, size_t sz)
{
    struct stat st;
    if (strchr(name, ':') || strchr(name, '/'))
        return (aeth_resolve(name, ARF_EXISTING, host, sz) == 0 && stat(host, &st) == 0 &&
                S_ISREG(st.st_mode) && access(host, X_OK) == 0) ? 0 : -1;
    for (int i = 0; i < npaths; i++)
    {
        char apath[AETHER_PATH_MAX + 64];
        const char *d = paths[i];
        size_t l = strlen(d);
        snprintf(apath, sizeof(apath), "%s%s%s", d, (l && d[l - 1] != ':' && d[l - 1] != '/') ? "/" : "", name);
        if (aeth_resolve(apath, ARF_EXISTING, host, sz) == 0 && stat(host, &st) == 0 &&
            S_ISREG(st.st_mode) && access(host, X_OK) == 0)
            return 0;
    }
    return -1;
}

/* A text file with the script bit (or a plain text file) runs as a script, as with the Amiga's 's' bit */
static int is_script(const char *host)
{
    char buf[2];
    int fd = open(host, O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return 0;
    ssize_t n = read(fd, buf, 2);
    close(fd);
    return n == 2 && !(buf[0] == 0x7f && buf[1] == 'E') && !(buf[0] == '#' && buf[1] == '!');
}

/* ---------------------------------------------------------------- scripts */

static int run_script(const char *apath, int argc, char **argv);

static void fault_set(int rc, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(last_fault, sizeof(last_fault), fmt, ap);
    va_end(ap);
    last_err = rc;
}

/* ---------------------------------------------------------------- built-in commands */

static void show_cd(void)
{
    char cwd[AETHER_PATH_MAX], a[AETHER_PATH_MAX];
    if (getcwd(cwd, sizeof(cwd)) && aeth_to_amiga(cwd, a, sizeof(a)) == 0)
        printf("%s\n", a);
    else
        printf("%s\n", cwd);
}

static int bi_cd(int argc, char **argv)
{
    char host[AETHER_PATH_MAX];
    struct stat st;
    if (argc < 2)
    {
        show_cd();
        return 0;
    }
    if (aeth_resolve(argv[1], ARF_EXISTING, host, sizeof(host)) < 0 || stat(host, &st) < 0 || !S_ISDIR(st.st_mode))
    {
        fprintf(stderr, "Can't find %s\n", argv[1]);
        return RETURN_ERROR;
    }
    if (chdir(host) < 0)
    {
        fprintf(stderr, "CD: %s: %s\n", argv[1], strerror(errno));
        return RETURN_ERROR;
    }
    return 0;
}

static int bi_echo(int argc, char **argv)
{
    intptr_t a[5];
    if (aeth_readargs("STRING/M,NOLINE/S,FIRST/K/N,LEN/K/N,TO/K", a, 5, argc, argv) < 0)
    {
        if (errno)
            fprintf(stderr, "Echo: %s\n", aeth_fault());
        return RETURN_ERROR;
    }
    char out[LINE_MAX_] = "";
    char **s = (char **)a[0];
    for (int i = 0; s && s[i]; i++)
    {
        if (i)
            strncat(out, " ", sizeof(out) - strlen(out) - 1);
        strncat(out, s[i], sizeof(out) - strlen(out) - 1);
    }
    long len = (long)strlen(out);
    long first = a[2] ? *(long *)a[2] : 1;
    long cnt = a[3] ? *(long *)a[3] : len;
    if (first < 1)
        first = 1;
    if (first > len + 1)
        first = len + 1;
    FILE *f = stdout;
    if (a[4])
    {
        char host[AETHER_PATH_MAX];
        if (aeth_resolve((char *)a[4], ARF_PARENT, host, sizeof(host)) < 0 || !(f = fopen(host, "w")))
        {
            fprintf(stderr, "Echo: nie mogę otworzyć %s\n", (char *)a[4]);
            return RETURN_ERROR;
        }
    }
    fprintf(f, "%.*s%s", (int)cnt, out + first - 1, a[1] ? "" : "\n");
    if (f != stdout)
        fclose(f);
    aeth_freeargs();
    return 0;
}

static int truth(int argc, char **argv)
{
    int i = 1, neg = 0, val = 0, r = 0;
    if (i < argc && !strcasecmp(argv[i], "NOT"))
    {
        neg = 1;
        i++;
    }
    if (i < argc && !strcasecmp(argv[i], "WARN"))
        r = last_rc >= RETURN_WARN;
    else if (i < argc && !strcasecmp(argv[i], "ERROR"))
        r = last_rc >= RETURN_ERROR;
    else if (i < argc && !strcasecmp(argv[i], "FAIL"))
        r = last_rc >= RETURN_FAIL;
    else if (i < argc && !strcasecmp(argv[i], "EXISTS") && i + 1 < argc)
    {
        char host[AETHER_PATH_MAX];
        r = aeth_resolve(argv[i + 1], ARF_EXISTING, host, sizeof(host)) == 0;
    }
    else if (i + 2 < argc || (i + 3 < argc))
    {
        const char *a = argv[i], *op = argv[i + 1], *b = argv[i + 2];
        if (i + 3 < argc && !strcasecmp(argv[i + 3], "VAL"))
            val = 1;
        if (i + 1 < argc && !strcasecmp(argv[i + 1], "VAL"))
        {
            /* If VAL a GT b */
            val = 1;
        }
        long x = strtol(a, NULL, 10), y = strtol(b, NULL, 10);
        int c = val ? (x > y) - (x < y) : strcasecmp(a, b);
        if (!strcasecmp(op, "EQ"))      r = c == 0;
        else if (!strcasecmp(op, "GT")) r = c > 0;
        else if (!strcasecmp(op, "GE")) r = c >= 0;
        else if (!strcasecmp(op, "LT")) r = c < 0;
        else if (!strcasecmp(op, "LE")) r = c <= 0;
    }
    return neg ? !r : r;
}

/* ---------------------------------------------------------------- running a command */

static struct script *cur_script;

static int jump_label(const char *label, int back)
{
    if (!cur_script)
    {
        fprintf(stderr, "Skip: tylko w skrypcie\n");
        return RETURN_ERROR;
    }
    int start = back ? 0 : cur_script->pc;
    for (int i = start; i < cur_script->nlines; i++)
    {
        struct cmdline c;
        if (parse(cur_script->lines[i], &c) < 0 || c.argc == 0)
            continue;
        if (label && !strcasecmp(c.argv[0], "Lab") && c.argc > 1 && !strcasecmp(c.argv[1], label))
        {
            cur_script->pc = i + 1;
            return 0;
        }
        if (!label && !strcasecmp(c.argv[0], "EndSkip"))
        {
            cur_script->pc = i + 1;
            return 0;
        }
    }
    fprintf(stderr, "Skip: nie ma etykiety %s\n", label ? label : "EndSkip");
    cur_script->pc = cur_script->nlines;
    return RETURN_ERROR;
}

static int spawn(char **argv, struct cmdline *c, int background)
{
    char host[AETHER_PATH_MAX];

    if (find_program(argv[0], host, sizeof(host)) < 0)
    {
        fprintf(stderr, "%s: Unknown command\n", argv[0]);
        fault_set(205, "nie znaleziono polecenia %s", argv[0]);
        return RETURN_ERROR;
    }
    if (is_script(host))
        return run_script(argv[0], c->argc, argv);

    fflush(NULL);
    pid_t pid = fork();
    if (pid < 0)
        return RETURN_FAIL;
    if (pid == 0)
    {
        signal(SIGINT, SIG_DFL);
        if (background)
            setsid();
        execv(host, argv);
        fprintf(stderr, "%s: %s\n", argv[0], strerror(errno));
        _exit(RETURN_FAIL);
    }
    if (background)
        return 0;
    int st;
    while (waitpid(pid, &st, 0) < 0 && errno == EINTR)
        ;
    if (WIFSIGNALED(st))
    {
        if (WTERMSIG(st) == SIGINT)
            printf("***Break\n");
        else
            printf("%s: przerwany sygnałem %d\n", argv[0], WTERMSIG(st));
        return RETURN_FAIL;
    }
    return WEXITSTATUS(st);
}

static int run_builtin(struct cmdline *c, int *handled);

static int execute(struct cmdline *c)
{
    int handled = 0, rc;

    /* aliases: the first word replaced, "[]" takes the rest of the line */
    struct var *al = c->argc ? var_find(aliases, c->argv[0]) : NULL;
    if (al)
    {
        char line[LINE_MAX_] = "", rest[LINE_MAX_] = "";
        for (int i = 1; i < c->argc; i++)
        {
            strncat(rest, i > 1 ? " " : "", sizeof(rest) - strlen(rest) - 1);
            strncat(rest, c->argv[i], sizeof(rest) - strlen(rest) - 1);
        }
        const char *br = strstr(al->value, "[]");
        if (br)
            snprintf(line, sizeof(line), "%.*s%s%s", (int)(br - al->value), al->value, rest, br + 2);
        else
            snprintf(line, sizeof(line), "%s %s", al->value, rest);
        struct cmdline c2;
        if (parse(line, &c2) < 0 || !c2.argc)
            return RETURN_ERROR;
        if (!c2.out) { c2.out = c->out; c2.append = c->append; }
        if (!c2.in) c2.in = c->in;
        al = NULL;
        return execute(&c2);
    }

    /* redirection: this command's stdin/stdout for its duration */
    int saved_in = -1, saved_out = -1;
    if (c->in || c->out)
    {
        char host[AETHER_PATH_MAX];
        fflush(stdout);
        if (c->in)
        {
            int fd = -1;
            if (aeth_resolve(c->in, ARF_EXISTING, host, sizeof(host)) == 0)
                fd = open(host, O_RDONLY | O_CLOEXEC);
            if (fd < 0)
            {
                fprintf(stderr, "Can't open %s for input\n", c->in);
                return RETURN_ERROR;
            }
            saved_in = dup(0);
            dup2(fd, 0);
            close(fd);
        }
        if (c->out)
        {
            int fd = -1;
            if (!strcasecmp(c->out, "NIL:"))
                fd = open("/dev/null", O_WRONLY | O_CLOEXEC);
            else if (aeth_resolve(c->out, ARF_PARENT, host, sizeof(host)) == 0)
                fd = open(host, O_WRONLY | O_CREAT | O_CLOEXEC | (c->append ? O_APPEND : O_TRUNC), 0644);
            if (fd < 0)
            {
                fprintf(stderr, "Can't open %s for output\n", c->out);
                if (saved_in >= 0) { dup2(saved_in, 0); close(saved_in); }
                return RETURN_ERROR;
            }
            saved_out = dup(1);
            dup2(fd, 1);
            close(fd);
        }
    }

    rc = run_builtin(c, &handled);
    if (!handled)
        rc = spawn(c->argv, c, 0);

    fflush(stdout);
    if (saved_in >= 0) { dup2(saved_in, 0); close(saved_in); }
    if (saved_out >= 0) { dup2(saved_out, 1); close(saved_out); }
    return rc;
}

static int run_builtin(struct cmdline *c, int *handled)
{
    int argc = c->argc;
    char **argv = c->argv;
    const char *cmd = argv[0];
    char buf[LINE_MAX_];

    *handled = 1;
    if (!strcasecmp(cmd, "CD"))           return bi_cd(argc, argv);
    if (!strcasecmp(cmd, "Echo"))         return bi_echo(argc, argv);
    if (!strcasecmp(cmd, "Lab"))          return 0;
    if (!strcasecmp(cmd, "EndSkip"))      return 0;
    if (!strcasecmp(cmd, "Resident") || !strcasecmp(cmd, "Stack"))
        return 0;                          /* nothing to do on Linux: kept so old scripts run */
    if (!strcasecmp(cmd, "Skip"))
    {
        const char *label = NULL;
        int back = 0;
        for (int i = 1; i < argc; i++)
            if (!strcasecmp(argv[i], "BACK"))
                back = 1;
            else
                label = argv[i];
        return jump_label(label, back);
    }
    if (!strcasecmp(cmd, "FailAt"))
    {
        if (argc > 1)
            failat = atoi(argv[1]);
        else
            printf("Fail limit: %d\n", failat);
        return 0;
    }
    if (!strcasecmp(cmd, "Quit"))
    {
        quit_req = argc > 1 ? atoi(argv[1]) : 0;
        return quit_req;
    }
    if (!strcasecmp(cmd, "EndCLI") || !strcasecmp(cmd, "EndShell"))
    {
        quit_req = 0;
        endcli = 1;
        return 0;
    }
    if (!strcasecmp(cmd, "Why"))
    {
        if (last_rc == 0)
            printf("Last command did not set a return code\n");
        else if (last_fault[0])
            printf("Last command failed because %s\n", last_fault);
        else
            printf("Last command failed with return code %d\n", last_rc);
        return 0;
    }
    if (!strcasecmp(cmd, "Set") || !strcasecmp(cmd, "SetEnv") || !strcasecmp(cmd, "Alias"))
    {
        struct var **list = !strcasecmp(cmd, "Alias") ? &aliases : &locals;
        int env = !strcasecmp(cmd, "SetEnv");
        if (argc == 1)
        {
            if (!env)
                for (struct var *v = *list; v; v = v->next)
                    printf("%-16s %s\n", v->name, v->value);
            return 0;
        }
        buf[0] = 0;
        for (int i = 2; i < argc; i++)
        {
            strncat(buf, i > 2 ? " " : "", sizeof(buf) - strlen(buf) - 1);
            strncat(buf, argv[i], sizeof(buf) - strlen(buf) - 1);
        }
        if (env)
            return env_set(argv[1], buf) == 0 ? 0 : RETURN_ERROR;
        var_set(list, argv[1], buf);
        return 0;
    }
    if (!strcasecmp(cmd, "Unset") || !strcasecmp(cmd, "Unalias") || !strcasecmp(cmd, "UnsetEnv"))
    {
        if (argc < 2)
            return RETURN_ERROR;
        if (!strcasecmp(cmd, "UnsetEnv"))
        {
            char host[AETHER_PATH_MAX];
            snprintf(buf, sizeof(buf), "ENV:%s", argv[1]);
            if (aeth_resolve(buf, ARF_EXISTING, host, sizeof(host)) == 0)
                unlink(host);
            return 0;
        }
        var_unset(!strcasecmp(cmd, "Unalias") ? &aliases : &locals, argv[1]);
        return 0;
    }
    if (!strcasecmp(cmd, "Get") || !strcasecmp(cmd, "GetEnv"))
    {
        if (argc < 2)
            return RETURN_ERROR;
        const char *v = !strcasecmp(cmd, "GetEnv") ? (env_get(argv[1], buf, sizeof(buf)) == 0 ? buf : NULL)
                                                    : var_value(argv[1], buf, sizeof(buf));
        if (!v)
            return RETURN_WARN;
        printf("%s\n", v);
        return 0;
    }
    if (!strcasecmp(cmd, "Prompt"))
    {
        snprintf(prompt, sizeof(prompt), "%s", argc > 1 ? argv[1] : "%N.%S> ");
        return 0;
    }
    if (!strcasecmp(cmd, "Path"))
    {
        int add = 0, reset = 0, rem = 0;
        for (int i = 1; i < argc; i++)
        {
            if (!strcasecmp(argv[i], "ADD")) add = 1;
            else if (!strcasecmp(argv[i], "RESET")) reset = 1;
            else if (!strcasecmp(argv[i], "REMOVE")) rem = 1;
            else if (!strcasecmp(argv[i], "SHOW") || !strcasecmp(argv[i], "QUIET")) ;
            else add = 1;
        }
        if (reset)
            npaths = 1;                    /* C: stays */
        if (!add && !rem && !reset)
        {
            printf("Current directory\n");
            for (int i = 0; i < npaths; i++)
                printf("%s\n", paths[i]);
            return 0;
        }
        for (int i = 1; i < argc; i++)
        {
            const char *a = argv[i];
            if (!strcasecmp(a, "ADD") || !strcasecmp(a, "RESET") || !strcasecmp(a, "REMOVE") ||
                !strcasecmp(a, "SHOW") || !strcasecmp(a, "QUIET"))
                continue;
            if (rem)
            {
                for (int j = 0; j < npaths; j++)
                    if (!strcasecmp(paths[j], a))
                    {
                        memmove(&paths[j], &paths[j + 1], (size_t)(npaths - j - 1) * sizeof(paths[0]));
                        npaths--;
                        break;
                    }
            }
            else if (npaths < 16)
                snprintf(paths[npaths++], sizeof(paths[0]), "%s", a);
        }
        return 0;
    }
    if (!strcasecmp(cmd, "Ask"))
    {
        char ans[16];
        printf("%s ", argc > 1 ? argv[1] : "?");
        fflush(stdout);
        if (!fgets(ans, sizeof(ans), stdin))
            return 0;
        return (ans[0] == 'y' || ans[0] == 'Y' || ans[0] == 't' || ans[0] == 'T') ? RETURN_WARN : 0;
    }
    if (!strcasecmp(cmd, "Execute"))
    {
        if (argc < 2)
        {
            fprintf(stderr, "Execute: podaj skrypt\n");
            return RETURN_ERROR;
        }
        return run_script(argv[1], argc - 1, argv + 1);
    }
    if (!strcasecmp(cmd, "Run"))
    {
        if (argc < 2)
            return RETURN_ERROR;
        buf[0] = 0;
        for (int i = 1; i < argc; i++)
        {
            /* quote words again: the child parses the line once more */
            strncat(buf, i > 1 ? " \"" : "\"", sizeof(buf) - strlen(buf) - 1);
            for (const char *q = argv[i]; *q && strlen(buf) < sizeof(buf) - 4; q++)
            {
                if (*q == '"' || *q == '*')
                    strncat(buf, "*", sizeof(buf) - strlen(buf) - 1);
                strncat(buf, (char[2]){ *q, 0 }, sizeof(buf) - strlen(buf) - 1);
            }
            strncat(buf, "\"", sizeof(buf) - strlen(buf) - 1);
        }
        fflush(NULL);
        pid_t pid = fork();
        if (pid == 0)
        {
            setsid();
            signal(SIGINT, SIG_IGN);
            cli_register(argv[1]);
            int rc = run_line(buf, -1);
            cli_unregister();
            _exit(rc);
        }
        if (pid < 0)
            return RETURN_FAIL;
        /* the child takes the next free number; show it like the Amiga does */
        usleep(20000);
        char d[AETHER_PATH_MAX];
        snprintf(d, sizeof(d), "%s/cli", aeth_rundir());
        for (int n = 1; n < 1000; n++)
        {
            char p[AETHER_PATH_MAX + 16];
            int pp = 0;
            snprintf(p, sizeof(p), "%s/%d", d, n);
            FILE *f = fopen(p, "r");
            if (!f)
                continue;
            if (fscanf(f, "%d", &pp) != 1)
                pp = 0;
            fclose(f);
            if (pp == pid)
            {
                printf("[CLI %d]\n", n);
                break;
            }
        }
        return 0;
    }
    *handled = 0;
    return 0;
}

/* One line: If/Else/EndIf decide whether it runs at all. Returns its rc. */
static int run_line(const char *line, int capture_fd)
{
    struct cmdline c;
    if (capture_fd >= 0)
    {
        dup2(capture_fd, 1);
        close(capture_fd);
    }
    if (parse(line, &c) < 0)
    {
        fprintf(stderr, "Linia za długa\n");
        return RETURN_ERROR;
    }
    if (c.argc == 0)
        return last_rc;

    const char *cmd = c.argv[0];
    int skipping = if_depth > 0 && if_skip[if_depth - 1];
    if (!strcasecmp(cmd, "If"))
    {
        if (if_depth == 32)
            return RETURN_ERROR;
        if_skip[if_depth] = skipping ? 2 : !truth(c.argc, c.argv);   /* 2 = inside a skipped block */
        if_depth++;
        return last_rc;
    }
    if (!strcasecmp(cmd, "Else"))
    {
        if (if_depth && if_skip[if_depth - 1] != 2)
            if_skip[if_depth - 1] = !if_skip[if_depth - 1];
        return last_rc;
    }
    if (!strcasecmp(cmd, "EndIf"))
    {
        if (if_depth)
            if_depth--;
        return last_rc;
    }
    if (skipping)
        return last_rc;

    last_fault[0] = 0;
    cli_update(cmd);
    int rc = execute(&c);
    cli_update("Shell");
    last_rc = rc;
    char num[16];
    snprintf(num, sizeof(num), "%d", rc);
    var_set(&locals, "RC", num);
    return rc;
}

/* ---------------------------------------------------------------- scripts */

/* .KEY template: <name> and <name$default> in the lines take the arguments */
static void key_substitute(char *line, size_t sz, const char *tmpl, intptr_t *vals, int n,
                           const char *bra, const char *ket, const char *dollar)
{
    char out[LINE_MAX_];
    size_t o = 0;
    for (const char *p = line; *p && o < sizeof(out) - 1;)
    {
        size_t bl = strlen(bra);
        if (!strncmp(p, bra, bl))
        {
            const char *end = strstr(p + bl, ket);
            if (end)
            {
                char name[64], def[256] = "";
                size_t nl = (size_t)(end - p - bl);
                snprintf(name, sizeof(name), "%.*s", (int)nl, p + bl);
                char *d = strstr(name, dollar);
                if (d)
                {
                    snprintf(def, sizeof(def), "%s", d + strlen(dollar));
                    *d = 0;
                }
                /* find the template item by name */
                const char *val = NULL;
                const char *t = tmpl;
                for (int i = 0; i < n && t; i++)
                {
                    size_t l = strcspn(t, "/,=");
                    if (l == strlen(name) && !strncasecmp(t, name, l))
                    {
                        val = (const char *)vals[i];
                        break;
                    }
                    t = strchr(t, ',');
                    if (t)
                        t++;
                }
                const char *v = (val && *val) ? val : def;
                for (; *v && o < sizeof(out) - 1; v++)
                    out[o++] = *v;
                p = end + strlen(ket);
                continue;
            }
        }
        out[o++] = *p++;
    }
    out[o] = 0;
    snprintf(line, sz, "%s", out);
}

static int run_script(const char *apath, int argc, char **argv)
{
    char host[AETHER_PATH_MAX];
    if (aeth_resolve(apath, ARF_EXISTING, host, sizeof(host)) < 0)
    {
        char s[AETHER_PATH_MAX + 4];
        snprintf(s, sizeof(s), "S:%s", apath);    /* Execute looks in S: too */
        if (strchr(apath, ':') || aeth_resolve(s, ARF_EXISTING, host, sizeof(host)) < 0)
        {
            fprintf(stderr, "Execute: nie mogę otworzyć %s\n", apath);
            return RETURN_ERROR;
        }
    }
    FILE *f = fopen(host, "r");
    if (!f)
    {
        fprintf(stderr, "Execute: %s: %s\n", apath, strerror(errno));
        return RETURN_ERROR;
    }
    struct script s = { 0 };
    char line[LINE_MAX_];
    while (fgets(line, sizeof(line), f))
    {
        line[strcspn(line, "\r\n")] = 0;
        s.lines = realloc(s.lines, (size_t)(s.nlines + 1) * sizeof(char *));
        s.lines[s.nlines++] = strdup(line);
    }
    fclose(f);
    s.name = strdup(apath);

    /* dot commands at the top: .KEY, .BRA, .KET, .DOLLAR, .DEF */
    char tmpl[512] = "", bra[4] = "<", ket[4] = ">", dollar[4] = "$";
    intptr_t vals[32];
    int nvals = 0, start = 0;
    for (; start < s.nlines; start++)
    {
        char *l = s.lines[start];
        while (*l == ' ' || *l == '\t')
            l++;
        if (!*l || *l == ';')
            continue;                  /* comments may come before the dot commands */
        if (*l != '.')
            break;
        char *arg = l + strcspn(l, " \t");
        while (*arg == ' ' || *arg == '\t')
            arg++;
        if (!strncasecmp(l, ".KEY", 4) || !strncasecmp(l, ".K ", 3))
            snprintf(tmpl, sizeof(tmpl), "%s", arg);
        else if (!strncasecmp(l, ".BRA", 4))
            snprintf(bra, sizeof(bra), "%.3s", arg);
        else if (!strncasecmp(l, ".KET", 4))
            snprintf(ket, sizeof(ket), "%.3s", arg);
        else if (!strncasecmp(l, ".DOLLAR", 7) || !strncasecmp(l, ".DOL", 4))
            snprintf(dollar, sizeof(dollar), "%.3s", arg);
    }
    if (tmpl[0])
    {
        for (const char *t = tmpl; t; t = strchr(t, ','), t = t ? t + 1 : NULL)
            nvals++;
        if (nvals > 32)
            nvals = 32;
        if (aeth_readargs(tmpl, vals, nvals, argc, argv) < 0)
        {
            fprintf(stderr, "Execute: %s: %s\n", apath, aeth_fault());
            return RETURN_ERROR;
        }
        /* /M values: joined by spaces for substitution */
        for (int i = 0; i < nvals; i++)
        {
            const char *t = tmpl;
            for (int j = 0; j < i && t; j++)
            {
                t = strchr(t, ',');
                if (t)
                    t++;
            }
            size_t l = strcspn(t ? t : "", ",");
            if (t && memmem(t, l, "/M", 2) && vals[i])
            {
                char **m = (char **)vals[i];
                static char joined[8][LINE_MAX_];
                char *j = joined[i % 8];
                j[0] = 0;
                for (int k = 0; m[k]; k++)
                {
                    strncat(j, k ? " " : "", LINE_MAX_ - strlen(j) - 1);
                    strncat(j, m[k], LINE_MAX_ - strlen(j) - 1);
                }
                vals[i] = (intptr_t)j;
            }
        }
    }

    struct script *outer = cur_script;
    int outer_depth = if_depth, rc = 0;
    cur_script = &s;
    s.pc = start;
    while (s.pc < s.nlines && quit_req < 0 && !break_req)
    {
        snprintf(line, sizeof(line), "%s", s.lines[s.pc++]);
        if (tmpl[0])
            key_substitute(line, sizeof(line), tmpl, vals, nvals, bra, ket, dollar);
        rc = run_line(line, -1);
        if (rc >= failat && !(if_depth && if_skip[if_depth - 1]))
        {
            printf("%s failed returncode %d\n", s.name, rc);
            break;
        }
    }
    if (break_req)
    {
        printf("***Break: %s\n", s.name);
        break_req = 0;
        rc = RETURN_FAIL;
    }
    if (quit_req >= 0 && outer)
    {
        rc = quit_req;
        quit_req = -1;                 /* Quit ends this script only */
    }
    if_depth = outer_depth;
    cur_script = outer;
    for (int i = 0; i < s.nlines; i++)
        free(s.lines[i]);
    free(s.lines);
    free(s.name);
    return rc;
}

/* ---------------------------------------------------------------- interactive */

static void show_prompt(void)
{
    char cwd[AETHER_PATH_MAX], a[AETHER_PATH_MAX];
    if (!getcwd(cwd, sizeof(cwd)) || aeth_to_amiga(cwd, a, sizeof(a)) < 0)
        snprintf(a, sizeof(a), "%s", cwd);
    for (const char *p = prompt; *p; p++)
    {
        if (*p == '%' && p[1])
        {
            p++;
            if (*p == 'N' || *p == 'n')
                printf("%d", cli_num);
            else if (*p == 'S' || *p == 's')
                printf("%s", a);
            else if (*p == 'R' || *p == 'r')
                printf("%d", last_rc);
            else
                putchar(*p);
        }
        else
            putchar(*p);
    }
    fflush(stdout);
}

static void on_int(int sig)
{
    (void)sig;
    break_req = 1;
}

int main(int argc, char **argv)
{
    struct sigaction sa = { 0 };
    sa.sa_handler = on_int;
    sigaction(SIGINT, &sa, NULL);
    signal(SIGPIPE, SIG_DFL);

    snprintf(paths[npaths++], sizeof(paths[0]), "C:");
    if (!getenv("AETHER_RUN") && access("/run/aether", F_OK) != 0)
        fprintf(stderr, "Shell: brak /run/aether — woluminy i przypisania nie są ustawione\n");

    if (argc >= 3 && !strcmp(argv[1], "-c"))
    {
        int rc = run_line(argv[2], -1);
        return rc;
    }

    cli_register("Shell");
    atexit(cli_unregister);

    /* Shell FROM script: the script first (the Initial CLI's Startup-Sequence), then interactive */
    if (argc >= 3 && !strcasecmp(argv[1], "FROM"))
    {
        run_script(argv[2], argc - 2, argv + 2);
        if (endcli)
            return 0;              /* the Startup-Sequence ended with EndCLI: the window goes */
        quit_req = -1;
    }
    else if (argc >= 2)
    {
        int rc = run_script(argv[1], argc - 1, argv + 1);
        return rc;
    }

    {
        /* every new interactive Shell runs S:Shell-Startup first (prompt, aliases) */
        char host[AETHER_PATH_MAX];
        if (aeth_resolve("S:Shell-Startup", ARF_EXISTING, host, sizeof(host)) == 0)
            run_script("S:Shell-Startup", 1, (char *[]){ "S:Shell-Startup", NULL });
    }
    printf("AetherOS Shell %d\n", cli_num);
    char line[LINE_MAX_];
    for (;;)
    {
        break_req = 0;
        show_prompt();
        if (!fgets(line, sizeof(line), stdin))
            break;
        line[strcspn(line, "\r\n")] = 0;
        run_line(line, -1);
        if (quit_req >= 0)
            break;
    }
    if (quit_req < 0)
        printf("\n");
    return quit_req > 0 ? quit_req : 0;
}
