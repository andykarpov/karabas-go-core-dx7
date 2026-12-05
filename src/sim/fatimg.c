/* Host tool for the SD tests (test_sdwrite.sh): files into and out of a FAT / exFAT image through FatFs of the
   firmware (src/fw/fatfs), for exFAT, which mtools cannot do. The image file is the drive.
   fatimg img put <local> <path> | get <path> <local> | mkdir <path> | ls <dir> (names, UTF-8; a directory with /) */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ff.h"
#include "diskio.h"

static FILE *img;
DSTATUS disk_status(BYTE p) { (void)p; return 0; }
DSTATUS disk_initialize(BYTE p) { (void)p; return 0; }
DRESULT disk_read(BYTE p, BYTE *b, LBA_t s, UINT n) {
    (void)p; fseek(img, (long)s * 512, SEEK_SET); return fread(b, 512, n, img) == n ? RES_OK : RES_ERROR; }
DRESULT disk_write(BYTE p, const BYTE *b, LBA_t s, UINT n) {
    (void)p; fseek(img, (long)s * 512, SEEK_SET); return fwrite(b, 512, n, img) == n ? RES_OK : RES_ERROR; }
DRESULT disk_ioctl(BYTE p, BYTE c, void *b) { (void)p; (void)b; return c == CTRL_SYNC ? RES_OK : RES_PARERR; }

static int die(const char *what, int r) { fprintf(stderr, "fatimg: %s: FatFs error %d\n", what, r); return 1; }

int main(int argc, char **argv)
{
    if (argc < 4) { fprintf(stderr, "usage: fatimg img put|get|mkdir ...\n"); return 2; }
    img = fopen(argv[1], "r+b");
    if (!img) { perror(argv[1]); return 1; }
    FATFS fs; FIL f; FRESULT r; UINT n;
    static BYTE buf[65536];
    if ((r = f_mount(&fs, "", 1))) return die("mount", r);
    if (!strcmp(argv[2], "mkdir")) { if ((r = f_mkdir(argv[3]))) return die(argv[3], r); }
    else if (!strcmp(argv[2], "ls")) {
        DIR d; FILINFO fi;
        if ((r = f_opendir(&d, argv[3]))) return die(argv[3], r);
        while (!(r = f_readdir(&d, &fi)) && fi.fname[0]) printf("%s%s\n", fi.fname, (fi.fattrib & AM_DIR) ? "/" : "");
        f_closedir(&d);
    }
    else if (!strcmp(argv[2], "put") && argc == 5) {
        FILE *in = fopen(argv[3], "rb");
        if (!in) { perror(argv[3]); return 1; }
        if ((r = f_open(&f, argv[4], FA_WRITE | FA_CREATE_ALWAYS))) return die(argv[4], r);
        size_t k;
        while ((k = fread(buf, 1, sizeof buf, in)) > 0)
            if ((r = f_write(&f, buf, (UINT)k, &n)) || n != k) return die("write", r);
        fclose(in);
        if ((r = f_close(&f))) return die("close", r);
    } else if (!strcmp(argv[2], "get") && argc == 5) {
        if ((r = f_open(&f, argv[3], FA_READ))) return die(argv[3], r);
        FILE *out = fopen(argv[4], "wb");
        if (!out) { perror(argv[4]); return 1; }
        while (!(r = f_read(&f, buf, sizeof buf, &n)) && n) fwrite(buf, 1, n, out);
        if (r) return die("read", r);
        fclose(out); f_close(&f);
    } else { fprintf(stderr, "fatimg: bad command\n"); return 2; }
    f_unmount("");
    fclose(img);
    return 0;
}
