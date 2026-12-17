/* Real scheduler + HTTP parser + sliced installer, disposable POSIX ABI. */
#define main stage_test_main
#include "test_stage.c"
#undef main
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <pinstant/pin_auto_update.h>
#include <pinstant/pin_shell.h>
#include "../../../runtime/libpinshell/shell_auto.c"
/* The disposable host has no worker pool or transfer UI. */
void pin_shell_work_stop(void) {}
void ps_xfer(uint32_t id, uint32_t kind, uint32_t state, uint32_t flags,
             uint64_t done, uint64_t total, const char *title, const char *detail)
{
    (void)id; (void)kind; (void)state; (void)flags;
    (void)done; (void)total; (void)title; (void)detail;
}
static const char *target_id="test.auto";
static const char *store_id="test-store";
static uint64_t tick;static char server_url[128];static int manual,suspended,online=1,origin_gone,origin_reads;
int ps_in_job;
int ps_store_busy(void){return manual;}
int ps_card_ready(void){return 1;}
int pinsys_store_is_bridge(int i){(void)i;return 0;}
void ps_bridge_forget(const char *id){(void)id;}
void ps_bridge_sweep_begin(void){}
int ps_bridge_sweep_allows(int s){(void)s;return 1;}
void ps_bridge_sweep_end(void){}
int ps_net_online(void){return online;}
uint64_t psa_now_ms(void){return tick;}
int psa_app_suspended(char id[65]){if(suspended)strcpy(id,!strcmp(mode,"suspended-unrelated")?"other.game":target_id);return suspended;}
void ps_apps_rescan(void){}
int pin_shell_app_count(void){return !strcmp(mode,"next-candidate")||(getenv("PIN_TEST_TYPE")&&!strcmp(getenv("PIN_TEST_TYPE"),"engine"))?2:1;}
int pin_shell_app_get(int i,struct pin_app_info *a){assert(i<2);memset(a,0,sizeof *a);strcpy(a->id,!strcmp(mode,"next-candidate")&&!i?"test.dirty":target_id);strcpy(a->title,"Test auto");strcpy(a->type,getenv("PIN_TEST_TYPE")?getenv("PIN_TEST_TYPE"):(!strncmp(mode,"app-",4)?"app":"game"));if(i==1&&getenv("PIN_TEST_TYPE")){strcpy(a->id,"dependent.game");strcpy(a->type,"game");}if(getenv("PIN_TEST_FORMAT"))snprintf(a->format,sizeof a->format,"%s",getenv("PIN_TEST_FORMAT"));if(!strcmp(a->type,"engine")&&getenv("PIN_TEST_FORMAT"))snprintf(a->provides,sizeof a->provides,"%s",getenv("PIN_TEST_FORMAT"));return 0;}
uint32_t pinsys_stores_generation(void){return 1;}
int pinsys_store_count(void){return 1;}
int pinsys_store_get(int i,struct pinsys_store *s){assert(!i);memset(s,0,sizeof *s);strcpy(s->id,store_id);strcpy(s->url,server_url);s->enabled=1;return 0;}
int pinsys_game_origin_info(const char *id,char sid[40],char url[128]){assert(!strcmp(id,target_id)||!strcmp(id,"test.dirty"));origin_reads++;strcpy(sid,origin_gone?"different-store":store_id);strcpy(url,"https://old-moved-url.invalid");return 0;}
const char *pinsys_store_token(int i){assert(!i);return "";}
const char *pinsys_abi_header(void){return "X-Pinstant-ABI: 1.0\r\n";}
static int resolve(void *c,const char*h){(void)c;(void)h;return 1;}
static int resolved(void*c,int h,uint32_t*ip){(void)c;(void)h;*ip=htonl(INADDR_LOOPBACK);return 1;}
static void resolve_cancel(void*c,int h){(void)c;(void)h;}
static int connect_socket(void*c,uint32_t ip,uint16_t port,int tls,const char*h){(void)c;(void)h;assert(!tls);int fd=socket(AF_INET,SOCK_STREAM,0);assert(fd>=0);struct sockaddr_in a={.sin_family=AF_INET,.sin_port=htons(port),.sin_addr.s_addr=ip};int r=connect(fd,(void*)&a,sizeof a);if(r){close(fd);return -1;}fcntl(fd,F_SETFL,O_NONBLOCK);return fd;}
static int state_socket(void*c,int h){(void)c;(void)h;return HTTP_T_OPEN;}
static long send_socket(void*c,int h,const void*p,size_t n){(void)c;long r=send(h,p,n,MSG_NOSIGNAL);return r<0&&(errno==EAGAIN||errno==EWOULDBLOCK)?0:r;}
static long recv_socket(void*c,int h,void*p,size_t n){(void)c;long r=recv(h,p,n,0);return !r?HTTP_T_EOF:(r<0&&(errno==EAGAIN||errno==EWOULDBLOCK)?0:r);}
static void close_socket(void*c,int h,int abort){(void)c;(void)abort;close(h);}
static uint32_t now_socket(void*c){(void)c;return (uint32_t)tick;}
static int snapshot_reads;
static int snapshot_list(struct pin_suspend_entry *out,uint32_t max,uint32_t first){(void)first;snapshot_reads++;if(!strcmp(mode,"disk-suspended")||(!strcmp(mode,"suspend-at-commit")&&snapshot_reads>1)){assert(max);strcpy(out[0].id,target_id);return 1;}return 0;}
int main(int argc,char **argv)
{
 assert(argc==5);if(getenv("PIN_TEST_APP_ID"))target_id=getenv("PIN_TEST_APP_ID");if(getenv("PIN_TEST_STORE_ID"))store_id=getenv("PIN_TEST_STORE_ID");snprintf(root,sizeof root,"%s",argv[1]);mode=argv[2];origin_gone=!strcmp(mode,"changed-origin");snprintf(server_url,sizeof server_url,"%s",argv[3]);int expected=atoi(argv[4]);
 for(int i=0;i<64;i++)handles[i].fd=-1;
 abi.size=sizeof abi;abi.abi_major=1;abi.app_suspend_list=snapshot_list;abi.fs_open=h_open;abi.fs_read=h_read;abi.fs_write=h_write;abi.fs_seek=h_seek;abi.fs_sync=h_sync;abi.fs_close=h_close;abi.fs_stat=h_stat;abi.fs_readdir=h_dir;abi.fs_rename=h_rename;abi.fs_remove=h_remove;abi.fs_mkdir=h_mkdir;abi.fs_info=h_info;
 static const struct http_transport transport={0,resolve,resolved,resolve_cancel,connect_socket,state_socket,send_socket,recv_socket,close_socket,now_socket};http_set_transport(&transport);
 int paused=0,returned=0,paused_state=0,initial_version=pinsys_installed_version(target_id);
 assert(U.enabled==1); pin_shell_auto_games_idle(1); suspended=!strncmp(mode,"suspended-",10);
 if(!strcmp(mode,"disabled"))pin_shell_auto_games_set(0);
 if(!strcmp(mode,"not-idle"))pin_shell_auto_games_idle(0);
 for(int frame=0;frame<(!strcmp(target_id,"test.auto")?10000:60000);frame++){
    tick+=16;
    if(U.state==AS_STAGE&&!strcmp(mode,"origin-mid"))origin_gone=1;
    if(U.state==AS_STAGE&&!strcmp(mode,"disable-mid"))pin_shell_auto_games_set(0);
    if(!paused&&(!strncmp(mode,"launch-",7)||!strcmp(mode,"manual"))){
      int target=!strcmp(mode,"launch-check")?AS_DETAIL:!strcmp(mode,"launch-download")?AS_DOWNLOAD:AS_STAGE;
      if(U.state==target){paused_state=target;if(!strcmp(mode,"manual")){manual=1;ps_auto_manual();}else pin_shell_auto_games_pause();paused=1;assert(!U.request.running&&!U.stage&&U.fd<0);assert(pinsys_installed_version(target_id)==1);}
    }
    if(paused&&!returned&&frame>200){manual=0;pin_shell_auto_games_resume();returned=1;}
    if(manual)assert(ps_auto_manual_step()>=0);
    ps_auto_before_http();unsigned before=U.quota;http_poll();assert(before-U.quota<=4096);ps_auto_poll();
    if(expected>initial_version&&pinsys_installed_version(target_id)==expected)break;
    if(expected==1&&frame>1200&&!U.state)break;
    usleep(1000);
 }
 if(!strncmp(mode,"launch-",7)||!strcmp(mode,"manual"))assert(paused&&returned&&paused_state);
 if(!strcmp(mode,"success"))assert(origin_reads==2&&snapshot_reads==2);
 if(!strcmp(mode,"no-newer")||!strcmp(mode,"other-channel"))assert(!snapshot_reads);
 if(!strcmp(mode,"suspend-at-commit"))assert(snapshot_reads==2);
 pin_shell_auto_games_pause();recover();http_close_idle();if(!strcmp(target_id,"test.auto"))finish(expected);else{assert(pinsys_installed_version(target_id)==expected);for(int i=0;i<64;i++)assert(handles[i].fd==-1&&!handles[i].dir);printf("%s: real public pair installed v%d PASS\n",mode,expected);}return 0;
}
