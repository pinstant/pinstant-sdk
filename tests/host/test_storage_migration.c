/* Migration ABI guards and forwarding, without a real card. MIT. */
#include <assert.h>
#include <stddef.h>
#include <stdio.h>
#include <pinstant/pin_storage.h>
#include <pinstant/pin_shell.h>
const struct pin_abi *__pin_abi;
static int called;
static int plan(uint32_t f,struct pin_storage_migration *o) { assert(f==3);o->state=PIN_MIGRATION_READY;called++;return 7; }
static int start(uint64_t t,uint32_t f) {assert(t==0x123456789abcdef0ULL && f==3);called++;return PIN_E_ACCES;}
static int status(struct pin_storage_migration *o) {o->progress=375;called++;return 0;}
int main(void) {
 struct pin_abi a={0};struct pin_storage_migration o={.size=sizeof o};
 assert(sizeof o==216 && offsetof(struct pin_abi,storage_migration_plan)==16+8*146);
 assert(pin_shell_migration_plan(3,&o)==PIN_E_NOSYS);
 __pin_abi=&a;a.size=16+8*146;
 assert(pin_shell_migration_plan(3,&o)==PIN_E_NOSYS);
 assert(pin_shell_migration_start(1,3)==PIN_E_NOSYS);
 assert(pin_shell_migration_status(&o)==PIN_E_NOSYS);
 a.size=sizeof a;
 assert(pin_shell_migration_status(&o)==PIN_E_NOSYS); /* optional NULL entry */
 a.storage_migration_plan=plan;a.storage_migration_start=start;a.storage_migration_status=status;
 a.size=offsetof(struct pin_abi,storage_migration_plan)+sizeof a.storage_migration_plan-1;
 assert(pin_shell_migration_plan(3,&o)==PIN_E_NOSYS && called==0);
 a.size=sizeof a;
 assert(pin_shell_migration_plan(3,&o)==7 && o.state==PIN_MIGRATION_READY);
 assert(pin_shell_migration_start(0x123456789abcdef0ULL,3)==PIN_E_ACCES);
 assert(pin_shell_migration_status(&o)==0 && o.progress==375 && called==3);
 assert(pin_shell_migration_plan(0,0)==PIN_E_INVAL && pin_shell_migration_status(0)==PIN_E_INVAL);
 puts("migration bridge: rc12/truncated/null guards, layout, arguments and errors passed");
}
