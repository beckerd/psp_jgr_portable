#!/usr/bin/env python3
"""Prepare Grind sign geometry and fixed colors on the computer, with render checks.

Uses the C renderer, exact source sine ROM and source frame-zero lighting.
Runtime animation changes positions and UV offsets only. All source models
and textures are supplied locally; no game data is embedded.
"""
import argparse
import os
from pathlib import Path
import subprocess
import sys
import json
from grind_sign_optimize import optimize


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--assets', type=Path, required=True)
    parser.add_argument('--out', type=Path, required=True)
    args = parser.parse_args()
    root = Path(__file__).resolve().parents[2]
    assets, output = args.assets.resolve(), args.out.resolve()
    for name in ('grind_signs.jgc', 'grind_signs.bin', 'source_data_player_fsca.jsd'):
        if not (assets / name).is_file():
            parser.error(f'missing prepared asset: {assets / name}')
    output.parent.mkdir(parents=True, exist_ok=True)
    temporary = output.with_name(output.name + '.tmp')
    env = dict(os.environ, JGR_TEST_ASSETS=str(assets), JGR_GSP_OUTPUT=str(temporary))
    try:
        subprocess.run([sys.executable, '-m', 'unittest',
            'psp.tests.test_render_batching.RenderBatchingTests.test_grind_static_world_geometry_and_animation'],
            cwd=root, env=env, check=True)
        prepared, report = optimize(temporary.read_bytes(), (assets / 'grind_signs.jgc').read_bytes())
        temporary.write_bytes(prepared)
        env['JGR_TEST_GRIND_GSP'] = str(temporary)
        subprocess.run([sys.executable, '-m', 'unittest',
            'psp.tests.test_render_batching.RenderBatchingTests.test_optimized_grind_sign_cache_all_motion_bounds'],
            cwd=root, env=env, check=True)
        output.with_suffix('.report.json').write_text(json.dumps(report, indent=2) + '\n')
        temporary.replace(output)
    finally:
        temporary.unlink(missing_ok=True)
    print(f'Prepared and verified: {output} ({output.stat().st_size} bytes)')


if __name__ == '__main__':
    main()
