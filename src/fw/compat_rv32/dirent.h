/* newlib has no dirent: Disk Op lists directories through this (kg_fs.c; Ф0: an empty directory). */
#pragma once
#include <sys/types.h>
#define DT_UNKNOWN 0
#define DT_DIR 4
#define DT_REG 8
#define DT_LNK 10
struct dirent { unsigned char d_type; char d_name[256]; };
typedef struct kg_dir DIR;
DIR *opendir(const char *path);
struct dirent *readdir(DIR *d);
int closedir(DIR *d);
