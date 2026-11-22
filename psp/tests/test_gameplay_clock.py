"""Exercise gameplay timing against completed PSP display refreshes."""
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

int main(void)
{
    check_boundaries();
    check_steady_turn();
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


if __name__ == '__main__':
    unittest.main()
