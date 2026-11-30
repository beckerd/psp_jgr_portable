"""Run the shipping chapter-card branch with unavailable/recovered font owners."""
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


class MenuHandoffTests(unittest.TestCase):
    def test_chapter_missing_font_return_and_normal_completion(self):
        main = (ROOT / 'psp/src/main.c').read_text()
        start = main.index('        if(state==16) { /* Original a01')
        end = main.index('        if (state == 1 || state == 0) garage_bgm', start)
        branch = main[start:end]
        prefix = r'''
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "chapter_card.h"
#include "save_prompt.h"
static ChapterCard chapter_card;
static int state,gframe,frames,chapter_checked,chapter_wide_owned,garagetest,rivalroutetest;
static int ready,load_result,loads,frees,fallback_draws;
static unsigned pressed;
static float dt=1.f/30.f;
#define PSP_CTRL_CIRCLE 2u
#define GCOLOR(...) 0u
#define gfx_begin() ((void)0)
#define gfx_clear(...) ((void)0)
#define gfx_mode2d() ((void)0)
#define gfx_quad(...) ((void)0)
#define gfx_end() ((void)0)
#define playback_display_tick(now) ((void)0)
#define runtime_log(...) ((void)0)
#define dump_shot(...) ((void)0)
static int font_real_wide_ready(void){return ready;}
static int font_real_load_wide(const char *path)
{assert(!strcmp(path,"fontwide.bin"));loads++;if(!load_result)ready=1;return load_result;}
static void font_real_free_wide(void){assert(ready);ready=0;frees++;}
static const char *garage_ui_chapter(int chapter){assert(chapter==2);return "Chapter 3";}
static float font_real_source_width(const char *text){return (float)strlen(text)*8;}
static void font_real_draw_xy(float x,float y,float sx,float sy,unsigned color,const char *text)
{(void)x;(void)y;(void)sx;(void)sy;(void)color;assert(ready && text);}
static void font_draw_center(int x,int y,int scale,unsigned color,const char *text)
{(void)x;(void)y;(void)scale;(void)color;assert(!ready);assert(strstr(text,"O: RETURN"));fallback_draws++;}
static void frame(void){for(int once=0;once<1;once++){
'''
        suffix = r'''
}}
static void reset(int font_ready)
{
    chapter_card_begin(&chapter_card,2);state=16;gframe=99;chapter_checked=1;
    frames=chapter_wide_owned=garagetest=rivalroutetest=loads=frees=fallback_draws=pressed=0;
    ready=font_ready;load_result=-1;
}
static void finish(void)
{for(int i=0;i<200 && state==16;i++)frame();assert(state==3 && gframe==0 && chapter_card.done && chapter_checked==1);}
int main(void)
{
    reset(0);for(int i=0;i<100;i++)frame();
    assert(state==16 && !chapter_card.done && chapter_card.phase==0 && loads==100 && fallback_draws==100 && !frees);
    pressed=PSP_CTRL_CIRCLE;frame();
    assert(state==3 && gframe==0 && chapter_checked==1 && !chapter_wide_owned && !frees);
    reset(0);load_result=0;finish();assert(loads==1 && frees==1 && !chapter_wide_owned && !fallback_draws);
    reset(1);pressed=PSP_CTRL_CIRCLE;frame();assert(state==16);finish();assert(!loads && !frees && ready);
    reset(0);for(int i=0;i<20;i++)frame();load_result=0;finish();assert(loads==21 && frees==1 && fallback_draws==20);
    SavePrompt save;
    save_prompt_init(&save);assert(save_prompt_step(&save,4,0,0)==12);
    save_prompt_init(&save);assert(save_prompt_step(&save,8,0,0)==12);
    save_prompt_init(&save);assert(!save_prompt_step(&save,2,0,0) && save.yes);
    assert(!save_prompt_step(&save,0x40,0,0) && !save.yes);assert(save_prompt_step(&save,4,0,0)==5);
    assert(save_prompt_step(&save,0x80,0,0)==5); /* retired choice is stable */
    save_prompt_init(&save);assert(!save_prompt_step(&save,0,8,.6f) && !save.yes);
    assert(!save_prompt_step(&save,0,8,.9f) && !save.yes);assert(save_prompt_step(&save,8,0,0)==5);
    puts("chapter fallback, retry, borrowed/owned completion and save choices passed");return 0;
}
'''
        with tempfile.TemporaryDirectory(prefix='jgr-menu-handoffs-') as tmp:
            source = Path(tmp) / 'menu.c'
            executable = Path(tmp) / 'menu'
            source.write_text(prefix + branch + suffix)
            subprocess.run(['cc', '-std=c11', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                            '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                            '-Ipsp/src', str(source), '-o', str(executable)],
                           cwd=ROOT, check=True)
            result = subprocess.run([str(executable)], capture_output=True, text=True, timeout=30)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertIn('save choices passed', result.stdout)


if __name__ == '__main__':
    unittest.main()
