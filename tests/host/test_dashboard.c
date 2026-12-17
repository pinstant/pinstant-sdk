// SPDX-License-Identifier: MIT
// Exercise the real shell download, package verification and selector on
// disposable system and game drives. No real console or credentials needed.
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include <assert.h>
#include <pinstant/pin_shell.h>
void host_abi_init(void);
void host_set_card(const char *);
void host_shell_abi_init(void);

int main(int argc, char **argv) {
    assert(argc == 4);
    host_abi_init();
    host_shell_abi_init();
    host_set_card(argv[1]);
    const char *id = argv[2];
    const char *mode = argv[3];
    assert(pin_shell_dashboard_select("../unknown") < 0);
    if (!strcmp(mode,"select")) return pin_shell_dashboard_select(id);
    pin_shell_store_browse("", "", "");
    DWORD start = GetTickCount();
    while (pin_shell_store_result_count()<1 && GetTickCount()-start<10000) {pin_shell_poll();Sleep(5);}
    assert(pin_shell_store_result_count()>=1);
    assert(pin_shell_dashboard_install(id)==0);
    struct pin_dl_status d={0};
    do {
        pin_shell_poll();
        pin_shell_download_status(id,&d);
        Sleep(5);
    } while(d.state<PIN_DL_DONE && GetTickCount()-start<40000);
    printf("dashboard download state %d %s\n",d.state,d.error);
    fflush(stdout);
    if(!strcmp(mode,"install")) assert(d.state==PIN_DL_DONE);
    else assert(d.state==PIN_DL_FAILED);
    return 0;
}
