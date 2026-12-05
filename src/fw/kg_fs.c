/* Ф1: the FAT volume of the SD2 card (FatFs, kg_diskio.c) for the system calls of syscalls.c. A separate file:
   the DIR of FatFs and the DIR of compat_rv32/dirent.h are different types. Mounted on the first use; a failed
   mount is retried by the next opendir (Disk Op: a card put in later). Errors as -errno. */
#include <errno.h>
#include <string.h>
#include <stdint.h>
#include "ff.h"
#include "kg_fs.h"
#include "kg_sd.h"

static FATFS fatfs;
static int mounted;                       /* 1 mounted, -1 failed, 0 not tried */
static FIL fil[KG_FS_NF];
static uint8_t fil_used[KG_FS_NF];
static DIR dir;                           /* one directory listing at a time (Disk Op) */
static int dir_dotdot;                    /* ".." still to give (a subdirectory: FatFs filters the dot entries) */
/* the last item of readdir: Disk Op stats each item right after it, and f_stat would scan the directory from its
   start each time (quadratic in the items); cleared by opendir, chdir and the changes */
static struct { int on, isdir; uint32_t size; char name[FF_MAX_LFN + 1]; } last;
static void forget(void) { last.on = 0; }

static int err(FRESULT r)
{
    switch (r) {
    case FR_OK: return 0;
    case FR_NO_FILE: case FR_NO_PATH: case FR_INVALID_NAME: return -ENOENT;
    case FR_DENIED: return -EACCES;
    case FR_EXIST: return -EEXIST;
    case FR_WRITE_PROTECTED: return -EROFS;
    case FR_TOO_MANY_OPEN_FILES: return -EMFILE;
    case FR_INVALID_OBJECT: return -EBADF;
    case FR_NOT_ENOUGH_CORE: return -ENOMEM;
    default: return -EIO;
    }
}

/* Ф2: a write the card did not take (kg_sd.c stops the writes then) leaves FatFs with sectors changed in memory
   only (its window, a directory entry of the file being saved): every later operation would try to write them
   first and fail, and the listing would show what is not on the card. So at the first sign the state is thrown
   away and the volume mounted again from the card, read only; the open files and the listing become invalid
   (their calls fail cleanly). */
static int ro_mounted;
static void wp_check(void)
{
    if (mounted > 0 && sd_wp() && !ro_mounted) {
        ro_mounted = 1;
        forget();
        dir_dotdot = 0;
        static char cwd[FF_MAX_LFN * 3 + 2];
        if (f_getcwd(cwd, sizeof cwd) != FR_OK) cwd[0] = 0;
        mounted = f_mount(&fatfs, "", 1) == FR_OK ? 1 : -1;   /* the current directory: the root again */
        if (mounted > 0 && cwd[0]) f_chdir(cwd);
    }
}

int kg_fs_on(void)
{
    if (!mounted) mounted = f_mount(&fatfs, "", 1) == FR_OK ? 1 : -1;
    wp_check();
    return mounted > 0;
}

int kg_fs_open(const char *path, int rd, int wr, int creat, int trunc, int excl, int append)
{
    if (!kg_fs_on()) return -ENOENT;
    if (wr) forget();
    int h = 0;
    while (h < KG_FS_NF && fil_used[h]) h++;
    if (h == KG_FS_NF) return -EMFILE;
    BYTE m = (rd ? FA_READ : 0) | (wr ? FA_WRITE : 0);
    if (creat) m |= excl ? FA_CREATE_NEW : trunc ? FA_CREATE_ALWAYS : FA_OPEN_ALWAYS;
    else if (trunc) m |= FA_CREATE_ALWAYS;
    if (append) m |= FA_OPEN_APPEND;
    FRESULT r = f_open(&fil[h], path, m);
    if (r != FR_OK) return err(r);
    fil_used[h] = 1;
    return h;
}

static FIL *fh(int h) { return h >= 0 && h < KG_FS_NF && fil_used[h] ? &fil[h] : 0; }

int kg_fs_close(int h)
{
    wp_check();
    FIL *f = fh(h);
    if (!f) return -EBADF;
    fil_used[h] = 0;
    return err(f_close(f));
}

int kg_fs_read(int h, void *buf, int len)
{
    wp_check();
    FIL *f = fh(h); UINT n = 0;
    if (!f) return -EBADF;
    FRESULT r = f_read(f, buf, (UINT)len, &n);
    return r == FR_OK ? (int)n : err(r);
}

int kg_fs_write(int h, const void *buf, int len)
{
    wp_check();
    FIL *f = fh(h); UINT n = 0;
    if (!f) return -EBADF;
    FRESULT r = f_write(f, buf, (UINT)len, &n);
    return r == FR_OK ? (int)n : err(r);
}

int32_t kg_fs_lseek(int h, int32_t off, int whence)
{
    wp_check();
    FIL *f = fh(h);
    if (!f) return -EBADF;
    int64_t p = whence == 0 ? off : whence == 1 ? (int64_t)f_tell(f) + off : (int64_t)f_size(f) + off;
    if (p < 0 || p > INT32_MAX) return -EINVAL;
    FRESULT r = f_lseek(f, (FSIZE_t)p);
    return r == FR_OK ? (int32_t)p : err(r);
}

int32_t kg_fs_size(int h)
{
    FIL *f = fh(h);
    return f ? (int32_t)f_size(f) : -EBADF;
}

/* "/", ".", ".." and the like are no items for f_stat: a directory if it opens */
int kg_fs_stat(const char *path, uint32_t *size, int *isdir)
{
    if (!kg_fs_on()) return -ENOENT;
    if (last.on && !strcmp(path, last.name)) { *isdir = last.isdir; *size = last.size; return 0; }
    FILINFO fno;
    FRESULT r = f_stat(path, &fno);
    if (r == FR_OK) {
        *isdir = (fno.fattrib & AM_DIR) != 0;
        *size = (uint32_t)fno.fsize;
        return 0;
    }
    if (r == FR_INVALID_NAME || r == FR_NO_FILE) {
        DIR d;
        if (f_opendir(&d, path) == FR_OK) { f_closedir(&d); *isdir = 1; *size = 0; return 0; }
    }
    return err(r);
}

int kg_fs_opendir(const char *path)
{
    if (mounted < 0) mounted = 0;          /* a card put in since the last try */
    if (!kg_fs_on()) return -ENOENT;
    forget();
    FRESULT r = f_opendir(&dir, path);
    if (r != FR_OK) return err(r);
    char cwd[8];
    dir_dotdot = 0;
    if (!strcmp(path, ".")) {
        FRESULT c = f_getcwd(cwd, sizeof cwd);
        dir_dotdot = !(c == FR_OK && !strcmp(cwd, "/"));   /* a long path does not fit: not the root */
    } else
        dir_dotdot = strcmp(path, "/") != 0 && strcmp(path, "") != 0;
    return 0;
}

/* the next item: 1 (name, isdir), 0 at the end */
int kg_fs_readdir(char *name, int n, int *isdir)
{
    if (dir_dotdot) { dir_dotdot = 0; strncpy(name, "..", n); *isdir = 1; return 1; }
    for (;;) {
        FILINFO fno;
        if (f_readdir(&dir, &fno) != FR_OK || !fno.fname[0]) return 0;
        if (fno.fattrib & (AM_HID | AM_SYS)) continue;
        strncpy(name, fno.fname, n - 1); name[n - 1] = 0;
        *isdir = (fno.fattrib & AM_DIR) != 0;
        last.on = 1; last.isdir = *isdir; last.size = (uint32_t)fno.fsize; strcpy(last.name, fno.fname);
        return 1;
    }
}

void kg_fs_closedir(void) { f_closedir(&dir); }

int kg_fs_chdir(const char *path) { forget(); return kg_fs_on() ? err(f_chdir(path)) : -ENOENT; }
int kg_fs_getcwd(char *buf, int n) { return kg_fs_on() ? err(f_getcwd(buf, (UINT)n)) : -ENOENT; }
int kg_fs_unlink(const char *path) { forget(); return kg_fs_on() ? err(f_unlink(path)) : -ENOENT; }
int kg_fs_rename(const char *a, const char *b) { forget(); return kg_fs_on() ? err(f_rename(a, b)) : -ENOENT; }
int kg_fs_mkdir(const char *path) { forget(); return kg_fs_on() ? err(f_mkdir(path)) : -ENOENT; }
