"""Actual power handlers across two helper lifetimes, with mocked OS events.

Each translation unit has independent kernel-module static state. This checks
ownership and failure paths; PSP cache/electrical timing still needs hardware.
"""
from pathlib import Path
import shutil
import struct
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
HEADER = r'''
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define JGR_ME_HOST_TEST 1
#include "me_protocol.h"
typedef struct Handler {
 int size;const char *name;unsigned type_mask;
 int (*handler)(int,char*,void*,int*);struct Handler *next;
} PspSysEventHandler;
PspSysEventHandler *sceKernelReferSysEventHandler(void);
int sceKernelUnregisterSysEventHandler(PspSysEventHandler *);
int sceKernelRegisterSysEventHandler(PspSysEventHandler *);
void note_reset(void);void note_sleep(void);
'''
MODULE = r'''
#include "fixture.h"
static volatile JgrMeShared *control;
static void reset_core(void){note_reset();}
static void sleep_core(void){note_sleep();}
#include "POWER_PATH"
int PREFIX_open(JgrMeShared *m){
 control=m;int error=power_claim();if(error){control=0;return error;}
 /* The physical bootstrap is replaced by a no-op in this host fixture. */
 core_replaced=1;m->power_handoff=JGR_ME_POWER_REPLACED;reset_core();return 0;
}
int PREFIX_stop(void){return power_watch_step(0);}
int PREFIX_close(void){reset_core();control=0;return power_release();}
'''
DRIVER = r'''
#include "fixture.h"
static PspSysEventHandler sony={.name="SceMeRpc"},ark={.name="pspSysEvent"};
static PspSysEventHandler *head;
static int fail_register,fail_unregister,resets,sleeps;
PspSysEventHandler *sceKernelReferSysEventHandler(void){return head;}
int sceKernelUnregisterSysEventHandler(PspSysEventHandler *p){
 if(fail_unregister)return -11;
 PspSysEventHandler **it=&head;while(*it && *it!=p)it=&(*it)->next;
 if(!*it)return -12;*it=p->next;p->next=0;return 0;
}
int sceKernelRegisterSysEventHandler(PspSysEventHandler *p){
 if(fail_register && strcmp(p->name,"SceMeRpc")!=0)return -13;
 p->next=head;head=p;return 0;
}
void note_reset(void){resets++;}void note_sleep(void){sleeps++;}
int setup_open(JgrMeShared *);int setup_stop(void);int setup_close(void);
int game_open(JgrMeShared *);int game_stop(void);int game_close(void);
static void event(int id){
 for(PspSysEventHandler *p=head;p;p=p->next)if(p->handler)p->handler(id,0,0,0);
}
int main(int argc,char **argv){
 assert(argc==2);head=&sony;sony.next=&ark;
 JgrMeShared setup={0},game={0};
 if(!strcmp(argv[1],"unknown")){
  head=&ark;assert(game_open(&game)==-4);game.power_handoff=0xdeadbeef;
  assert(game_open(&game)==-4);game.power_handoff=JGR_ME_POWER_REPLACED;
  assert(game_open(&game)==-4);assert(!resets && head==&ark);return 0;
 }
 if(!strcmp(argv[1],"claim_failure")){
  fail_unregister=1;assert(setup_open(&setup)==-11 && head==&sony && !resets);
  fail_unregister=0;fail_register=1;assert(setup_open(&setup)==-13 && !resets && head==&sony);
  return 0;
 }
 if(!strcmp(argv[1],"prepared")){
  assert(!game_open(&game));game.stop=1;assert(!game_stop());assert(game.stopped);
  assert(!game_close() && head==&ark);return 0;
 }
 assert(!setup_open(&setup) && setup.power_handoff==JGR_ME_POWER_REPLACED);
 game.power_handoff=JGR_ME_POWER_RETIRED;
 assert(game_open(&game)==-4); /* a receipt cannot replace a live helper */
 event(0x4005);assert(setup.sleeping && setup.pause_done==setup.pause_req && sleeps==1);
 setup.stop=1;event(0x100000);assert(!setup_stop() && setup.stopped);
 fail_unregister=1;assert(setup_close()==-11 && head!=&ark);
 assert(game_open(&game)==-4);
 fail_unregister=0;assert(!setup_close() && head==&ark);
 memset(&setup,0xa5,sizeof setup); /* retired converter storage is unavailable */
 assert(!game_open(&game) && game.power_handoff==JGR_ME_POWER_REPLACED);
 event(0x4005);assert(game.sleeping && game.pause_done==game.pause_req && sleeps==2);
 event(0x10005);assert(sleeps==3);
 event(0x100000);game.stop=1;assert(!game_stop() && game.stopped);
 assert(!game_close() && head==&ark);return 0;
}
'''


class MeHandoff(unittest.TestCase):
    def test_shutdown_retains_handler_on_error_and_retries_unload(self):
        runtime = (ROOT / 'psp/src/me.c').read_text()
        start = runtime.index('int me_shutdown(void)\n{')
        end = runtime.index('\n}', start) + 2
        fixture = r'''
#include <assert.h>
#include <stddef.h>
static int module=11,module_stopped,ack,stop_result,hook_result,unload_result;
static int stops,unloads;
static int me_stop(void){return ack;}
static int sceKernelStopModule(int id,int size,void *arg,int *status,void *opts)
{assert(id==11);++stops;*status=hook_result;return stop_result;}
static int sceKernelUnloadModule(int id){assert(id==11);++unloads;return unload_result;}
static void me_boot_log(const char *event,int a,int b){}
static void me_boot_log_flush(void){}
'''
        checks = r'''
int main(void){
    hook_result=-7;
    assert(!me_shutdown() && module==11 && unloads==0);
    ack=1;
    assert(me_shutdown() && module==11 && unloads==0);
    hook_result=0;stop_result=-8;
    assert(me_shutdown() && module==11 && unloads==0);
    stop_result=0;unload_result=-9;ack=0;
    assert(me_shutdown() && module_stopped && module==11 && stops==4 && unloads==1);
    unload_result=0;
    assert(me_shutdown() && module==-1 && !module_stopped && stops==4 && unloads==2);
}
'''
        with tempfile.TemporaryDirectory(prefix='jgr-me-stop-') as tmp:
            test = Path(tmp) / 'stop.c'
            test.write_text(fixture + runtime[start:end] + checks)
            subprocess.run(['cc', '-std=c99', str(test), '-o', str(test.with_suffix(''))], check=True)
            subprocess.run([str(test.with_suffix(''))], check=True)

    @unittest.skipUnless(shutil.which('psp-gcc'), 'PSP toolchain required to inspect the compiled helper')
    def test_compiled_helper_exports_its_stop_callback(self):
        # A C symbol in the ELF does not make it an entry in the PSP loader's
        # syslib table. Check the stripped PRX that the game actually loads.
        with tempfile.TemporaryDirectory(prefix='jgr-me-exports-') as tmp:
            psp = Path(tmp) / 'psp'
            helper = psp / 'tools/meprx'
            shutil.copytree(ROOT / 'psp/tools/meprx', helper,
                            ignore=shutil.ignore_patterns('*.o', '*.elf', '*.prx'))
            src = psp / 'src'
            src.mkdir()
            for header in (ROOT / 'psp/src').glob('me_*.h'):
                shutil.copyfile(header, src / header.name)
            subprocess.run(['make', '-C', str(helper)], check=True, capture_output=True)
            def section(name):
                path = Path(tmp) / name
                subprocess.run(['psp-objcopy', '-O', 'binary', '-j', name,
                                str(helper / 'jgr_me.prx'), str(path)], check=True)
                return path.read_bytes()
            name, version, flags, words, variables, functions, pointer = struct.unpack('<IHHBBHI', section('.lib.ent'))
            self.assertEqual((name, flags, words, variables, functions), (0, 0x8000, 4, 1, 2))
            symbols = subprocess.check_output(['psp-nm', '--format=posix', str(helper / 'jgr_me.elf')], text=True)
            values = {parts[0]: int(parts[2], 16) for line in symbols.splitlines()
                      if len(parts := line.split()) >= 3}
            self.assertEqual(pointer, values['__syslib_exports'])
            table = struct.unpack_from('<6I', section('.rodata.sceResident'))
            self.assertEqual(table, (0xd632acdb, 0xcee8593c, 0xf01d73a7, values['module_start'],
                                     values['module_stop'], values['module_info']))

    def test_two_helper_lifetimes_power_events_and_failures(self):
        with tempfile.TemporaryDirectory(prefix='jgr-me-handoff-') as tmp:
            d = Path(tmp)
            (d/'fixture.h').write_text(HEADER)
            power = str(ROOT/'psp/tools/meprx/power.inc')
            for name in ('setup', 'game'):
                (d/(name+'.c')).write_text(MODULE.replace('POWER_PATH', power).replace('PREFIX', name))
            (d/'driver.c').write_text(DRIVER)
            subprocess.run(['cc', '-std=c99', '-Wall', '-Wextra', '-Werror', '-O1', '-g',
                            '-fsanitize=address,undefined', '-I'+str(ROOT/'psp/src'),
                            str(d/'setup.c'), str(d/'game.c'), str(d/'driver.c'), '-o', str(d/'test')], check=True)
            for case in ('prepared', 'handoff', 'unknown', 'claim_failure'):
                with self.subTest(case=case):
                    subprocess.run([str(d/'test'), case], check=True)


if __name__ == '__main__':
    unittest.main()
