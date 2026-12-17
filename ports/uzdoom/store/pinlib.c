#include <pinstant/pin.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <stdarg.h>
#include <string.h>
#include <sys/time.h>
#include <sys/stat.h>
#include <errno.h>
#include <ctype.h>
#include <dirent.h>
#include <fnmatch.h>
#include <unistd.h>
int gettimeofday(struct timeval *tv,void *zone){ uint64_t tm=pin_time_us();tv->tv_sec=tm/1000000;tv->tv_usec=tm%1000000;return 0;}
long sysconf(int i){return i==_SC_PAGESIZE?4096:1;}
int get_nprocs(void){return 1;}
uid_t getuid(void){return 1000;}
struct passwd *getpwnam(const char *s){return NULL;}
struct passwd *getpwuid(uid_t uid){return NULL;}
void *mmap(void *p,size_t n,int prot,int flags,int fd,long off){return (void*)-1;}
int mprotect(void *a,size_t b,int c){return -1;}
int munmap(void *a,size_t b){return -1;}
long syscall(long n,...){errno=ENOSYS;return -1;}
DIR *opendir(const char *s){errno=ENOENT;return NULL;}
struct dirent *readdir(DIR *p){return NULL;}
int closedir(DIR *p){return 0;}
int scandir(const char *dir,struct dirent ***list,int (*select_entry)(const struct dirent *),int (*compare)(const struct dirent **,const struct dirent **)){
    *list=NULL;
    if(!dir||strncmp(dir,"/save/uzdoom",12)||(dir[12]&&dir[12]!='/'))return 0;
    int fd=pin_abi()->fs_open(PIN_ROOT_SAVE,dir+6,PIN_O_DIRECTORY|PIN_O_READ);
    if(fd<0)return 0;
    int cap=0,n=0;
    struct pin_dirent ent;
    while(pin_abi()->fs_readdir(fd,&ent)>0 && n<2048){
        struct dirent entry={0};
        memcpy(entry.d_name,ent.name,sizeof(entry.d_name)-1);
        entry.d_type=ent.type==PIN_FT_DIR ? DT_DIR : DT_REG;
        if(select_entry && !select_entry(&entry))continue;
        if(n==cap){
            struct dirent **v=realloc(*list,(cap+16)*sizeof(*v));
            if(!v)break;
            *list=v;
            cap+=16;
        }
        (*list)[n]=malloc(sizeof entry);
        if(!(*list)[n])break;
        *(*list)[n++]=entry;
    }
    pin_abi()->fs_close(fd);
    if(n>1 && compare)qsort(*list,n,sizeof(**list),(int(*)(const void*,const void*))compare);
    return n;
}
int alphasort(const struct dirent **a,const struct dirent **b){return strcmp((*a)->d_name,(*b)->d_name);}
int fnmatch(const char *p,const char *s,int f){if(!*p)return *s?FNM_NOMATCH:0;if(*p=='*')return !fnmatch(p+1,s,f)||(*s&&!fnmatch(p,s+1,f))?0:FNM_NOMATCH;return *s&&(*p=='?'||*p==*s)?fnmatch(p+1,s+1,f):FNM_NOMATCH;}
int (isalpha)(int c){return (unsigned)((c|32)-'a')<26;}
int (isspace)(int c){return c==32||(unsigned)(c-9)<5;}
int (isxdigit)(int c){return (unsigned)(c-'0')<10||(unsigned)((c|32)-'a')<6;}
int (tolower)(int c){return (unsigned)(c-'A')<26?c+32:c;}
int (toupper)(int c){return (unsigned)(c-'a')<26?c-32:c;}
int __printf_chk(int f,const char *fmt,...){va_list a;va_start(a,fmt);int n=vprintf(fmt,a);va_end(a);return n;}
int __fprintf_chk(FILE *file,int f,const char *fmt,...){va_list a;va_start(a,fmt);int n=vfprintf(file,fmt,a);va_end(a);return n;}
int __vfprintf_chk(FILE *file,int f,const char *fmt,va_list a){return vfprintf(file,fmt,a);}
char *__fgets_chk(char *s,size_t n,int m,FILE *f){return fgets(s,m<=n?m:(int)n,f);}
char *__realpath_chk(const char *s,char *p,size_t n){if(!p)return strdup(s);if(strlen(s)>=n)return NULL;return strcpy(p,s);}
char *__strcpy_chk(char *d,const char *s,size_t n){if(strlen(s)>=n)pin_exit(3);return strcpy(d,s);}
char *__strncpy_chk(char *d,const char *s,size_t k,size_t n){if(k>n)pin_exit(3);return strncpy(d,s,k);}
void __assert_fail(const char *s,const char *file,unsigned line,const char *func){pin_log("UZ assertion %s:%u %s",file,line,s);pin_exit(4);}
int __wrap_stat(const char *name, struct stat *out){
 if(!strcmp(name,"/save") || !strcmp(name,"/uz")){
   memset(out,0,sizeof *out);
   out->st_mode=S_IFDIR | 0700;
   return 0;
 }
 struct sdkstat {unsigned long dev,ino;unsigned mode,nlink,uid,gid; long size,blksize,blocks,at,mt,ct;} st;
 extern int __real_stat(const char *,struct sdkstat *);
 memset(out,0,sizeof(*out));int rc=__real_stat(name,&st);if(rc)return rc;
 out->st_mode=st.mode;out->st_size=st.size;out->st_mtime=st.mt;out->st_nlink=1;return 0;
}
extern char _pin_start[];
void __wrap_abort(void){
 void **bp=__builtin_frame_address(0);
 for(int i=0;i<10&&bp&&(char*)bp>_pin_start&&(char*)bp<_pin_start+32000000;i++,bp=*bp)
   pin_log("UZ abort %lx",(long)((char*)bp[1]-_pin_start));
 pin_abi()->sys_exit(134);
}
const void* ZMusic_GetMidiDevices(int *count){if(count)*count=0;return NULL;}
extern char __pin_eh[];
extern void __register_frame(void*);
void __pin_platform_init(void){__register_frame(__pin_eh);}
