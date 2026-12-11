"""Exercise the real shell launch wrapper when a nested app returns normally."""
from pathlib import Path
import subprocess,tempfile
r=Path(__file__).resolve().parents[2]; s=(r/'runtime/libpinshell/shell_core.c').read_text()
a=s.index('int pin_shell_launch(const char *id)'); b=s.index('int pin_shell_last_run',a)
pre=r'''
#include <assert.h>
#include <stdio.h>
#include <string.h>
enum { PSA_E_INVAL=-1,PSA_E_NOENT=-2,PSA_E_NOSYS=-3,PSA_E_BUSY=-4,PSA_E_ACCES=-5 };
static int ps_in_job,job_inbox,apps_dirty,result,calls,recorded;
static char launch_err[180];
static void ps_init(void){}
static void record_last_played(const char *id){assert(id&&*id);recorded++;}
static int psa_app_launch(const char *id){assert(id&&*id);calls++;return result;}
'''
post=r'''
int main(void){
 assert(pin_shell_launch(0)==PSA_E_INVAL && calls==0);
 job_inbox=1;assert(pin_shell_launch("modal")==PSA_E_BUSY && calls==0);job_inbox=0;
 result=0;assert(pin_shell_launch("modal")==0 && !pin_shell_launch_error()[0] && apps_dirty && recorded==1 && calls==1);
 apps_dirty=0;result=PSA_E_NOENT;assert(pin_shell_launch("missing")==PSA_E_NOENT && *pin_shell_launch_error() && apps_dirty);
 result=19;assert(pin_shell_launch("bad")==PSA_E_INVAL && *pin_shell_launch_error());
 puts("modal launch: normal close returns success; busy, invalid and missing still report failure");
}
'''
with tempfile.TemporaryDirectory(prefix='modal-launch-') as d:
 p=Path(d)/'test.c';e=Path(d)/'test.exe';p.write_text(pre+s[a:b]+post)
 subprocess.run(['clang','-std=c11','-Wall','-Wextra','-Werror',str(p),'-o',str(e)],check=True)
 subprocess.run([str(e)],check=True)
