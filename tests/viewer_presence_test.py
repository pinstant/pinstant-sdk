"""Compile the production hello encoder and address-change check with host stubs."""
from pathlib import Path
import subprocess

root = Path(__file__).resolve().parents[1]
src = (root / "runtime/libpinshell/shell_web.c").read_text()
hello = src[src.index("static char *hello_json(void)"):src.index("static int is_final(")]
check = src[src.index("    if (now >= W.viewer_check_at)"):src.index("    // the long-poll", src.index("void ps_web_poll"))]
code = r'''
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
struct {char viewer_origin[64];uint64_t viewer_check_at;int hello_due;} W;
struct pin_app_info {char type[16],id[128];int version;};
struct pin_remote_info {int enabled,listening,port;char ip[16];};
static struct pin_remote_info info={1,1,7800,"192.168.0.10"};
static void pin_shell_remote(struct pin_remote_info*r){*r=info;}
static int pin_shell_app_count(void){return 0;}
static int pin_shell_app_get(int i,struct pin_app_info*a){(void)i;(void)a;return -1;}
static void pinsys_console_abi(uint32_t*a,uint32_t*b){*a=1;*b=0;}
static const char*psa_self_id(void){return "org.pinstant.dashboard";}
static int pinsys_game_origin(const char*id){(void)id;return 0;} /* everything came from the default store */
'''+hello+'\nstatic void check(uint64_t now){\n'+check+'\n}\n'+r'''
int main(void){
 check(1);assert(W.hello_due&&!strcmp(W.viewer_origin,"http://192.168.0.10:7800"));
 char*b=hello_json();assert(strstr(b,"\"viewer_origin\":\"http://192.168.0.10:7800\"")&&strstr(b,"\"installed\":[]"));free(b);
 W.hello_due=0;check(5001);assert(!W.hello_due);
 strcpy(info.ip,"192.168.0.11");check(10001);assert(W.hello_due&&strstr(W.viewer_origin,".11:"));
 W.hello_due=0;info.enabled=0;check(15001);assert(W.hello_due&&!W.viewer_origin[0]);
 b=hello_json();assert(strstr(b,"\"viewer_origin\":\"\""));free(b);
 info.enabled=1;info.listening=0;check(20001);assert(!W.viewer_origin[0]);
 puts("PASS production viewer presence: LAN URL, IP changes, listener/setting disable, legacy installed metadata");
}
'''
out = root / "build/viewer-presence"
out.mkdir(parents=True, exist_ok=True)
(out / "test.c").write_text(code)
exe = out / "test.exe"
subprocess.run(["clang", "-Wall", "-Wextra", "-Werror", "-D_CRT_SECURE_NO_WARNINGS", str(out / "test.c"), "-o", str(exe)], check=True)
subprocess.run([str(exe)], check=True)
