/* Ф1: the FAT volume of the SD2 card for syscalls.c (kg_fs.c). Errors as -errno. */
#pragma once
#include <stdint.h>
#define KG_FS_NF 8                            /* files open at once */
int kg_fs_on(void);                            /* mounted (tries once) */
int kg_fs_open(const char *path, int rd, int wr, int creat, int trunc, int excl, int append);  /* a handle */
int kg_fs_close(int h);
int kg_fs_read(int h, void *buf, int len);
int kg_fs_write(int h, const void *buf, int len);
int32_t kg_fs_lseek(int h, int32_t off, int whence);
int32_t kg_fs_size(int h);
int kg_fs_stat(const char *path, uint32_t *size, int *isdir);
int kg_fs_opendir(const char *path);           /* one listing at a time */
int kg_fs_readdir(char *name, int n, int *isdir);  /* 1 an item, 0 the end */
void kg_fs_closedir(void);
int kg_fs_chdir(const char *path);
int kg_fs_getcwd(char *buf, int n);
int kg_fs_unlink(const char *path);
int kg_fs_rename(const char *a, const char *b);
int kg_fs_mkdir(const char *path);
