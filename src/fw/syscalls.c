/* newlib system calls. Console = MMIO UART. Files: the FAT volume of the SD2 card (kg_fs.c, Ф1), else the
   read-only table of the sims (FTAB_ADDR), found by the last path element (one flat directory). */
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/times.h>
#include <dirent.h>
#include "mmio.h"
#include "kg_plat.h"
#include "kg_fs.h"

extern char __heap_start[], __heap_end[];
int _write(int fd, const char *buf, int len);
static char *brk_ptr = __heap_start;
void *_sbrk(ptrdiff_t incr)
{
    char *old = brk_ptr;
    if (brk_ptr + incr > __heap_end || brk_ptr + incr < __heap_start)
    {
        static const char m[] = "sbrk: out of heap\n";
        _write(2, m, sizeof m - 1);
        errno = ENOMEM; return (void *)-1;
    }
    brk_ptr += incr;
    return old;
}
size_t kg_heap_used(void) { return (size_t)(brk_ptr - __heap_start); }

typedef struct { char name[56]; uint32_t addr, size; } ftab_t;
#define FTAB ((const ftab_t *)FTAB_ADDR)
#define NFD 8
/* kind 1: a file of the table (f, pos); kind 2: a file of the SD card (h: kg_fs.c); kind 3: a file of the SD card
   opened read only, through a window (Ф2, the loads): ft2-clone reads modules by many small freads and fseeks
   (newlib: a buffer of 1 KB, refilled at any offset), which made FatFs read most sectors twice, one CMD17 each.
   The window: WIN bytes at a sector boundary, filled by one f_read (FatFs reads the run of sectors by CMD18);
   seeks only move pos; a read of whole sectors at a sector boundary goes straight into the caller's buffer.
   kind 4: a file of the SD card opened write only (the saves): writes gathered in the window and given to FatFs
   WIN at a time (kg_sd.c writes the runs by CMD25), flushed before a seek and at close. ft2-clone does not check
   fclose, and the sample saver not even fwrite: if any write of the file failed, close sets kg_wfail_pending and
   the next frame shows a message (kg_wfail_poll), unless ft2-clone shows its own first (okBox clears the flag,
   prep): one message either way. */
#define WIN 32768
static struct { int kind; const ftab_t *f; uint32_t pos; int h; char *win; uint32_t wstart, wlen; int werr; } fds[NFD];
int16_t okBox(int16_t type, const char *headline, const char *text, void (*cb)(void));   /* ft2_sysreqs.c */
int kg_wfail_pending;
void kg_wfail_poll(void)   /* the frame hook */
{
    if (!kg_wfail_pending) return;
    kg_wfail_pending = 0;
    okBox(0, "System message", "Error writing the file to the SD card: the file is incomplete!", NULL);
}

/* the sims (ISS, tb_rtl) put "KGFT" after the 64 entries of the table; on the board the SDRAM there is what
   it was: no files, the input of the board (kg_board.c) */
int kg_bench(void) { return !memcmp((const char *)(FTAB + 64), "KGFT", 4); }

static const ftab_t *lookup(const char *path)
{
    if (!kg_bench()) return 0;
    const char *b = strrchr(path, '/');
    b = b ? b + 1 : path;
    for (int i = 0; i < 64 && FTAB[i].name[0]; i++)
        if (!strcasecmp(FTAB[i].name, b)) return &FTAB[i];
    return 0;
}

static int fail(int e) { errno = e; return -1; }
#define FD(fd) ((fd) >= 3 && (fd) < 3 + NFD && fds[(fd) - 3].kind ? &fds[(fd) - 3] : 0)

int _open(const char *path, int flags, int mode)
{
    (void)mode;
    int i = 0;
    while (i < NFD && fds[i].kind) i++;
    if (i == NFD) return fail(EMFILE);
    int acc = flags & O_ACCMODE;
    if (kg_fs_on()) {
        int h = kg_fs_open(path, acc != O_WRONLY, acc != O_RDONLY, !!(flags & O_CREAT), !!(flags & O_TRUNC),
                           !!(flags & O_EXCL), !!(flags & O_APPEND));
        if (h >= 0) {
            fds[i].kind = 2; fds[i].h = h;
            if (acc == O_RDONLY && (fds[i].win = malloc(WIN))) { fds[i].kind = 3; fds[i].pos = 0; fds[i].wlen = 0; }
            else if (acc == O_WRONLY && !(flags & O_APPEND) && (fds[i].win = malloc(WIN))) { fds[i].kind = 4; fds[i].wlen = 0; }
            fds[i].werr = 0;
            if (fds[i].kind == 3) kg_busy_open(i + 1, path, 0, (uint32_t)kg_fs_size(h));
            if (fds[i].kind == 4) { fds[i].pos = 0; kg_busy_open(i + 1, path, 1, 0); }
            return i + 3;
        }
        if (h != -ENOENT || acc != O_RDONLY) return fail(-h);
    }
    if (acc != O_RDONLY) return fail(EROFS);
    const ftab_t *f = lookup(path);
    if (!f) return fail(ENOENT);
    fds[i].kind = 1; fds[i].f = f; fds[i].pos = 0;
    return i + 3;
}
static int wflush(typeof(&fds[0]) d)   /* kind 4: the window to FatFs; 0 or -errno */
{
    if (d->kind != 4 || !d->wlen) return 0;
    int r = kg_fs_write(d->h, d->win, (int)d->wlen);
    int e = r < 0 ? r : r != (int)d->wlen ? -ENOSPC : 0;
    d->wlen = 0;
    if (e) d->werr = 1;
    return e;
}
int _close(int fd)
{
    if (fd < 3) return 0;
    typeof(&fds[0]) d = FD(fd);
    if (!d) return fail(EBADF);
    int e = wflush(d);
    int r = d->kind >= 2 ? kg_fs_close(d->h) : 0;
    if (!r) r = e;
    if (d->kind == 4 && (r || d->werr)) kg_wfail_pending = 1;
    kg_busy_close((int)(d - fds) + 1);
    if (d->kind >= 3) free(d->win);
    d->kind = 0;
    return r < 0 ? fail(-r) : 0;
}
int _write(int fd, const char *buf, int len)
{
    if (fd == 1 || fd == 2) { for (int i = 0; i < len; i++) MMIO_UART = (uint8_t)buf[i]; return len; }
    typeof(&fds[0]) d = FD(fd);
    if (!d) return fail(EBADF);
    if (d->kind == 4) {
        int done = 0;
        while (len > 0) {
            if (!d->wlen && len >= WIN) {             /* big: straight to FatFs, WIN at a time (the progress) */
                int r = kg_fs_write(d->h, buf, WIN);
                if (r < 0 || r != WIN) { d->werr = 1; return done ? done : fail(r < 0 ? -r : ENOSPC); }
                buf += r; len -= r; done += r; d->pos += (uint32_t)r;
                kg_busy_step((int)(d - fds) + 1, d->pos);
                continue;
            }
            uint32_t n = WIN - d->wlen;
            if (n > (uint32_t)len) n = (uint32_t)len;
            memcpy(d->win + d->wlen, buf, n);
            d->wlen += n; buf += n; len -= (int)n; done += (int)n; d->pos += n;
            if (d->wlen == WIN) { int e = wflush(d); if (e) return fail(-e); kg_busy_step((int)(d - fds) + 1, d->pos); }
        }
        return done;
    }
    if (d->kind != 2) return fail(EBADF);
    int r = kg_fs_write(d->h, buf, len);
    if (r < 0 || r != len) d->werr = 1;
    return r < 0 ? fail(-r) : r;
}
int _read(int fd, char *buf, int len)
{
    typeof(&fds[0]) d = FD(fd);
    if (!d) return fail(EBADF);
    if (d->kind == 2) { int r = kg_fs_read(d->h, buf, len); return r < 0 ? fail(-r) : r; }
    if (d->kind == 4) return fail(EBADF);
    if (d->kind == 3) {
        int done = 0;
        while (len > 0) {
            if (d->pos >= d->wstart && d->pos < d->wstart + d->wlen) {
                uint32_t n = d->wstart + d->wlen - d->pos;
                if (n > (uint32_t)len) n = (uint32_t)len;
                memcpy(buf, d->win + (d->pos - d->wstart), n);
                buf += n; len -= (int)n; done += (int)n; d->pos += n;
                continue;
            }
            kg_busy_step((int)(d - fds) + 1, d->pos);
            int direct = !(d->pos & 511) && len >= 4096;
            uint32_t at = direct ? d->pos : d->pos & ~511u;
            if (kg_fs_lseek(d->h, (int32_t)at, SEEK_SET) < 0) return done ? done : fail(EIO);
            if (direct) {
                int want = len & ~511;
                if (want > 65536) want = 65536;            /* the progress between the pieces */
                int r = kg_fs_read(d->h, buf, want);
                if (r < 0) return done ? done : fail(-r);
                buf += r; len -= r; done += r; d->pos += (uint32_t)r;
                if (r < want) break;                 /* the end of the file */
                continue;
            }
            int r = kg_fs_read(d->h, d->win, WIN);
            if (r < 0) { d->wlen = 0; return done ? done : fail(-r); }
            d->wstart = at; d->wlen = (uint32_t)r;
            if (d->pos >= at + (uint32_t)r) break;   /* at or past the end */
        }
        return done;
    }
    const ftab_t *f = d->f;
    uint32_t pos = d->pos;
    if (pos >= f->size) return 0;
    if ((uint32_t)len > f->size - pos) len = (int)(f->size - pos);
    memcpy(buf, (const char *)(uintptr_t)f->addr + pos, len);
    d->pos = pos + len;
    return len;
}
int _lseek(int fd, int off, int whence)
{
    typeof(&fds[0]) d = FD(fd);
    if (!d) return fail(EBADF);
    if (d->kind == 4 && whence == SEEK_CUR && off == 0) {   /* ftell: no flush */
        int32_t r = kg_fs_lseek(d->h, 0, SEEK_CUR);
        return r < 0 ? fail(-r) : r + (int32_t)d->wlen;
    }
    if (d->kind == 4) { int e = wflush(d); if (e) return fail(-e); }
    if (d->kind == 2 || d->kind == 4) { int32_t r = kg_fs_lseek(d->h, off, whence); return r < 0 ? fail(-r) : r; }
    if (d->kind == 3) {
        int32_t p = whence == SEEK_SET ? off : whence == SEEK_CUR ? (int32_t)d->pos + off : kg_fs_size(d->h) + off;
        if (p < 0) return fail(EINVAL);
        d->pos = (uint32_t)p;
        return p;
    }
    int32_t p = whence == SEEK_SET ? off : whence == SEEK_CUR ? (int32_t)d->pos + off : (int32_t)d->f->size + off;
    if (p < 0) return fail(EINVAL);
    d->pos = (uint32_t)p;
    return p;
}
int _fstat(int fd, struct stat *st)
{
    memset(st, 0, sizeof *st);
    if (fd < 3) { st->st_mode = S_IFCHR; return 0; }
    typeof(&fds[0]) d = FD(fd);
    if (!d) return fail(EBADF);
    st->st_mode = S_IFREG | 0644;
    wflush(d);
    st->st_size = d->kind >= 2 ? kg_fs_size(d->h) : (off_t)d->f->size;
    return 0;
}
int _stat(const char *path, struct stat *st)
{
    memset(st, 0, sizeof *st);
    if (kg_fs_on()) {
        uint32_t size; int isdir;
        int r = kg_fs_stat(path, &size, &isdir);
        if (!r) { st->st_mode = isdir ? S_IFDIR | 0755 : S_IFREG | 0644; st->st_size = size; return 0; }
        if (r != -ENOENT) return fail(-r);
    }
    if (!strcmp(path, "/") || !strcmp(path, ".")) { st->st_mode = S_IFDIR | 0555; return 0; }
    const ftab_t *f = lookup(path);
    if (!f) return fail(ENOENT);
    st->st_mode = S_IFREG | 0444; st->st_size = f->size;
    return 0;
}
int stat(const char *path, struct stat *st) { return _stat(path, st); }
int lstat(const char *path, struct stat *st) { return _stat(path, st); }
int _isatty(int fd) { return fd < 3; }
int _getpid(void) { return 1; }
int _kill(int pid, int sig) { (void)pid; (void)sig; errno = EINVAL; return -1; }
void _exit(int code) { kg_exit(code); for (;;) ; }
int _gettimeofday(struct timeval *tv, void *tz)
{
    (void)tz;
    uint64_t us = kg_time_us();
    tv->tv_sec = (time_t)(us / 1000000u); tv->tv_usec = (suseconds_t)(us % 1000000u);
    return 0;
}
clock_t _times(struct tms *t) { memset(t, 0, sizeof *t); return (clock_t)(kg_time_us() / 1000u); }
static int fsr(int r) { return r < 0 ? fail(-r) : 0; }
int _unlink(const char *p) { return kg_fs_on() ? fsr(kg_fs_unlink(p)) : fail(EROFS); }
int _link(const char *a, const char *b) { (void)a; (void)b; return fail(EROFS); }
int _rename(const char *a, const char *b) { return kg_fs_on() ? fsr(kg_fs_rename(a, b)) : fail(EROFS); }
/* newlib rename() = _link + _unlink (no _link here: Disk Op Rename failed): FatFs f_rename itself; an existing
   target is refused (EEXIST), as ft2-clone expects ("Access denied, or file already exists") */
int rename(const char *a, const char *b) { return _rename(a, b); }
int mkdir(const char *p, mode_t m) { (void)m; return kg_fs_on() ? fsr(kg_fs_mkdir(p)) : fail(EROFS); }
int rmdir(const char *p) { return kg_fs_on() ? fsr(kg_fs_unlink(p)) : fail(EROFS); }
int chdir(const char *p) { return kg_fs_on() ? fsr(kg_fs_chdir(p)) : 0; }   /* the bench: one flat directory */
char *getcwd(char *buf, size_t n)
{
    if (!buf || n < 2) { errno = ERANGE; return 0; }
    if (kg_fs_on()) { int r = kg_fs_getcwd(buf, (int)n); if (r < 0) { errno = r == -EIO ? EIO : ERANGE; return 0; } return buf; }
    strcpy(buf, "/");
    return buf;
}
int access(const char *p, int m) { (void)m; struct stat st; return _stat(p, &st); }
char *realpath(const char *p, char *r) { static char b[256]; if (!r) r = b; strncpy(r, p, 255); r[255] = 0; return r; }
ssize_t readlink(const char *p, char *b, size_t n) { (void)p; (void)b; (void)n; errno = EINVAL; return -1; }
int fsync(int fd) { (void)fd; return 0; }

/* directories (Disk Op): the SD card (one listing at a time), else the file table as one flat directory */
struct kg_dir { int fs, i; struct dirent e; };
DIR *opendir(const char *path)
{
    static struct kg_dir d;
    d.i = 0;
    d.fs = kg_fs_opendir(path) == 0;
    if (!d.fs && !kg_bench()) { errno = ENOENT; return 0; }
    return &d;
}
struct dirent *readdir(DIR *d)
{
    if (d->fs) {
        int isdir;
        if (!kg_fs_readdir(d->e.d_name, sizeof d->e.d_name, &isdir)) return 0;
        d->e.d_type = isdir ? DT_DIR : DT_REG;
        return &d->e;
    }
    if (!kg_bench() || d->i >= 64 || !FTAB[d->i].name[0]) return 0;
    strcpy(d->e.d_name, FTAB[d->i].name); d->e.d_type = DT_REG; d->i++;
    return &d->e;
}
int closedir(DIR *d) { if (d->fs) kg_fs_closedir(); return 0; }

#include <signal.h>
int sigaction(int s, const struct sigaction *a, struct sigaction *o) { (void)s; (void)a; (void)o; return 0; }

/* iconv: ft2-clone (as on Linux) keeps file names in UTF-8 and shows / types them in CP850: the two directions
   it asks for, by the tables of FatFs (ffunicode.c); the card's names come from FatFs in UTF-8 (FF_LFN_UNICODE 2).
   UTF-8 -> CP850 gives '?' for what CP850 has not, as glibc //TRANSLIT does for ft2-clone on Linux (Cyrillic
   names: dropped they showed as ".xm", or were hidden as dot files). Ф2: before, identity + CP850 names in FatFs showed é as
   a blank in Disk Op and Rename wrote the blank back. */
#include <iconv.h>
uint16_t ff_oem2uni(uint16_t oem, uint16_t cp);           /* fatfs/ffunicode.c (ff.h: its DIR clashes) */
uint16_t ff_uni2oem(uint32_t uni, uint16_t cp);
iconv_t iconv_open(const char *to, const char *from)
{
    (void)from;
    return (iconv_t)(uintptr_t)((to[0] == 'U' || to[0] == 'u') ? 1 : 2);   /* 1: CP850 -> UTF-8, 2: UTF-8 -> CP850 */
}
int iconv_close(iconv_t cd) { (void)cd; return 0; }
size_t iconv(iconv_t cd, char **in, size_t *inleft, char **out, size_t *outleft)
{
    if (!in || !*in) return 0;
    const unsigned char *s = (const unsigned char *)*in;
    size_t left = *inleft;
    while (left)
    {
        unsigned char o[4]; size_t no = 0, ni = 1;
        if ((uintptr_t)cd == 1)
        {
            unsigned u = s[0] < 0x80 ? s[0] : ff_oem2uni(s[0], 850);
            if (u < 0x80) o[no++] = (unsigned char)u;
            else if (u < 0x800) { o[no++] = (unsigned char)(0xC0 | u >> 6); o[no++] = (unsigned char)(0x80 | (u & 0x3F)); }
            else { o[no++] = (unsigned char)(0xE0 | u >> 12); o[no++] = (unsigned char)(0x80 | ((u >> 6) & 0x3F)); o[no++] = (unsigned char)(0x80 | (u & 0x3F)); }
        }
        else
        {
            unsigned u = s[0];
            if (u >= 0xF0 && left >= 4) { u = (u & 7) << 18 | (s[1] & 0x3Fu) << 12 | (s[2] & 0x3Fu) << 6 | (s[3] & 0x3Fu); ni = 4; }
            else if (u >= 0xE0 && left >= 3) { u = (u & 15) << 12 | (s[1] & 0x3Fu) << 6 | (s[2] & 0x3Fu); ni = 3; }
            else if (u >= 0xC0 && left >= 2) { u = (u & 31) << 6 | (s[1] & 0x3Fu); ni = 2; }
            else if (u >= 0x80) u = '?';                 /* a stray byte */
            if (u < 0x80) o[no++] = (unsigned char)u;
            else { unsigned c = ff_uni2oem(u, 850); o[no++] = c ? (unsigned char)c : '?'; }
        }
        if (no > *outleft) { errno = E2BIG; break; }
        memcpy(*out, o, no); *out += no; *outleft -= no;
        s += ni; left -= ni;
    }
    *in = (char *)s; *inleft = left;
    return left ? (size_t)-1 : 0;
}
