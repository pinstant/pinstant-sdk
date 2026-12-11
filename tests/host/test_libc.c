// SPDX-License-Identifier: MIT
// test_libc.c - host test of the SDK libc additions (string/ctype extras,
// struct tm time functions, locale, signals, freopen/tmpfile/stat and the
// POSIX fd calls) against glibc. tests/host/run_libc_test.sh builds the SDK
// libc with its own headers, prefixes its symbols with pin_, and links it
// with this file, which also provides the kernel's file API (pin_abi fs_*)
// on two host folders (save/ and game/).
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stdarg.h>
#include <time.h>
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>
#include <pinstant/pin_abi.h>

static int fails;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL line %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); fails++; } } while (0)

// ---- the SDK libc, prefixed ----
typedef struct pfile PFILE;
struct ptm { int tm_sec, tm_min, tm_hour, tm_mday, tm_mon, tm_year, tm_wday, tm_yday, tm_isdst; };
struct pstat {                     // runtime/libc/include/sys/stat.h layout
    unsigned long st_dev, st_ino;
    unsigned int st_mode;
    unsigned st_nlink, st_uid, st_gid;
    long st_size;
    long st_blksize, st_blocks;
    long at, mt, ct;                 // st_atime, st_mtime, st_ctime (glibc macros)
};
extern int pin_errno;
void   pin_libc_heap_init(void *base, size_t size);
size_t pin_strspn(const char *, const char *);
size_t pin_strcspn(const char *, const char *);
char  *pin_strpbrk(const char *, const char *);
char  *pin_strtok(char *, const char *);
char  *pin_strtok_r(char *, const char *, char **);
char  *pin_strndup(const char *, size_t);
char  *pin_strerror(int);
int    pin_strcoll(const char *, const char *);
int    pin_iscntrl(int), pin_isgraph(int), pin_ispunct(int), pin_isblank(int);
struct ptm *pin_gmtime_r(const long *, struct ptm *);
long   pin_mktime(struct ptm *);
size_t pin_strftime(char *, size_t, const char *, const struct ptm *);
double pin_difftime(long, long);
char  *pin_setlocale(int, const char *);
struct plconv { char *decimal_point, *thousands_sep, *grouping; };
struct plconv *pin_localeconv(void);
void (*pin_signal(int, void (*)(int)))(int);
int    pin_raise(int);
void  *pin_bsearch(const void *, const void *, size_t, size_t, int (*)(const void *, const void *));
long long pin_strtoll(const char *, char **, int);
PFILE *pin_fopen(const char *, const char *);
int    pin_fclose(PFILE *);
size_t pin_fread(void *, size_t, size_t, PFILE *);
size_t pin_fwrite(const void *, size_t, size_t, PFILE *);
int    pin_fseeko(PFILE *, long, int);
long   pin_ftello(PFILE *);
PFILE *pin_freopen(const char *, const char *, PFILE *);
PFILE *pin_tmpfile(void);
char  *pin_tmpnam(char *);
int    pin_setvbuf(PFILE *, char *, int, size_t);
int    pin_fileno(PFILE *);
int    pin_fprintf(PFILE *, const char *, ...);
int    pin_vfscanf(PFILE *, const char *, va_list);
int    pin_pin_file_same_path(PFILE *, PFILE *);
static int scan_file(PFILE *f, const char *fmt, ...) {
    va_list args; va_start(args, fmt);
    int result = pin_vfscanf(f, fmt, args);
    va_end(args); return result;
}
int    pin_stat(const char *, struct pstat *);
int    pin_fstat(int, struct pstat *);
int    pin_open(const char *, int, ...);
long   pin_read(int, void *, size_t);
long   pin_write(int, const void *, size_t);
long   pin_lseek(int, long, int);
int    pin_close(int);
int    pin_access(const char *, int);
extern PFILE *pin_stdout;
// SDK flag values (runtime/libc/include/fcntl.h)
#define P_RDONLY 0
#define P_WRONLY 1
#define P_RDWR 2
#define P_CREAT 0x40
#define P_EXCL 0x80
#define P_TRUNC 0x200
#define P_APPEND 0x400

// ---- the kernel file API on host folders ----
static char dir_save[256], dir_game[256];
static int hpath(uint32_t root, const char *p, char *out, size_t cap)
{
    if (root != PIN_ROOT_SAVE && root != PIN_ROOT_GAME) return PIN_E_INVAL;
    snprintf(out, cap, "%s/%s", root == PIN_ROOT_SAVE ? dir_save : dir_game, p);
    return 0;
}
static int perr(void)
{
    switch (errno) {
    case ENOENT: return PIN_E_NOENT;
    case EEXIST: return PIN_E_EXIST;
    case EACCES: return PIN_E_ACCES;
    case EISDIR: return PIN_E_ISDIR;
    case ENOTDIR: return PIN_E_NOTDIR;
    default: return PIN_E_IO;
    }
}
static int h_open(uint32_t root, const char *p, uint32_t fl)
{
    char b[600];
    int r = hpath(root, p, b, sizeof b);
    if (r) return r;
    if (root == PIN_ROOT_GAME && (fl & PIN_O_WRITE)) return PIN_E_ACCES;
    int of = (fl & PIN_O_WRITE) ? ((fl & PIN_O_READ) ? O_RDWR : O_WRONLY) : O_RDONLY;
    if (fl & PIN_O_CREATE) of |= O_CREAT;
    if (fl & PIN_O_TRUNC) of |= O_TRUNC;
    if (fl & PIN_O_EXCL) of |= O_EXCL;
    int fd = open(b, of, 0644);
    return fd < 0 ? perr() : fd;
}
static int64_t h_read(int fd, void *b, uint64_t n) { ssize_t k = read(fd, b, n); return k < 0 ? perr() : k; }
static int64_t h_write(int fd, const void *b, uint64_t n) { ssize_t k = write(fd, b, n); return k < 0 ? perr() : k; }
static int64_t h_seek(int fd, int64_t off, int wh) { off_t k = lseek(fd, off, wh == PIN_SEEK_SET ? SEEK_SET : wh == PIN_SEEK_CUR ? SEEK_CUR : SEEK_END); return k < 0 ? perr() : k; }
static int h_sync(int fd) { (void)fd; return 0; }
static int h_close(int fd) { return close(fd) ? perr() : 0; }
static int h_stat(uint32_t root, const char *p, struct pin_stat *o)
{
    char b[600];
    int r = hpath(root, p, b, sizeof b);
    if (r) return r;
    struct stat st;
    if (stat(b, &st)) return perr();
    o->size = (uint64_t)st.st_size;
    o->mtime_us = (int64_t)st.st_mtime * 1000000;
    o->type = S_ISDIR(st.st_mode) ? PIN_FT_DIR : PIN_FT_FILE;
    return 0;
}
static int h_rename(uint32_t root, const char *a, const char *b)
{
    char x[600], y[600];
    hpath(root, a, x, sizeof x); hpath(root, b, y, sizeof y);
    return rename(x, y) ? perr() : 0;
}
static int h_remove(uint32_t root, const char *p)
{
    char b[600];
    hpath(root, p, b, sizeof b);
    return remove(b) ? perr() : 0;
}
static int h_mkdir(uint32_t root, const char *p)
{
    char b[600];
    hpath(root, p, b, sizeof b);
    return mkdir(b, 0755) ? perr() : 0;
}

static struct pin_abi abi;
const struct pin_abi *pin___pin_abi = &abi;
void pin_pin_log_str(int l, const char *s) { (void)l; (void)s; }
static char heap[64 << 20];
void pin___pin_heap_init(void) { pin_libc_heap_init(heap, sizeof heap); }

static int sig_seen;
static void on_sig(int s) { sig_seen = s; }
static int icmp(const void *a, const void *b) { return *(const int *)a - *(const int *)b; }

static int put(const char *name, const char *text)          // host file in a root
{
    char b[600];
    snprintf(b, sizeof b, "%s", name);
    FILE *f = fopen(b, "w");
    if (!f) return -1;
    fputs(text, f);
    fclose(f);
    return 0;
}

int main(void)
{
    pin___pin_heap_init();
    abi.fs_open = h_open; abi.fs_read = h_read; abi.fs_write = h_write; abi.fs_seek = h_seek;
    abi.fs_sync = h_sync; abi.fs_close = h_close; abi.fs_stat = h_stat; abi.fs_rename = h_rename;
    abi.fs_remove = h_remove; abi.fs_mkdir = h_mkdir;
    char tmpl[] = "/tmp/pinlibcXXXXXX";
    char *root = mkdtemp(tmpl);
    snprintf(dir_save, sizeof dir_save, "%s/save", root);
    snprintf(dir_game, sizeof dir_game, "%s/game", root);
    mkdir(dir_save, 0755); mkdir(dir_game, 0755);

    // ---- string / ctype against glibc
    const char *ss[] = { "", "abc", "  hello, world;", "a1b2c3", "\t\n x" };
    const char *sets[] = { "", "abc", " ,;", "0123456789", "\t\n " };
    for (unsigned i = 0; i < 5; i++) for (unsigned j = 0; j < 5; j++) {
        CHECK(pin_strspn(ss[i], sets[j]) == strspn(ss[i], sets[j]), "strspn(%s,%s)", ss[i], sets[j]);
        CHECK(pin_strcspn(ss[i], sets[j]) == strcspn(ss[i], sets[j]), "strcspn");
        CHECK(pin_strpbrk(ss[i], sets[j]) == strpbrk(ss[i], sets[j]), "strpbrk");
    }
    for (int c = -1; c < 256; c++) {
        CHECK(!pin_iscntrl(c) == !(c >= 0 && c < 128 && iscntrl(c)), "iscntrl %d", c);
        CHECK(!pin_isgraph(c) == !(c >= 0 && c < 128 && isgraph(c)), "isgraph %d", c);
        CHECK(!pin_ispunct(c) == !(c >= 0 && c < 128 && ispunct(c)), "ispunct %d", c);
        CHECK(!pin_isblank(c) == !(c >= 0 && c < 128 && isblank(c)), "isblank %d", c);
    }
    char t1[] = "  a, b,,c ", t2[] = "  a, b,,c ";
    for (char *x = pin_strtok(t1, " ,"), *y = strtok(t2, " ,");; x = pin_strtok(0, " ,"), y = strtok(0, " ,")) {
        CHECK((x == 0) == (y == 0) && (!x || !strcmp(x, y)), "strtok");
        if (!x || !y) break;
    }
    char *nd = pin_strndup("abcdef", 3);
    CHECK(nd && !strcmp(nd, "abc"), "strndup");
    CHECK(!strcmp(pin_strerror(2), "No such file or directory"), "strerror(ENOENT)");
    CHECK(pin_strcoll("a", "b") < 0, "strcoll");
    CHECK(pin_strtoll("-9000000000", 0, 10) == -9000000000LL, "strtoll");
    int arr[] = { 1, 3, 5, 7, 9, 11 }, key = 7, miss = 4;
    CHECK(pin_bsearch(&key, arr, 6, sizeof(int), icmp) == &arr[3], "bsearch hit");
    CHECK(pin_bsearch(&miss, arr, 6, sizeof(int), icmp) == 0, "bsearch miss");

    // ---- time against glibc (UTC)
    const char *fmts[] = { "%Y-%m-%d %H:%M:%S", "%a %A %b %B %d %e %j %u %w", "%I:%M %p %y %C", "%F %T %D %R %%",
                           "%c", "%U %W", "%s" };
    for (long long s = -2208988800LL; s < 4102444800LL; s += 7777777) {
        long ps = (long)s; time_t hs = (time_t)s;
        struct ptm a; struct tm b;
        pin_gmtime_r(&ps, &a); gmtime_r(&hs, &b);
        CHECK(a.tm_year == b.tm_year && a.tm_mon == b.tm_mon && a.tm_mday == b.tm_mday && a.tm_hour == b.tm_hour &&
              a.tm_min == b.tm_min && a.tm_sec == b.tm_sec && a.tm_wday == b.tm_wday && a.tm_yday == b.tm_yday,
              "gmtime %lld", s);
        struct ptm c = a;
        CHECK(pin_mktime(&c) == ps, "mktime round trip %lld", s);
        for (unsigned k = 0; k < sizeof fmts / sizeof fmts[0]; k++) {
            char x[128], y[128];
            size_t n1 = pin_strftime(x, sizeof x, fmts[k], &a);
            size_t n2 = strftime(y, sizeof y, fmts[k], &b);
            CHECK(n1 == n2 && !strcmp(x, y), "strftime '%s' at %lld: '%s' vs '%s'", fmts[k], s, x, y);
        }
    }
    struct ptm m = { .tm_year = 124, .tm_mon = 13, .tm_mday = 31, .tm_hour = 25 };   // normalises to 2025-03-04 01:00
    long mt = pin_mktime(&m);
    CHECK(m.tm_year == 125 && m.tm_mon == 2 && m.tm_mday == 4 && m.tm_hour == 1, "mktime normalise %d-%d-%d %d",
          m.tm_year, m.tm_mon, m.tm_mday, m.tm_hour);
    CHECK(mt == 1741050000L, "mktime value %ld", mt);
    char sm[4];
    CHECK(pin_strftime(sm, sizeof sm, "%Y", &m) == 0, "strftime too small -> 0");
    CHECK(pin_difftime(10, 4) == 6.0, "difftime");

    // ---- locale, signals
    CHECK(pin_setlocale(0, "") && !strcmp(pin_setlocale(0, 0), "C"), "setlocale C");
    CHECK(pin_setlocale(0, "de_DE.UTF-8") == 0, "setlocale other -> NULL");
    CHECK(!strcmp(pin_localeconv()->decimal_point, "."), "localeconv");
    pin_signal(10, on_sig);
    CHECK(pin_raise(10) == 0 && sig_seen == 10, "raise calls the handler");
    CHECK(pin_signal(10, (void (*)(int))1) == (void (*)(int))0, "handler reset to SIG_DFL after delivery");
    CHECK(pin_raise(10) == 0, "SIG_IGN");

    // ---- files: stat, fd calls, freopen, tmpfile
    char gp[600];
    snprintf(gp, sizeof gp, "%s/data.txt", dir_game);
    put(gp, "game data\n");
    struct pstat st;
    CHECK(pin_stat("data.txt", &st) == 0 && st.st_size == 10 && (st.st_mode & 0170000) == 0100000, "stat file in game");
    CHECK(pin_stat("nope.txt", &st) == -1 && pin_errno == 2, "stat missing -> ENOENT");
    int fd = pin_open("data.txt", P_RDONLY);
    char rb[32] = { 0 };
    CHECK(fd >= 3 && pin_read(fd, rb, 4) == 4 && !memcmp(rb, "game", 4), "open/read");
    CHECK(pin_lseek(fd, 0, 2) == 10 && pin_lseek(fd, 5, 0) == 5 && pin_read(fd, rb, 10) == 5 && !memcmp(rb, "data\n", 5), "lseek");
    CHECK(pin_fstat(fd, &st) == 0 && st.st_size == 10, "fstat");
    CHECK(pin_close(fd) == 0 && pin_close(fd) == -1, "close twice");
    CHECK(pin_open("missing.bin", P_RDWR) == -1 && pin_errno == 2, "open missing without O_CREAT");
    fd = pin_open("sub/new.bin", P_WRONLY | P_CREAT | P_TRUNC, 0644);
    CHECK(fd >= 3 && pin_write(fd, "hello", 5) == 5, "creat + write");
    CHECK(pin_close(fd) == 0 && pin_stat("save:sub/new.bin", &st) == 0 && st.st_size == 5, "crash-safe write lands at close");
    CHECK(pin_open("sub/new.bin", P_WRONLY | P_CREAT | P_EXCL) == -1 && pin_errno == 17, "O_EXCL on existing");
    fd = pin_open("sub/new.bin", P_RDWR);
    CHECK(fd >= 3 && pin_lseek(fd, 0, 2) == 5 && pin_write(fd, "!!", 2) == 2 && pin_close(fd) == 0, "r+ append by seek");
    fd = pin_open("sub/new.bin", P_WRONLY | P_APPEND);
    CHECK(fd >= 3 && pin_write(fd, "?", 1) == 1 && pin_close(fd) == 0, "O_APPEND");
    PFILE *f = pin_fopen("sub/new.bin", "r");
    char fb[16] = { 0 };
    CHECK(f && pin_fread(fb, 1, 15, f) == 8 && !strcmp(fb, "hello!!?"), "content after writes: '%s'", fb);
    CHECK(pin_fseeko(f, 2, 0) == 0 && pin_ftello(f) == 2, "fseeko/ftello");
    CHECK(pin_setvbuf(f, 0, 2, 0) == 0, "setvbuf");
    int fdn = pin_fileno(f);
    CHECK(fdn >= 3 && pin_read(fdn, fb, 3) == 3 && !memcmp(fb, "llo", 3), "fileno + read");
    f = pin_freopen("data.txt", "r", f);
    CHECK(f && pin_fread(fb, 1, 4, f) == 4 && !memcmp(fb, "game", 4), "freopen");
    CHECK(pin_fclose(f) == 0, "fclose after freopen");
    f = pin_fopen("save:scan.txt", "w");
    CHECK(f && pin_fprintf(f, "6 Quake 2.5\n") > 0 && pin_fclose(f) == 0, "scanner fixture");
    f = pin_fopen("save:scan.txt", "r");
    int version = 0; float amount = 0; char name[16] = {0};
    CHECK(f && scan_file(f, "%i %15s %f", &version, name, &amount) == 3 &&
          version == 6 && !strcmp(name, "Quake") && amount == 2.5f, "vfscanf forwarded argument list");
    CHECK(scan_file(f, "%i", &version) == EOF && pin_fclose(f) == 0, "vfscanf EOF");
    PFILE *gamepath = pin_fopen("game:data.txt", "r");
    PFILE *overlay = pin_fopen("./data.txt", "r");
    CHECK(gamepath && overlay && pin_pin_file_same_path(gamepath, overlay), "open overlay records resolved game root");
    PFILE *saved = pin_fopen("save:data.txt", "w");
    CHECK(saved && pin_fprintf(saved, "save") == 4 && pin_fclose(saved) == 0, "shadowing file fixture");
    saved = pin_fopen("./data.txt", "r");
    CHECK(saved && !pin_pin_file_same_path(gamepath, saved), "same name in different roots stays distinct");
    CHECK(pin_fclose(saved) == 0 && pin_fclose(gamepath) == 0 && pin_fclose(overlay) == 0, "path identity cleanup");
    PFILE *so = pin_freopen("save:out.log", "w", pin_stdout);
    CHECK(so == pin_stdout && pin_fprintf(pin_stdout, "to file %d", 42) > 0 && pin_fclose(pin_stdout) == 0, "freopen stdout");
    CHECK(pin_stat("save:out.log", &st) == 0 && st.st_size == 10, "stdout went to the file");
    char tn[32];
    CHECK(pin_tmpnam(tn) && !strncmp(tn, "save:/tmp/pin-tmp", 17), "tmpnam");
    PFILE *tf = pin_tmpfile();
    CHECK(tf && pin_fwrite("scratch", 1, 7, tf) == 7 && pin_fseeko(tf, 0, 0) == 0 && pin_fread(fb, 1, 7, tf) == 7 &&
          !memcmp(fb, "scratch", 7), "tmpfile read back");
    CHECK(pin_fclose(tf) == 0, "tmpfile close");
    char tdir[600];
    snprintf(tdir, sizeof tdir, "%s/tmp", dir_save);
    int left = 0;
    { char cmd[700]; snprintf(cmd, sizeof cmd, "ls -A %s | wc -l", tdir); FILE *pp = popen(cmd, "r"); if (pp) { if (fscanf(pp, "%d", &left) != 1) left = -1; pclose(pp); } }
    CHECK(left == 0, "tmpfile leaves nothing behind (%d)", left);
    CHECK(pin_stat("sub", &st) == 0 && (st.st_mode & 0170000) == 0040000, "stat folder");

    char cmd[600];
    snprintf(cmd, sizeof cmd, "rm -rf %s", root);
    if (system(cmd)) {}
    printf(fails ? "libc: %d FAILED\n" : "libc: all passed\n", fails);
    return fails != 0;
}
