/* No fts on newlib: the recursive delete of Disk Op fails cleanly (fts_open returns NULL). */
#pragma once
#include <sys/types.h>
#include <sys/stat.h>
typedef struct _ftsent { unsigned short fts_info; char *fts_path, *fts_accpath; } FTSENT;
typedef struct { int dummy; } FTS;
#define FTS_NOCHDIR 0x4
#define FTS_PHYSICAL 0x10
#define FTS_XDEV 0x40
#define FTS_D 1
#define FTS_DC 2
#define FTS_DP 6
#define FTS_F 8
#define FTS_SL 12
#define FTS_SLNONE 13
#define FTS_DEFAULT 3
#define FTS_NS 10
#define FTS_NSOK 11
#define FTS_DNR 4
#define FTS_DOT 5
#define FTS_ERR 7
static inline FTS *fts_open(char * const *p, int o, int (*c)(const FTSENT **, const FTSENT **)) { (void)p; (void)o; (void)c; return 0; }
static inline FTSENT *fts_read(FTS *f) { (void)f; return 0; }
static inline int fts_close(FTS *f) { (void)f; return 0; }
