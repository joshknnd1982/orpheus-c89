/* Minimal freestanding runtime for the 32-bit reference harness. */
#ifndef RT_H
#define RT_H
typedef unsigned int u32; typedef int s32; typedef unsigned short u16; typedef short s16; typedef unsigned char u8;
typedef unsigned int size_t;
#define NULL ((void*)0)
#define WINAPI __attribute__((stdcall))
int sys_call(int n, int a, int b, int c, int d, int e, int f);
#define SYS_exit 1
#define SYS_read 3
#define SYS_write 4
#define SYS_open 5
#define SYS_close 6
#define SYS_lseek 19
#define SYS_set_thread_area 243
#define SYS_mmap2 192
#define SYS_getdents64 220
#define SYS_stat64 195
void *memcpy(void *d, const void *s, size_t n);
void *memmove(void *d, const void *s, size_t n);
void *memset(void *d, int c, size_t n);
int memcmp(const void *a, const void *b, size_t n);
size_t strlen(const char *s);
int strcmp(const char *a, const char *b);
int stricmp_(const char *a, const char *b);
char *strcpy(char *d, const char *s);
char *strcat(char *d, const char *s);
void *xmalloc(size_t n);
void *xrealloc(void *p, size_t n);
size_t xmsize(void *p);
void xfree(void *p);
int vfmt(char *out, int max, const char *fmt, u32 *args);
void eprintf(const char *fmt, ...);
void die(const char *fmt, ...);
int rt_open(const char *path, int flags, int mode);
int rt_read(int fd, void *b, int n);
int rt_write(int fd, const void *b, int n);
int rt_close(int fd);
int rt_lseek(int fd, int off, int wh);
void rt_exit(int code) __attribute__((noreturn));
void *rt_mmap(void *addr, size_t len, int prot, int flags, int fd, int off);
int read_file(const char *path, u8 **data, int *len);
int atoi_(const char *s);
#endif
