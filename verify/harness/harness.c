/* Reference harness: loads the original 32-bit a3s.dll on Linux (no Wine),
 * provides the Win32 APIs it needs, and captures the PCM it hands to DolABF. */
#include "rt.h"
#include <stdarg.h>

static const char *g_root = "root"; /* maps C:\ */
static const char *g_dll = "root/orpheus/a3s.dll";
static int g_trace = 0;
static u32 g_lasterr = 0;
#define DLL_BASE 0x23200000u
#define FAKE_ABF 0x10000000u
#define FAKE_K32 0x7c800000u

/* ---------------- path translation ---------------- */
static void xlate(const char *win, char *out) {
  const char *p = win; char *o;
  if (p[0] && p[1] == ':') p += 2;
  strcpy(out, g_root);
  o = out + strlen(out);
  if (*p != '\\' && *p != '/') { strcpy(o, "/orpheus/"); o += strlen(o); }
  for (; *p; p++) { char c = *p; if (c == '\\') c = '/'; if (c >= 'A' && c <= 'Z') c += 32; *o++ = c; }
  *o = 0;
}

/* ---------------- handles ---------------- */
#define MAXH 64
static struct { int used, fd; u8 *map; int size; } H[MAXH];
static u32 newh(void){int i;for(i=1;i<MAXH;i++)if(!H[i].used){H[i].used=1;H[i].fd=-1;H[i].map=0;return 0x100+i;}die("handles");return 0;}
#define HIDX(h) ((h)-0x100)

/* ---------------- kernel32 ---------------- */
static WINAPI char *k_lstrcpynA(char *d, const char *s, int n){int i;if(n<=0)return d;for(i=0;i<n-1&&s[i];i++)d[i]=s[i];d[i]=0;return d;}
static WINAPI int k_lstrlenA(const char *s){return s?strlen(s):0;}
static WINAPI char *k_lstrcpyA(char *d, const char *s){return strcpy(d,s);}
static WINAPI char *k_lstrcatA(char *d, const char *s){return strcat(d,s);}
static WINAPI u32 k_LocalFree(u32 h){(void)h;return 0;}
static WINAPI u32 k_FormatMessageA(u32 a,u32 b,u32 c,u32 d,u32 e,u32 f,u32 g){(void)a;(void)b;(void)c;(void)d;(void)e;(void)f;(void)g;return 0;}
static WINAPI void k_Sleep(u32 ms){(void)ms;}
static WINAPI u32 k_CopyFileA(u32 a,u32 b,u32 c){(void)a;(void)b;(void)c;return 0;}
static WINAPI u32 k_CloseHandle(u32 h){if(h>=0x100&&h<0x100+MAXH&&H[HIDX(h)].used){if(H[HIDX(h)].fd>=0)rt_close(H[HIDX(h)].fd);H[HIDX(h)].used=0;}return 1;}
static WINAPI u32 k_CreateProcessA(u32 a,u32 b,u32 c,u32 d,u32 e,u32 f,u32 g,u32 h,u32 i,u32 j){(void)a;(void)b;(void)c;(void)d;(void)e;(void)f;(void)g;(void)h;(void)i;(void)j;return 0;}
static WINAPI void k_GetStartupInfoA(u8 *si){memset(si,0,0x44);*(u32*)si=0x44;}
static WINAPI u32 k_CreateFileA(const char *name,u32 acc,u32 sh,u32 sa,u32 disp,u32 fl,u32 tmpl){
  char p[512];int fd;u32 h;(void)sh;(void)sa;(void)fl;(void)tmpl;
  xlate(name,p);
  if(acc&0x40000000){fd=rt_open(p,0x41|(disp==2?0x200:0),0644);} else fd=rt_open(p,0,0);
  if(g_trace)eprintf("CreateFileA(%s) -> %s fd=%d\n",name,p,fd);
  if(fd<0){g_lasterr=2;return 0xffffffff;}
  h=newh();H[HIDX(h)].fd=fd;return h;
}
static WINAPI u32 k_ReadFile(u32 h,void *buf,u32 n,u32 *rd,u32 ov){int r;(void)ov;r=rt_read(H[HIDX(h)].fd,buf,n);if(r<0)r=0;if(rd)*rd=r;return 1;}
static WINAPI u32 k_WriteFile(u32 h,const void *buf,u32 n,u32 *wr,u32 ov){(void)ov;if(h==0x1001||h==0x1002)rt_write(2,buf,n);else if(h>=0x100&&h<0x100+MAXH)rt_write(H[HIDX(h)].fd,buf,n);if(wr)*wr=n;return 1;}
static WINAPI u32 k_GetFileSize(u32 h,u32 *hi){int fd=H[HIDX(h)].fd,cur=rt_lseek(fd,0,1),end=rt_lseek(fd,0,2);rt_lseek(fd,cur,0);if(hi)*hi=0;return end;}
static WINAPI u32 k_SetFilePointer(u32 h,s32 lo,s32 *hi,u32 m){(void)hi;if(h<0x100)return 0;return rt_lseek(H[HIDX(h)].fd,lo,m);}
static WINAPI u32 k_CreateFileMappingA(u32 hf,u32 sa,u32 prot,u32 hi,u32 lo,const char *nm){
  int fd=H[HIDX(hf)].fd,sz,got=0,r;u32 h;u8*m;(void)sa;(void)prot;(void)hi;(void)lo;(void)nm;
  sz=rt_lseek(fd,0,2);rt_lseek(fd,0,0);m=xmalloc(sz+16);
  while(got<sz&&(r=rt_read(fd,m+got,sz-got))>0)got+=r;
  h=newh();H[HIDX(h)].map=m;H[HIDX(h)].size=sz;return h;
}
static WINAPI void *k_MapViewOfFile(u32 hm,u32 a,u32 b,u32 off,u32 n){(void)a;(void)b;(void)n;return H[HIDX(hm)].map+off;}
static WINAPI u32 k_UnmapViewOfFile(void *p){(void)p;return 1;}
static WINAPI u32 k_GetFileAttributesA(const char *name){char p[512];u8 st[144];int r;xlate(name,p);r=sys_call(SYS_stat64,(int)p,(int)st,0,0,0,0);if(g_trace)eprintf("GetFileAttributesA(%s)=%d\n",name,r);if(r<0)return 0xffffffff;return ((*(u32*)(st+16))&0170000)==0040000?0x10:0x80;}

/* FindFirstFile: wildcard listing of a directory */
typedef struct { char names[256][64]; int n, pos; } FindCtx;
static FindCtx FC[8]; static int FCused[8];
static int wmatch(const char *pat, const char *s){
  if(!*pat)return !*s;
  if(*pat=='*'){for(;;){if(wmatch(pat+1,s))return 1;if(!*s)return 0;s++;}}
  if(!*s)return 0;
  if(*pat=='?'||((*pat|32)==(*s|32)))return wmatch(pat+1,s+1);
  return 0;
}
static void fill_fd(u8 *fd, const char *nm){memset(fd,0,320);*(u32*)fd=0x80;strcpy((char*)fd+44,nm);}
static WINAPI u32 k_FindFirstFileA(const char *pattern, u8 *fdata){
  char p[512],dir[512],*slash;int fd,i,n,k;u8 buf[4096];
  xlate(pattern,p);slash=0;for(i=0;p[i];i++)if(p[i]=='/')slash=p+i;
  memcpy(dir,p,slash-p);dir[slash-p]=0;
  for(k=0;k<8&&FCused[k];k++);if(k==8)die("find ctx");
  FC[k].n=0;FC[k].pos=0;
  fd=rt_open(dir,0x10000,0);
  if(g_trace)eprintf("FindFirstFileA(%s) dir=%s fd=%d\n",pattern,dir,fd);
  if(fd<0){g_lasterr=3;return 0xffffffff;}
  while((n=sys_call(SYS_getdents64,fd,(int)buf,sizeof buf,0,0,0))>0){
    int off=0;while(off<n){u16 rl=*(u16*)(buf+off+16);char*nm=(char*)buf+off+19;
      if(nm[0]!='.'&&wmatch(slash+1,nm)&&FC[k].n<256){strcpy(FC[k].names[FC[k].n++],nm);}
      off+=rl;}
  }
  rt_close(fd);
  /* sort for determinism */
  for(i=0;i<FC[k].n;i++){int j;for(j=i+1;j<FC[k].n;j++)if(strcmp(FC[k].names[j],FC[k].names[i])<0){char t[64];strcpy(t,FC[k].names[i]);strcpy(FC[k].names[i],FC[k].names[j]);strcpy(FC[k].names[j],t);}}
  if(!FC[k].n){g_lasterr=2;return 0xffffffff;}
  FCused[k]=1;fill_fd(fdata,FC[k].names[FC[k].pos++]);return 0x900+k;
}
static WINAPI u32 k_FindNextFileA(u32 h,u8 *fdata){int k=h-0x900;if(FC[k].pos>=FC[k].n){g_lasterr=18;return 0;}fill_fd(fdata,FC[k].names[FC[k].pos++]);return 1;}
static WINAPI u32 k_FindClose(u32 h){FCused[h-0x900]=0;return 1;}

/* INI files */
static int ini_get(const char *file,const char *sec,const char *key,char *out,int max){
  char p[512];u8*d;int len,i=0,insec=0;
  if(strlen(file)&&!(file[1]==':'||file[0]=='\\')){ /* bare name -> windows dir */
    strcpy(p,g_root);strcat(p,"/windows/");{char*o=p+strlen(p);const char*s=file;while(*s){char c=*s++;if(c>='A'&&c<='Z')c+=32;*o++=c;}*o=0;}
  } else xlate(file,p);
  if(read_file(p,&d,&len))return -1;
  while(i<len){
    int ls=i,le;char line[512];int n;
    while(i<len&&d[i]!='\n')i++;le=i;i++;
    n=le-ls;if(n>511)n=511;memcpy(line,d+ls,n);line[n]=0;
    while(n&&(line[n-1]=='\r'||line[n-1]==' '||line[n-1]=='\t'))line[--n]=0;
    {char*l=line;while(*l==' '||*l=='\t')l++;
     if(*l=='['){char*e=l+1;while(*e&&*e!=']')e++;*e=0;insec=!stricmp_(l+1,sec);continue;}
     if(insec&&*l&&*l!=';'){char*eq=l;while(*eq&&*eq!='=')eq++;if(*eq){char k2[256];int kl=eq-l;memcpy(k2,l,kl);k2[kl]=0;while(kl&&(k2[kl-1]==' '||k2[kl-1]=='\t'))k2[--kl]=0;
       if(!stricmp_(k2,key)){char*v=eq+1;int vl;while(*v==' '||*v=='\t')v++;vl=strlen(v);
         if(vl>=2&&v[0]=='"'&&v[vl-1]=='"'){v++;vl-=2;}
         if(vl>max-1)vl=max-1;memcpy(out,v,vl);out[vl]=0;return vl;}}}}
  }
  return -1;
}
static WINAPI u32 k_GetPrivateProfileStringA(const char *sec,const char *key,const char *def,char *out,u32 size,const char *file){
  int r;
  if(!sec||!key){if(size>=2){out[0]=out[1]=0;}return 0;}
  r=ini_get(file,sec,key,out,size);
  if(r<0){k_lstrcpynA(out,def?def:"",size);r=strlen(out);}
  if(g_trace)eprintf("GetPrivateProfileStringA([%s] %s, def=%s, %s) -> '%s'\n",sec,key,def?def:"",file,out);
  return r;
}
static WINAPI u32 k_WritePrivateProfileStringA(u32 a,u32 b,u32 c,u32 d){(void)a;(void)b;(void)c;(void)d;return 1;}
static WINAPI u32 k_SetThreadPriority(u32 a,u32 b){(void)a;(void)b;return 1;}
static WINAPI u32 k_GetThreadPriority(u32 a){(void)a;return 0;}
static WINAPI u32 k_GetCurrentThread(void){return 0xfffffffe;}
static WINAPI u32 k_IsBad(u32 a,u32 b){(void)a;(void)b;return 0;}
static WINAPI u32 k_IsBadCodePtr(u32 a){(void)a;return 0;}
static WINAPI u32 k_GetModuleFileNameA(u32 h,char *buf,u32 n){const char*s=(h==DLL_BASE)?"C:\\ORPHEUS\\A3S.DLL":"C:\\ORPHEUS\\HOST.EXE";k_lstrcpynA(buf,s,n);return strlen(buf);}
static WINAPI u32 k_GlobalFindAtomA(const char *s){if(g_trace)eprintf("GlobalFindAtomA(%s)\n",s);return 0xc001;}
static WINAPI u32 k_GetVersionExA(u32 *v){v[1]=5;v[2]=1;v[3]=2600;v[4]=2;memset(v+5,0,128);return 1;}
static WINAPI u32 k_GetVersion(void){return 0x0a280105;}
static WINAPI u32 k_FreeLibrary(u32 h){(void)h;return 1;}
static WINAPI u32 k_LoadLibraryA(const char *n){const char*b=n;if(g_trace)eprintf("LoadLibraryA(%s)\n",n);for(;*n;n++)if(*n=='\\'||*n=='/')b=n+1;n=b;if(!stricmp_(n,"DolABF.dll"))return FAKE_ABF;if(!stricmp_(n,"kernel32.dll"))return FAKE_K32;return 0;}
static WINAPI u32 k_GetLastError(void){return g_lasterr;}
static WINAPI void k_SetLastError(u32 e){g_lasterr=e;}
static u32 tls[64]; static int tlsn=0;
static WINAPI u32 k_TlsAlloc(void){return tlsn++;}
static WINAPI u32 k_TlsFree(u32 i){(void)i;return 1;}
static WINAPI u32 k_TlsGetValue(u32 i){g_lasterr=0;return tls[i];}
static WINAPI u32 k_TlsSetValue(u32 i,u32 v){tls[i]=v;return 1;}
static WINAPI u32 k_ret1_1(u32 a){(void)a;return 1;}
static WINAPI u32 k_ret0_1(u32 a){(void)a;return 0;}
static WINAPI u32 k_ret1_2(u32 a,u32 b){(void)a;(void)b;return 1;}
static WINAPI u32 k_GetLocaleInfo(u32 a,u32 b,u32 c,u32 d){(void)a;(void)b;(void)c;(void)d;return 0;}
static WINAPI void k_RaiseException(u32 a,u32 b,u32 c,u32 d){die("RaiseException %x %x %x %x",a,b,c,d);}
static WINAPI u32 k_SetUnhandledExceptionFilter(u32 a){(void)a;return 0;}
static WINAPI u32 k_LCMapStringA(u32 lcid,u32 fl,const char *s,int n,char *d,int dn){int i;(void)lcid;if(n<0)n=strlen(s)+1;if(g_trace)eprintf("LCMapStringA fl=%x\n",fl);if(!dn)return n;for(i=0;i<n&&i<dn;i++){char c=s[i];if((fl&0x100)&&c>='A'&&c<='Z')c+=32;if((fl&0x200)&&c>='a'&&c<='z')c-=32;d[i]=c;}return i;}
static WINAPI u32 k_LCMapStringW(u32 a,u32 b,u32 c,u32 d,u32 e,u32 f){(void)a;(void)b;(void)c;(void)d;(void)e;(void)f;g_lasterr=120;return 0;}
static WINAPI u32 k_GetStringTypeW(u32 a,u32 b,u32 c,u32 d){(void)a;(void)b;(void)c;(void)d;g_lasterr=120;return 0;}
static WINAPI u32 k_GetStringTypeA(u32 lcid,u32 type,const u8 *s,int n,u16 *out){
  int i;(void)lcid;if(g_trace)eprintf("GetStringTypeA type=%d n=%d\n",type,n);if(n<0)n=strlen((const char*)s)+1;
  for(i=0;i<n;i++){u8 c=s[i];u16 t=0;
    if(c>='A'&&c<='Z')t|=0x1|0x100;if(c>='a'&&c<='z')t|=0x2|0x100;if(c>='0'&&c<='9')t|=0x4;
    if(c==' '||(c>=9&&c<=13))t|=0x8;if(c==' ')t|=0x40;if(c<32||c==127)t|=0x20;
    if(c>32&&c<127&&!(t&0x107))t|=0x10;
    if(c>=0xc0&&c!=0xd7&&c!=0xf7){t|=0x100|(c<0xdf?1:2);}
    out[i]=t;}
  return 1;
}
static WINAPI u32 k_GetProcAddress(u32 h,const char *n);
static WINAPI u32 k_MultiByteToWideChar(u32 cp,u32 fl,const u8 *s,int n,u16 *d,int dn){int i;(void)cp;(void)fl;if(n<0)n=strlen((const char*)s)+1;if(!dn)return n;for(i=0;i<n&&i<dn;i++)d[i]=s[i];return i;}
static WINAPI u32 k_WideCharToMultiByte(u32 cp,u32 fl,const u16 *s,int n,u8 *d,int dn,u32 a,u32 b){int i;(void)cp;(void)fl;(void)a;(void)b;if(n<0){n=0;while(s[n])n++;n++;}if(!dn)return n;for(i=0;i<n&&i<dn;i++)d[i]=(u8)s[i];return i;}
static const char envA[4]={0,0,0,0}; static const u16 envW[4]={0,0,0,0};
static WINAPI const char *k_GetEnvironmentStrings(void){return envA;}
static WINAPI const u16 *k_GetEnvironmentStringsW(void){return envW;}
static WINAPI void k_RtlUnwind(u32 a,u32 b,u32 c,u32 d){die("RtlUnwind %x %x %x %x",a,b,c,d);}
static WINAPI void *k_HeapAlloc(u32 h,u32 fl,u32 n){(void)h;(void)fl;return xmalloc(n?n:1);}
static WINAPI void *k_HeapReAlloc(u32 h,u32 fl,void *p,u32 n){(void)h;if(fl&0x10){if(n<=xmsize(p))return p;return 0;}return xrealloc(p,n);}
static WINAPI u32 k_HeapFree(u32 h,u32 fl,void *p){(void)h;(void)fl;xfree(p);return 1;}
static WINAPI u32 k_HeapSize(u32 h,u32 fl,void *p){(void)h;(void)fl;return xmsize(p);}
static WINAPI u32 k_HeapCreate(u32 a,u32 b,u32 c){(void)a;(void)b;(void)c;return 0x500000;}
static WINAPI u32 k_HeapDestroy(u32 a){(void)a;return 1;}
static WINAPI const char *k_GetCommandLineA(void){return "HOST.EXE";}
static WINAPI u32 k_GetModuleHandleA(const char *n){if(!n)return 0x400000;if(!stricmp_(n,"kernel32.dll")||!stricmp_(n,"KERNEL32"))return FAKE_K32;return 0;}
static WINAPI void k_ExitProcess(u32 c){die("ExitProcess(%d)",c);}
static WINAPI u32 k_TerminateProcess(u32 a,u32 c){(void)a;die("TerminateProcess(%d)",c);return 0;}
static WINAPI u32 k_GetCurrentProcess(void){return 0xffffffff;}
static WINAPI s32 k_InterlockedIncrement(s32 *p){return ++*p;}
static WINAPI s32 k_InterlockedDecrement(s32 *p){return --*p;}
static WINAPI u32 k_GetCurrentThreadId(void){return 1;}
static WINAPI void k_CS(void *p){(void)p;}
static WINAPI u32 k_GetFileType(u32 h){(void)h;return 2;}
static WINAPI u32 k_SetHandleCount(u32 n){return n;}
static WINAPI u32 k_GetStdHandle(s32 n){return 0x1000+(-10-n);}
static WINAPI u32 k_GetCPInfo(u32 cp,u8 *ci){(void)cp;memset(ci,0,20);*(u32*)ci=1;ci[4]='?';return 1;}
static WINAPI u32 k_GetACP(void){return 1252;}
static WINAPI u32 k_GetOEMCP(void){return 437;}
static WINAPI void *k_VirtualAlloc(void *a,u32 n,u32 type,u32 prot){
  void*p;(void)prot;
  if(a){ if(type&0x2000){p=rt_mmap(a,n,3,0x22|0x10,-1,0);return p;} return a; }
  p=rt_mmap(0,(n+0xfff)&~0xfffu,3,0x22,-1,0);if((u32)p>0xfffff000)return 0;return p;
}
static WINAPI u32 k_VirtualFree(u32 a,u32 b,u32 c){(void)a;(void)b;(void)c;return 1;}
static WINAPI u32 k_IsProcessorFeaturePresent(u32 f){(void)f;return 0;}

/* ---------------- user32 / advapi32 / comctl32 ---------------- */
static u32 g_timerproc = 0, g_timerid = 0;
static WINAPI u32 u_ret0_2(u32 a,u32 b){(void)a;(void)b;return 0;}
static WINAPI u32 u_CreateWindowExA(u32 a,u32 b,u32 c,u32 d,u32 e,u32 f,u32 g,u32 h,u32 i,u32 j,u32 k,u32 l){(void)a;(void)b;(void)c;(void)d;(void)e;(void)f;(void)g;(void)h;(void)i;(void)j;(void)k;(void)l;return 0x1234;}
static WINAPI u32 u_RegisterClassExA(u32 a){(void)a;return 0xc100;}
static WINAPI u32 u_DefWindowProcA(u32 a,u32 b,u32 c,u32 d){(void)a;(void)b;(void)c;(void)d;return 0;}
static WINAPI u32 u_ret1_4(u32 a,u32 b,u32 c,u32 d){(void)a;(void)b;(void)c;(void)d;return 1;}
static WINAPI u32 u_PeekMessageA(u32 a,u32 b,u32 c,u32 d,u32 e){(void)a;(void)b;(void)c;(void)d;(void)e;return 0;}
static WINAPI u32 u_SetTimer(u32 hwnd,u32 id,u32 ms,u32 proc){(void)hwnd;(void)id;if(g_trace)eprintf("SetTimer(%d ms, proc=%x)\n",ms,proc);g_timerproc=proc;g_timerid=1;return 1;}
static WINAPI u32 u_KillTimer(u32 a,u32 b){(void)a;(void)b;g_timerproc=0;return 1;}
static WINAPI u32 u_MessageBoxA(u32 h,const char *t,const char *c,u32 f){(void)h;(void)f;eprintf("MessageBox[%s]: %s\n",c,t);return 1;}
static WINAPI u32 u_dlg5(u32 a,u32 b,u32 c,u32 d,u32 e){(void)a;(void)b;(void)c;(void)d;(void)e;return 0;}
static int __attribute__((cdecl)) u_wsprintfA(char *out,const char *fmt,...){va_list ap;int n;va_start(ap,fmt);n=vfmt(out,1024,fmt,(u32*)ap);va_end(ap);if(g_trace)eprintf("wsprintfA -> '%s'\n",out);return n;}
static WINAPI u32 a_RegOpenKeyExA(u32 a,const char *b,u32 c,u32 d,u32 *e){(void)a;(void)c;(void)d;(void)e;if(g_trace)eprintf("RegOpenKeyExA(%s)\n",b);return 2;}
static WINAPI u32 a_RegQueryValueExA(u32 a,u32 b,u32 c,u32 d,u32 e,u32 f){(void)a;(void)b;(void)c;(void)d;(void)e;(void)f;return 2;}
static WINAPI u32 a_RegCreateKeyA(u32 a,u32 b,u32 *c){(void)a;(void)b;*c=0x5000;return 0;}
static WINAPI u32 a_RegSetValueExA(u32 a,u32 b,u32 c,u32 d,u32 e,u32 f){(void)a;(void)b;(void)c;(void)d;(void)e;(void)f;return 0;}
static WINAPI u32 a_RegCloseKey(u32 a){(void)a;return 0;}
static WINAPI u32 a_RegDeleteKeyA(u32 a,u32 b){(void)a;(void)b;return 0;}
static WINAPI void c_InitCommonControls(void){}

/* ---------------- fake DolABF ---------------- */
static int g_pcm_fd = -1; static u32 g_samples = 0; static u32 g_outcalls = 0; static int g_marks_fd=-1;
static WINAPI u32 abf_AudioVersion(void){return 0x20005;}
static WINAPI u32 abf_AudioOpen(u32 h,u32 rate){(void)h;if(g_trace)eprintf("AudioOpen rate=%d\n",rate);return 0;}
static WINAPI u32 abf_AudioClose(u32 h){(void)h;return 0;}
static WINAPI u32 abf_AudioOut(u32 h,s16 *buf,u32 n,u32 *marks,u32 nm){
  (void)h;g_outcalls++;
  if(g_trace)eprintf("AudioOut(buf=%x n=%d marks=%x nm=%d)\n",(u32)buf,n,(u32)marks,nm);
  if(marks&&nm&&g_marks_fd>=0){u32 i;char b[128];for(i=0;i<nm;i++){int k=vfmt(b,128,"%u %u %u %u %u\n",(u32[]){g_samples,marks[i*4],marks[i*4+1],marks[i*4+2],marks[i*4+3]});rt_write(g_marks_fd,b,k);}}
  if(buf&&n){if(g_pcm_fd>=0)rt_write(g_pcm_fd,buf,n*2);g_samples+=n;}
  return 0;
}
static WINAPI u32 abf_AudioQuery(u32 *st){memset(st,0,20);st[0]=0x8;return 1;}
static WINAPI u32 abf_AudioEnum(u32 a){(void)a;return 0;}

static struct { const char *name; void *fn; } API[] = {
#define K(n) {#n,(void*)k_##n}
  K(lstrcpynA),K(FindFirstFileA),K(lstrlenA),K(LocalFree),K(FormatMessageA),K(GetPrivateProfileStringA),K(Sleep),K(CopyFileA),
  K(CloseHandle),K(CreateProcessA),K(GetStartupInfoA),K(ReadFile),K(CreateFileA),K(MapViewOfFile),K(WriteFile),K(WritePrivateProfileStringA),
  K(GetFileAttributesA),K(FindNextFileA),K(CreateFileMappingA),K(UnmapViewOfFile),K(SetThreadPriority),K(GetThreadPriority),K(GetCurrentThread),
  {"IsBadReadPtr",(void*)k_IsBad},{"IsBadWritePtr",(void*)k_IsBad},K(IsBadCodePtr),K(GetModuleFileNameA),K(FindClose),K(lstrcpyA),K(GlobalFindAtomA),
  K(GetVersionExA),K(FreeLibrary),K(lstrcatA),K(LoadLibraryA),K(GetFileSize),K(GetLastError),K(TlsFree),K(SetLastError),
  {"FlushFileBuffers",(void*)k_ret1_1},{"GetLocaleInfoW",(void*)k_GetLocaleInfo},{"SetStdHandle",(void*)k_ret1_2},K(RaiseException),
  {"GetLocaleInfoA",(void*)k_GetLocaleInfo},K(SetFilePointer),K(SetUnhandledExceptionFilter),K(LCMapStringA),K(GetStringTypeW),K(GetProcAddress),
  K(LCMapStringW),K(TlsGetValue),K(WideCharToMultiByte),{"GetEnvironmentStringsW",(void*)k_GetEnvironmentStringsW},K(GetStringTypeA),
  {"FreeEnvironmentStringsW",(void*)k_ret1_1},K(RtlUnwind),K(HeapReAlloc),K(HeapAlloc),K(HeapFree),K(GetCommandLineA),K(GetModuleHandleA),K(GetVersion),
  K(ExitProcess),K(TerminateProcess),K(GetCurrentProcess),K(HeapSize),K(InterlockedDecrement),K(InterlockedIncrement),K(GetCurrentThreadId),K(TlsSetValue),
  K(TlsAlloc),K(HeapCreate),K(MultiByteToWideChar),{"GetEnvironmentStrings",(void*)k_GetEnvironmentStrings},{"InitializeCriticalSection",(void*)k_CS},
  {"DeleteCriticalSection",(void*)k_CS},{"EnterCriticalSection",(void*)k_CS},{"LeaveCriticalSection",(void*)k_CS},K(HeapDestroy),K(GetFileType),
  K(VirtualFree),K(VirtualAlloc),K(SetHandleCount),K(GetStdHandle),K(GetCPInfo),K(GetACP),K(GetOEMCP),{"FreeEnvironmentStringsA",(void*)k_ret1_1},
  K(IsProcessorFeaturePresent),
  {"FindWindowA",(void*)u_ret0_2},{"CreateWindowExA",(void*)u_CreateWindowExA},{"UnregisterClassA",(void*)k_ret1_2},{"DestroyWindow",(void*)k_ret1_1},
  {"LoadIconA",(void*)k_ret1_2},{"RegisterClassExA",(void*)u_RegisterClassExA},{"LoadCursorA",(void*)k_ret1_2},{"DefWindowProcA",(void*)u_DefWindowProcA},
  {"wsprintfA",(void*)u_wsprintfA},{"PostMessageA",(void*)u_ret1_4},{"KillTimer",(void*)u_KillTimer},{"SetTimer",(void*)u_SetTimer},
  {"DispatchMessageA",(void*)k_ret0_1},{"CreateDialogParamA",(void*)u_dlg5},{"PeekMessageA",(void*)u_PeekMessageA},{"MessageBoxA",(void*)u_MessageBoxA},
  {"DialogBoxParamA",(void*)u_dlg5},
  {"RegCloseKey",(void*)a_RegCloseKey},{"RegDeleteKeyA",(void*)a_RegDeleteKeyA},{"RegQueryValueExA",(void*)a_RegQueryValueExA},
  {"RegOpenKeyExA",(void*)a_RegOpenKeyExA},{"RegSetValueExA",(void*)a_RegSetValueExA},{"RegCreateKeyA",(void*)a_RegCreateKeyA},
  {"#17",(void*)c_InitCommonControls},
  {"AudioVersion",(void*)abf_AudioVersion},{"AudioOpen",(void*)abf_AudioOpen},{"AudioClose",(void*)abf_AudioClose},
  {"AudioOut",(void*)abf_AudioOut},{"AudioQuery",(void*)abf_AudioQuery},{"AudioEnum",(void*)abf_AudioEnum},
  {0,0}
};
static void *lookup(const char *n){int i;for(i=0;API[i].name;i++)if(!strcmp(API[i].name,n))return API[i].fn;return 0;}
static WINAPI u32 k_GetProcAddress(u32 h,const char *n){void*f;if((u32)n<0x10000)return 0;f=lookup(n);if(g_trace)eprintf("GetProcAddress(%x,%s)=%x\n",h,n,(u32)f);return (u32)f;}

/* unresolved import trampolines */
static void __attribute__((cdecl,used)) unimpl(const char *n){die("unimplemented import %s",n);}
static u8 *tramp; static int ntramp;
static u32 make_tramp(const char *name){
  u8*t;if(!tramp)tramp=rt_mmap(0,65536,7,0x22,-1,0);
  t=tramp+ntramp*16;ntramp++;
  t[0]=0x68;*(u32*)(t+1)=(u32)name;t[5]=0xe8;*(u32*)(t+6)=(u32)unimpl-(u32)(t+10);t[10]=0xcc;
  return (u32)t;
}

/* ---------------- PE loader ---------------- */
static u8 *g_img;
static void load_pe(const char *path){
  u8*f;int len,i;u32 pe,nsec,optsz,secoff,imgsize,hdrsize,imp;
  if(read_file(path,&f,&len))die("cannot read %s",path);
  pe=*(u32*)(f+0x3c);nsec=*(u16*)(f+pe+6);optsz=*(u16*)(f+pe+20);
  imgsize=*(u32*)(f+pe+24+56);hdrsize=*(u32*)(f+pe+24+60);
  g_img=rt_mmap((void*)DLL_BASE,imgsize,7,0x22|0x10,-1,0);
  if((u32)g_img!=DLL_BASE)die("mmap image failed %x",(u32)g_img);
  memcpy(g_img,f,hdrsize);
  secoff=pe+24+optsz;
  for(i=0;i<(int)nsec;i++){u8*s=f+secoff+40*i;u32 va=*(u32*)(s+12),rs=*(u32*)(s+16),ro=*(u32*)(s+20);memcpy(g_img+va,f+ro,rs);}
  imp=*(u32*)(f+pe+24+104);
  for(;;){u32*d=(u32*)(g_img+imp);u32 oft=d[0],ft=d[4],*th,*iat;if(!oft&&!ft)break;
    th=(u32*)(g_img+(oft?oft:ft));iat=(u32*)(g_img+ft);
    for(i=0;th[i];i++){const char*nm;char ob[16];void*fn;
      if(th[i]&0x80000000){vfmt(ob,16,"#%d",(u32[]){th[i]&0xffff});nm=0;fn=lookup(ob);if(!fn){char*c=xmalloc(16);strcpy(c,ob);iat[i]=make_tramp(c);continue;}}
      else{nm=(const char*)g_img+th[i]+2;fn=lookup(nm);if(!fn){iat[i]=make_tramp(nm);continue;}}
      iat[i]=(u32)fn;}
    imp+=20;}
}

/* ---------------- TEB ---------------- */
static u32 teb[1024] __attribute__((aligned(4096)));
static void setup_teb(void){
  struct { u32 entry, base, limit; u32 flags; } ud;
  u16 sel;
  teb[0]=0xffffffff;teb[1]=0xc0000000;teb[2]=0x80000000;teb[6]=(u32)teb;teb[12]=(u32)teb+2048;
  ud.entry=0xffffffff;ud.base=(u32)teb;ud.limit=0xfff;ud.flags=1|(1<<6); /* seg_32bit, useable */
  if(sys_call(SYS_set_thread_area,(int)&ud,0,0,0,0,0)<0)die("set_thread_area");
  sel=(ud.entry<<3)|3;
  __asm__ volatile("mov %0,%%fs"::"r"(sel));
}
static void set_fpu(u16 cw){__asm__ volatile("fninit\n\tfldcw %0"::"m"(cw));}

/* ---------------- call-site hooks (oracle dumps) ---------------- */
static int g_units_fd = -1;
typedef u32 (__attribute__((thiscall)) *th1)(void*, void*);
static u32 __attribute__((thiscall)) hook_4900(void *self, u8 *tr){
  u32 n=*(u32*)(tr+0x1c); u8 *d=*(u8**)(tr+0x10);
  if(g_units_fd>=0 && n){ u32 hdr[2]={0x554e4954,n}; rt_write(g_units_fd,hdr,8); rt_write(g_units_fd,d,n*20); }
  return ((th1)0x23204900)(self,tr);
}
static void patch_call(u32 site, void *target){
  u8 *p=(u8*)site; if(p[0]!=0xe8) die("patch site %x not a call",site);
  *(u32*)(p+1)=(u32)target-(site+5);
}
static int g_stage_fd=-1;
static void dump_stage(u32 step, u8 *st){
  u8 *data=*(u8**)(st+0x10); u8 *wr=*(u8**)(st+0x28); u32 n=(u32)(wr-data-0x28)/20+2; u32 hdr[2];
  if(g_stage_fd<0)return;
  hdr[0]=0x53540000|step; hdr[1]=n; rt_write(g_stage_fd,hdr,8); rt_write(g_stage_fd,data+0x28,n*20);
}
typedef u32 (__attribute__((thiscall)) *th2)(void*,void*,u32);
typedef u32 (__attribute__((thiscall)) *th3)(void*,void*,u32,u32);
#define H3(id,fn,dumpwhat) static u32 __attribute__((thiscall)) hs##id(void*self,void*a,u32 b,u32 c){u32 r=((th3)fn)(self,a,b,c);dump_stage(id,(u8*)(dumpwhat));return r;}
#define H2(id,fn,dumpwhat) static u32 __attribute__((thiscall)) hs##id(void*self,void*a,u32 b){u32 r=((th2)fn)(self,a,b);dump_stage(id,(u8*)(dumpwhat));return r;}
#define H1(id,fn,dumpwhat) static u32 __attribute__((thiscall)) hs##id(void*self,void*a){u32 r=((th1)fn)(self,a);dump_stage(id,(u8*)(dumpwhat));return r;}
H3(0,0x23208c10,a) H2(1,0x23209780,a) H2(2,0x23208bb0,a) H2(3,0x23208bb0,a) H1(4,0x23209bd0,a)
H2(5,0x23208bb0,a) H2(6,0x23208bb0,a) H2(7,0x23208bb0,a) H1(8,0x2320a070,a) H2(9,0x23208bb0,a) H1(10,0x2320a180,self)
static int g_frames_fd=-1; static int g_rate=0;
static u32 __attribute__((thiscall)) hook_ce70(void *self, s16 *fr, u32 vol, u32 flag){
  s32 v[18]; int i; for(i=0;i<16;i++)v[i]=fr[i]; v[16]=(s32)vol; v[17]=(s32)flag;
  if(g_frames_fd>=0) rt_write(g_frames_fd,v,72);
  return ((th3)0x2320ce70)(self,fr,vol,flag);
}
static void install_hooks(void){
  if(g_frames_fd>=0) patch_call(0x232052b6,(void*)hook_ce70);
  if(g_stage_fd>=0){
    patch_call(0x2320f2a8,(void*)hs0); patch_call(0x2320f2b5,(void*)hs1); patch_call(0x2320f2c2,(void*)hs2);
    patch_call(0x2320f2cf,(void*)hs3); patch_call(0x2320f2db,(void*)hs4); patch_call(0x2320f2f7,(void*)hs5);
    patch_call(0x2320f304,(void*)hs6); patch_call(0x2320f311,(void*)hs7); patch_call(0x2320f31d,(void*)hs8);
    patch_call(0x2320f32a,(void*)hs9); patch_call(0x2320f336,(void*)hs10);
  }
  if(g_units_fd>=0) patch_call(0x23210642,(void*)hook_4900);
}

/* ---------------- driver ---------------- */
typedef u32 (WINAPI *fn0)(void);
typedef u32 (WINAPI *fn1)(u32);
typedef u32 (WINAPI *fn3)(u32,u32,u32);
typedef u32 (WINAPI *fn4)(u32,u32,u32,u32);
typedef u32 (WINAPI *fn6)(u32,u32,u32,u32,u32,u32);
typedef u32 (WINAPI *fn7)(u32,u32,u32,u32,u32,u32,u32);
typedef u32 (__attribute__((cdecl)) *cfn0)(void);
#define RVA(x) (DLL_BASE+(x))

static u32 exp_addr(const char *name){
  u32 ed=*(u32*)(g_img+*(u32*)(g_img+0x3c)+24+96);u32 n=*(u32*)(g_img+ed+24),*names=(u32*)(g_img+*(u32*)(g_img+ed+32)),*funcs=(u32*)(g_img+*(u32*)(g_img+ed+28));u16*ords=(u16*)(g_img+*(u32*)(g_img+ed+36));u32 i;
  for(i=0;i<n;i++)if(!strcmp((char*)g_img+names[i],name))return DLL_BASE+funcs[ords[i]];
  die("export %s not found",name);return 0;
}

static void pump(int maxticks){
  int t,idle=0;u32 last=0;
  for(t=0;t<maxticks&&g_timerproc;t++){
    ((fn4)g_timerproc)(0x1234,0x113,g_timerid,0);
    if(g_samples==last&&g_outcalls)idle++;else idle=0;
    last=g_samples;
    if(idle>400)break;
  }
}

int main(int argc, char **argv){
  int i,ai=1;u32 r;
  const char *mode, *out=0, *textfile=0;
  static u32 cmds[64*4]; int ncmd=0;
  u16 *text;int ntext=0;u8*tb;int tl;
  u16 fpucw=0x27f;
  while(ai<argc&&argv[ai][0]=='-'){
    if(!strcmp(argv[ai],"-t"))g_trace=1;
    else if(!strcmp(argv[ai],"-r"))g_root=argv[++ai];
    else if(!strcmp(argv[ai],"-D"))g_dll=argv[++ai];
    else if(!strcmp(argv[ai],"-m"))g_marks_fd=rt_open(argv[++ai],0x241,0644);
    else if(!strcmp(argv[ai],"-cw"))fpucw=(u16)atoi_(argv[++ai]);
    else if(!strcmp(argv[ai],"-R"))g_rate=atoi_(argv[++ai]);
    else if(!strcmp(argv[ai],"-f"))g_frames_fd=rt_open(argv[++ai],0x241,0644);
    else if(!strcmp(argv[ai],"-u"))g_units_fd=rt_open(argv[++ai],0x241,0644);
    else if(!strcmp(argv[ai],"-s"))g_stage_fd=rt_open(argv[++ai],0x241,0644);
    ai++;
  }
  if(argc-ai<1)die("usage: ref [-t] [-r root] [-m marks] speak OUT.raw TEXTFILE [pos:param=value ...]");
  mode=argv[ai++];
  setup_teb();
  set_fpu(fpucw);
  load_pe(g_dll);
  install_hooks();
  if(g_rate)*(u16*)0x23201623=(u16)g_rate; /* default sample rate of the settings */
  r=((fn3)RVA(0x12180))(DLL_BASE,1,0);
  if(g_trace)eprintf("DllEntry -> %d\n",r);
  if(!strcmp(mode,"speak")){
    out=argv[ai++];textfile=argv[ai++];
    for(;ai<argc;ai++){ /* [pos:]param=value */
      const char*a=argv[ai];u32 pos=0,p,v;const char*c=a;while(*c&&*c!=':'&&*c!='=')c++;
      if(*c==':'){pos=atoi_(a);a=c+1;}
      p=atoi_(a);while(*a&&*a!='=')a++;v=atoi_(a+1);
      cmds[ncmd*4]=pos;cmds[ncmd*4+1]=0;cmds[ncmd*4+2]=p;cmds[ncmd*4+3]=v;ncmd++;
    }
    if(read_file(textfile,&tb,&tl))die("text");
    text=xmalloc(tl*2+2);for(i=0;i<tl;i++)text[i]=tb[i];ntext=tl;
    g_pcm_fd=rt_open(out,0x241,0644);
    r=((cfn0)exp_addr("TTS_Open"))();
    if(g_trace||r)eprintf("TTS_Open -> %d\n",r);
    if(r)return 1;
    r=((fn4)exp_addr("TTS_Speak"))(ncmd,(u32)cmds,ntext,(u32)text);
    if(g_trace||r)eprintf("TTS_Speak -> %d\n",r);
    pump(200000);
    eprintf("samples=%u audioout_calls=%u\n",g_samples,g_outcalls);
    rt_close(g_pcm_fd);
    return 0;
  }
  if(!strcmp(mode,"ttp")){ /* ttp TEXT [cmds]: prints the three phoneme strings */
    u32 p0=0,p1=0,p2=0;u16*q;char b[32];int k,n;
    textfile=argv[ai++];
    for(;ai<argc;ai++){const char*a=argv[ai];u32 pos=0,p,v;const char*c=a;while(*c&&*c!=':'&&*c!='=')c++;
      if(*c==':'){pos=atoi_(a);a=c+1;} p=atoi_(a);while(*a&&*a!='=')a++;v=atoi_(a+1);
      cmds[ncmd*4]=pos;cmds[ncmd*4+1]=0;cmds[ncmd*4+2]=p;cmds[ncmd*4+3]=v;ncmd++;}
    if(read_file(textfile,&tb,&tl))die("text");
    text=xmalloc(tl*2+2);for(i=0;i<tl;i++)text[i]=tb[i];
    r=((cfn0)exp_addr("TTS_Open"))(); if(r)return 1;
    r=((u32 (WINAPI*)(u32,u32,u32,u32,u32,u32,u32))exp_addr("TTS_TTP"))(ncmd,ncmd?(u32)cmds:0,tl,(u32)text,(u32)&p1,(u32)&p0,(u32)&p2);
    for(k=0;k<3;k++){q=(u16*)(k==0?p0:k==1?p1:p2);n=vfmt(b,32,"S%d",(u32[]){k});rt_write(1,b,n);
      while(q&&*q){n=vfmt(b,32," %x",(u32[]){*q});rt_write(1,b,n);q++;} rt_write(1,"\n",1);}
    for(k=0;k<ncmd;k++){n=vfmt(b,32,"C %u\n",(u32[]){cmds[k*4+1]});rt_write(1,b,n);}
    return 0;
  }
  if(!strcmp(mode,"pts")){ /* pts OUT TEXT [cmds]: TTS_TTP then TTS_PTS of the result */
    u32 p0=0,p1=0,p2=0,n0=0,n1=0;
    out=argv[ai++];textfile=argv[ai++];
    for(;ai<argc;ai++){const char*a=argv[ai];u32 pos=0,p,v;const char*c=a;while(*c&&*c!=':'&&*c!='=')c++;
      if(*c==':'){pos=atoi_(a);a=c+1;} p=atoi_(a);while(*a&&*a!='=')a++;v=atoi_(a+1);
      cmds[ncmd*4]=pos;cmds[ncmd*4+1]=0;cmds[ncmd*4+2]=p;cmds[ncmd*4+3]=v;ncmd++;}
    if(read_file(textfile,&tb,&tl))die("text");
    text=xmalloc(tl*2+2);for(i=0;i<tl;i++)text[i]=tb[i];
    g_pcm_fd=rt_open(out,0x241,0644);
    r=((cfn0)exp_addr("TTS_Open"))(); if(r)return 1;
    r=((u32 (WINAPI*)(u32,u32,u32,u32,u32,u32,u32))exp_addr("TTS_TTP"))(ncmd,ncmd?(u32)cmds:0,tl,(u32)text,(u32)&p1,(u32)&p0,(u32)&p2);
    while(((u16*)p0)[n0])n0++; while(((u16*)p2)[n1])n1++;
    { static u16 c0[100000],c1[100000]; for(i=0;i<(int)n0;i++)c0[i]=((u16*)p0)[i]; for(i=0;i<(int)n1;i++)c1[i]=((u16*)p2)[i];
      r=((u32 (WINAPI*)(u32,u32,u32,u32,u32,u32))exp_addr("TTS_PTS"))(ncmd,ncmd?(u32)cmds:0,n0,(u32)c0,n1,(u32)c1); }
    if(r)eprintf("PTS -> %d\n",r);
    pump(200000);
    eprintf("samples=%u audioout_calls=%u\n",g_samples,g_outcalls);
    rt_close(g_pcm_fd);return 0;
  }
  if(!strcmp(mode,"seq")){ /* seq OUT T1 K T2 [K2 MUTE]: speak T1, K ticks, append T2 + SpeakAppend */
    const char *t1,*t2;int k,j;u8*b2;int l2;u16*w2;
    out=argv[ai++];t1=argv[ai++];k=atoi_(argv[ai++]);t2=argv[ai++];
    if(read_file(t1,&tb,&tl))die("text");
    if(read_file(t2,&b2,&l2))die("text2");
    text=xmalloc(tl*2+2);for(i=0;i<tl;i++)text[i]=tb[i];
    w2=xmalloc(l2*2+2);for(i=0;i<l2;i++)w2[i]=b2[i];
    g_pcm_fd=rt_open(out,0x241,0644);
    r=((cfn0)exp_addr("TTS_Open"))(); if(r)return 1;
    r=((fn4)exp_addr("TTS_Speak"))(0,0,tl,(u32)text);
    for(j=0;j<k&&g_timerproc;j++)((fn4)g_timerproc)(0x1234,0x113,g_timerid,0);
    r=((fn4)exp_addr("TTS_Append"))(0,0,l2,(u32)w2);
    r=((cfn0)exp_addr("TTS_SpeakAppend"))();
    if(ai<argc){int k2=atoi_(argv[ai++]);for(j=0;j<k2&&g_timerproc;j++)((fn4)g_timerproc)(0x1234,0x113,g_timerid,0);
      ((fn1)exp_addr("TTS_Mute"))(0);}
    pump(200000);
    eprintf("samples=%u audioout_calls=%u\n",g_samples,g_outcalls);
    rt_close(g_pcm_fd);return 0;
  }
  die("unknown mode %s",mode);
  return 1;
}
