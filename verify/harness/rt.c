#include "rt.h"
#include <stdarg.h>
int sys_call(int n, int a, int b, int c, int d, int e, int f) {
  int r;
  __asm__ volatile("push %%ebp\n\tmov %7,%%ebp\n\tint $0x80\n\tpop %%ebp"
    : "=a"(r) : "a"(n), "b"(a), "c"(b), "d"(c), "S"(d), "D"(e), "m"(f) : "memory");
  return r;
}
void *memcpy(void *d, const void *s, size_t n){u8*D=d;const u8*S=s;while(n--)*D++=*S++;return d;}
void *memmove(void *d, const void *s, size_t n){u8*D=d;const u8*S=s;if(D<S){while(n--)*D++=*S++;}else{D+=n;S+=n;while(n--)*--D=*--S;}return d;}
void *memset(void *d, int c, size_t n){u8*D=d;while(n--)*D++=(u8)c;return d;}
int memcmp(const void *a, const void *b, size_t n){const u8*A=a,*B=b;for(;n;n--,A++,B++)if(*A!=*B)return *A-*B;return 0;}
size_t strlen(const char *s){size_t n=0;while(s[n])n++;return n;}
int strcmp(const char *a, const char *b){while(*a&&*a==*b){a++;b++;}return (u8)*a-(u8)*b;}
static int lc(int c){return (c>='A'&&c<='Z')?c+32:c;}
int stricmp_(const char *a, const char *b){while(*a&&lc(*a)==lc(*b)){a++;b++;}return lc((u8)*a)-lc((u8)*b);}
char *strcpy(char *d, const char *s){char*r=d;while((*d++=*s++));return r;}
char *strcat(char *d, const char *s){strcpy(d+strlen(d),s);return d;}
int atoi_(const char *s){int n=0,neg=0;if(*s=='-'){neg=1;s++;}while(*s>='0'&&*s<='9')n=n*10+*s++-'0';return neg?-n:n;}
int rt_open(const char *p, int f, int m){return sys_call(SYS_open,(int)p,f,m,0,0,0);}
int rt_read(int fd, void *b, int n){return sys_call(SYS_read,fd,(int)b,n,0,0,0);}
int rt_write(int fd, const void *b, int n){return sys_call(SYS_write,fd,(int)b,n,0,0,0);}
int rt_close(int fd){return sys_call(SYS_close,fd,0,0,0,0,0);}
int rt_lseek(int fd, int o, int w){return sys_call(SYS_lseek,fd,o,w,0,0,0);}
void rt_exit(int c){for(;;)sys_call(SYS_exit,c,0,0,0,0,0);}
void *rt_mmap(void *a, size_t l, int p, int f, int fd, int off){return (void*)sys_call(SYS_mmap2,(int)a,l,p,f,fd,off);}
/* Simple arena allocator: 16-byte header with size. Memory is zero-filled (deterministic). */
static u8 *arena, *arena_end, *arena_cur;
void *xmalloc(size_t n){
  u8 *p;
  if(!arena){arena=rt_mmap((void*)0x40000000,0x20000000,3,0x22|0x10,-1,0);if((u32)arena>0xfffff000)die("arena mmap failed");arena_cur=arena;arena_end=arena+0x20000000;}
  n=(n+15)&~15u;
  if(arena_cur+n+16>arena_end)die("out of memory");
  p=arena_cur;*(u32*)p=n;arena_cur+=n+16;return p+16;
}
size_t xmsize(void *p){return p?*(u32*)((u8*)p-16):0;}
void *xrealloc(void *p, size_t n){void*q;size_t o;if(!p)return xmalloc(n);o=xmsize(p);if(n<=o)return p;q=xmalloc(n);memcpy(q,p,o);return q;}
void xfree(void *p){(void)p;}
/* printf-style formatter, args given as an array of 32-bit words (cdecl varargs). */
int vfmt(char *out, int max, const char *f, u32 *args){
  int n=0;
#define PUT(c) do{if(n<max-1)out[n]=(c);n++;}while(0)
  while(*f){
    char tmp[40];int len,i,left=0,zero=0,width=0,prec=-1,lng=0;const char*s;
    if(*f!='%'){PUT(*f++);continue;}
    f++;
    while(*f=='-'||*f=='0'||*f=='+'||*f==' '||*f=='#'){if(*f=='-')left=1;if(*f=='0')zero=1;f++;}
    while(*f>='0'&&*f<='9')width=width*10+*f++-'0';
    if(*f=='.'){f++;prec=0;while(*f>='0'&&*f<='9')prec=prec*10+*f++-'0';}
    while(*f=='l'||*f=='h')f++,lng=1;
    (void)lng;
    switch(*f){
      case 'd':case 'i':case 'u':case 'x':case 'X':{
        u32 v=*args++;int neg=0,base=(*f=='x'||*f=='X')?16:10;const char*dg=*f=='X'?"0123456789ABCDEF":"0123456789abcdef";
        if((*f=='d'||*f=='i')&&(s32)v<0){neg=1;v=-(s32)v;}
        len=0;do{tmp[len++]=dg[v%base];v/=base;}while(v);
        while(prec>len&&len<38)tmp[len++]='0';
        if(neg)tmp[len++]='-';
        if(!left&&zero&&prec<0){if(neg)len--; while(len<width-(neg?1:0))tmp[len++]='0'; if(neg)tmp[len++]='-';}
        if(!left)for(i=len;i<width;i++)PUT(' ');
        for(i=len-1;i>=0;i--)PUT(tmp[i]);
        if(left)for(i=len;i<width;i++)PUT(' ');
        break;}
      case 'c':PUT((char)*args++);break;
      case 's':s=(const char*)*args++;if(!s)s="(null)";len=strlen(s);if(prec>=0&&len>prec)len=prec;
        if(!left)for(i=len;i<width;i++)PUT(' ');for(i=0;i<len;i++)PUT(s[i]);if(left)for(i=len;i<width;i++)PUT(' ');break;
      case '%':PUT('%');break;
      default:PUT('%');PUT(*f);break;
    }
    f++;
  }
  if(max>0)out[n<max?n:max-1]=0;
  return n;
#undef PUT
}
void eprintf(const char *fmt, ...){char b[1024];va_list ap;int n;va_start(ap,fmt);n=vfmt(b,sizeof b,fmt,(u32*)ap);va_end(ap);rt_write(2,b,n<1023?n:1023);}
void die(const char *fmt, ...){char b[1024];va_list ap;int n;va_start(ap,fmt);n=vfmt(b,sizeof b,fmt,(u32*)ap);va_end(ap);rt_write(2,"FATAL: ",7);rt_write(2,b,n<1023?n:1023);rt_write(2,"\n",1);rt_exit(99);}
int read_file(const char *path, u8 **data, int *len){
  int fd=rt_open(path,0,0),n,cap=65536,got=0;u8*b;
  if(fd<0)return -1;
  b=xmalloc(cap);
  for(;;){if(got==cap){b=xrealloc(b,cap*2);cap*=2;}n=rt_read(fd,b+got,cap-got);if(n<=0)break;got+=n;}
  rt_close(fd);*data=b;*len=got;return 0;
}
