"""Exercise gameplay, movie and talking-scene timing against completed PSP
display refreshes."""
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
DRIVER = r'''
#include <assert.h>
#include <limits.h>
#include <math.h>
#include "gameplay_clock.h"

static const float tick = 1.f / 30.f;

static void check_boundaries(void)
{
    GameplayClock clock = {0};
    const float wall = .027f;
    assert(gameplay_clock_step(&clock, 120, 1, wall) == wall);
    assert(gameplay_clock_step(&clock, 122, 1, wall) == tick);
    assert(fabsf(gameplay_clock_step(&clock, 125, 1, wall) - .05f) < 1e-7f);
    assert(gameplay_clock_step(&clock, 129, 1, wall) == 2.f * tick);
    assert(gameplay_clock_step(&clock, 729, 1, wall) == .1f);
    assert(gameplay_clock_step(&clock, 729, 1, wall) == wall);
    assert(gameplay_clock_step(&clock, 731, 1, wall) == wall);
    assert(gameplay_clock_step(&clock, 733, 1, wall) == tick);

    assert(gameplay_clock_step(&clock, 735, 0, wall) == wall);
    /* The first live frame cannot charge time spent loading pause assets. */
    assert(gameplay_clock_step(&clock, UINT_MAX - 1, 1, .1f) == tick);
    assert(gameplay_clock_step(&clock, 0, 1, wall) == tick);
}

static unsigned advance(float *remainder, float dt)
{
    unsigned ticks = 0;
    *remainder += dt;
    while (*remainder >= tick) {
        *remainder -= tick;
        ++ticks;
    }
    return ticks;
}

static void check_steady_turn(void)
{
    GameplayClock clock = {0};
    float display_remainder = 0.f, wall_remainder = 0.f;
    unsigned repeated = 0, doubled = 0;
    gameplay_clock_step(&clock, 100, 1, tick);
    for (unsigned frame = 1; frame <= 60; ++frame) {
        /* Both frames span two refreshes, but their CPU samples straddle
           the simulation tick boundary. Each tick publishes a camera pose. */
        float wall = frame % 2 ? .033f : .033667f;
        unsigned wall_ticks = advance(&wall_remainder, wall);
        repeated += wall_ticks == 0;
        doubled += wall_ticks == 2;
        float dt = gameplay_clock_step(&clock, 100 + 2 * frame, 1, wall);
        assert(advance(&display_remainder, dt) == 1);
    }
    assert(repeated == 30 && doubled == 30);
}

/* A movie or a talking scene on the PSP's 59.94 Hz display, presented every
   second refresh. The system clock is sampled at the loop top, after the time
   the frame took to draw, so the sample moves by up to a millisecond around
   the presentation. Its seconds also run 0.1 percent ahead of the refresh
   count, so a 30 Hz step fed with it crosses a tick boundary about every
   thousand frames, and near each crossing repeats one frame and doubles the
   next. Counting refreshes gives every frame exactly one step. */
static void check_playback(void)
{
    const double refresh = 1e6 / 59.9400599;
    GameplayClock clock = {0};
    float display_remainder = 0.f, wall_remainder = 0.f;
    unsigned repeated = 0, doubled = 0, seed = 1, previous = 9500;
    gameplay_clock_step(&clock, 1000, 1, tick);
    for (unsigned frame = 1; frame <= 18000; ++frame) {   /* ten minutes */
        seed = seed * 1664525u + 1013904223u;
        unsigned sample = (unsigned)(frame * 2 * refresh) + 9000u + (seed >> 8) % 1001u;
        float wall = (sample - previous) * 1e-6f;
        previous = sample;
        unsigned wall_ticks = advance(&wall_remainder, wall);
        assert(wall_ticks <= 2);
        repeated += wall_ticks == 0;
        doubled += wall_ticks == 2;
        float dt = gameplay_clock_step(&clock, 1000 + 2 * frame, 1, wall);
        assert(advance(&display_remainder, dt) == 1);
    }
    /* Seventeen doubled steps are the drift alone; the rest is the jitter. */
    assert(repeated > 40 && doubled == repeated + 17);
}

int main(void)
{
    check_boundaries();
    check_steady_turn();
    check_playback();
    return 0;
}
'''


class GameplayClockTest(unittest.TestCase):
    def test_refresh_boundaries_and_steady_turn(self):
        with tempfile.TemporaryDirectory(prefix='jgr-gameplay-clock-') as folder:
            source, binary = Path(folder) / 'clock.c', Path(folder) / 'clock'
            source.write_text(DRIVER)
            subprocess.run(['cc', '-std=c99', '-O2', '-Wall', '-Wextra', '-Werror',
                            '-I', str(ROOT / 'psp/src'), str(source), '-lm',
                            '-o', str(binary)], check=True)
            subprocess.run([binary], check=True)

    def test_movies_and_talking_scenes_count_refreshes(self):
        # One clock for everything stepped at 30 Hz behind the pacer: play, a
        # movie (state 15) and a talking scene. Fixtures keep their own time.
        main = (ROOT / 'psp/src/main.c').read_text()
        step = 'dt = gfx_gameplay_elapsed(&L.gameplay_clock,live_gameplay || paced_playback,dt);'
        self.assertEqual(main.count(step), 1)
        self.assertEqual(main.count('gfx_gameplay_elapsed('), 1)
        paced = main[main.index('int paced_playback ='):main.index(step)]
        self.assertTrue(paced.startswith('int paced_playback = vsync && !freeze && !autopilot &&'))
        self.assertIn('(state==15 || (state==1 && L.loaded && gamemode && !title_mode && !L.pause.active &&', paced)
        self.assertIn('sceneplay_blocks_gameplay(&L.scene)));', paced)
        # The sample the clock replaces is the loop's own, taken once.
        self.assertLess(main.index('unsigned t0 = sceKernelGetSystemTimeLow(); float dt = (t0 - t_prev) * 1e-6f;'),
                        main.index('int paced_playback ='))


if __name__ == '__main__':
    unittest.main()
