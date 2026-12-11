/* Actual shell diagnostics on fake roots: the configured store address is the one shown. */
#define main unused_https_fixture_main
#include "https/test_https.c"
#undef main
#include <pinstant/pin_shell.h>
void host_shell_abi_init(void);
const char *ps_server_hostport(void);
void ps_set_server_ok(int);
uint64_t pin_time_us(void) { return __pin_abi->time_us(); }
static int account_bootstrap;
static int old_setting(const char *key,char *value,uint32_t cap)
{(void)key;if(account_bootstrap)return PIN_E_NOENT;return snprintf(value,cap,"http://bootstrap.example.invalid:8095");}
static void diagnostic(const char *want,const char *message)
{
    struct pin_shell_net_info net;pin_shell_net(&net);
    check(!strcmp(net.server,want)&&!strcmp(ps_server_hostport(),want),message);
}
int main(int argc,char **argv)
{
    if(argc!=3)return 2;
    account_bootstrap=!strcmp(argv[2],"account");
    printf("legacy bootstrap from %s\n",argv[2]);
    host_abi_init();host_shell_abi_init();host_set_card(argv[1]);
    ((struct pin_abi *)__pin_abi)->sys_setting_get=old_setting;
    const char *F="pinstant/system/stores.json";char sys[800];
    snprintf(sys,sizeof sys,"%s/pinstant/system",argv[1]);_putenv_s("PINHOST_SYS",sys);
    put_card_file(argv[1],F,"[{\"id\":\"887cfe62-9518-4f05-8fc5-dc844b2ead5e\",\"url\":\"http://store.example.invalid:8095\",\"account\":null}]");
    if(account_bootstrap)put_card_file(argv[1],"pinstant/account.json","{\"server\":\"http://bootstrap.example.invalid:8095\"}");
    diagnostic("store.example.invalid:8095","first shell init follows the configured default despite a stale bootstrap");
    struct pinsys_store store;pinsys_store_get(0,&store);
    check(!strcmp(store.url,"http://store.example.invalid:8095"),"the configured store address is used as it is");
    char *saved=card_file(argv[1],F,0);
    diagnostic("store.example.invalid:8095","repeated diagnostics stay on the configured store");
    char *after=card_file(argv[1],F,0);
    check(saved&&after&&!strcmp(saved,after),"diagnostics do not rewrite configured store bytes");free(saved);free(after);

    put_card_file(argv[1],F,"[{\"id\":\"custom-default\",\"url\":\"https://custom.invalid:9443/base/\",\"enabled\":false},{\"id\":\"other\",\"url\":\"http://other.invalid:8080\"}]");
    pinsys_init("http://bootstrap.example.invalid:8095");pinsys_store_use(1);
    diagnostic("custom.invalid:9443","custom configured default preserved even while another store is active");
    check(pinsys_store_active()==1,"diagnostics do not change the active store");
    pinsys_store_get(0,&store);check(!store.enabled&&!strcmp(store.url,"https://custom.invalid:9443/base"),"disabled custom default/origin unchanged");

    _putenv_s("PINHOST_SYS","");_putenv_s("PINHOST_NO_CARD","1");
    pinsys_init("http://bootstrap.example.invalid:8095");diagnostic("bootstrap.example.invalid:8095","unavailable roots retain honest bootstrap pending load");
    _putenv_s("PINHOST_NO_CARD","");_putenv_s("PINHOST_SYS",sys);
    put_card_file(argv[1],F,"[{\"id\":\"887cfe62-9518-4f05-8fc5-dc844b2ead5e\",\"url\":\"https://pinstant.ezmuze.co.uk\"}]");
    ps_set_server_ok(1);pinsys_poll();
    diagnostic("pinstant.ezmuze.co.uk","delayed store load refreshes displayed host");
    struct pin_shell_net_info net;pin_shell_net(&net);check(!net.server_ok,"URL change invalidates old reachability flag");
    check(host_open_sockets()==0&&host_open_resolves()==0,"diagnostic test performs no network requests");
    _putenv_s("PINHOST_SYS","");printf("%d checks, %d failed\n",checks,fails);return fails?1:0;
}
