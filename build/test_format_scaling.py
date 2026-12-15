#!/usr/bin/env python3
"""Check that formatting stays close to linear in the size of an impl block.

Comment lookups once counted lines from the file start and statement ownership
rescanned every earlier node, so a large impl whose methods hold comments and
nested blocks took minutes. Formatting four times the methods must cost far
less than the sixteen-fold (quadratic) growth, and the output must be stable.
"""
import argparse
import os
from pathlib import Path
import subprocess
import tempfile
import time

ROOT = Path(__file__).resolve().parents[1]


def source(methods: int) -> str:
    text = 'S :: plex {\n    x i32\n}\n\nimpl S {\n'
    for index in range(methods):
        text += (f'    f{index} :: fn (self: ^Self) {{\n'
                 '        -- A leading comment.\n'
                 '        on self.x == 1 => {\n'
                 '            self.x = 2 -- A trailing comment.\n'
                 '        }\n'
                 '        for self.x < 3 {\n'
                 '            self.x += 1\n'
                 '        }\n'
                 '    }\n\n')
    return text + '}\n'


def format_seconds(nerd: Path, path: Path, methods: int) -> float:
    path.write_text(source(methods), encoding='utf-8')
    env = dict(os.environ, NERD_LIB_PATH=str(ROOT / 'mods'))
    started = time.perf_counter()
    result = subprocess.run([str(nerd), 'format', str(path)], env=env,
                            capture_output=True, text=True, encoding='utf-8', timeout=300)
    elapsed = time.perf_counter() - started
    assert result.returncode == 0, (result.stdout, result.stderr)
    formatted = path.read_text(encoding='utf-8')
    again = subprocess.run([str(nerd), 'format', str(path)], env=env,
                           capture_output=True, text=True, encoding='utf-8', timeout=300)
    assert again.returncode == 0, (again.stdout, again.stderr)
    assert path.read_text(encoding='utf-8') == formatted, 'Formatting is not stable'
    return elapsed


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--nerd', type=Path, default=ROOT / '_bin/nerd-debug')
    parser.add_argument('--methods', type=int, default=400,
                        help='Methods in the smaller impl; the larger has four times as many')
    args = parser.parse_args()
    nerd = args.nerd.resolve()
    with tempfile.TemporaryDirectory(prefix='nerd-format-scaling-') as directory:
        path = Path(directory) / 'scaling.n'
        small = format_seconds(nerd, path, args.methods)
        large = format_seconds(nerd, path, args.methods * 4)
        # Process start-up dominates tiny runs; compare from a small floor.
        ratio = large / max(small, 0.05)
        assert ratio < 12, f'{args.methods * 4} methods took {large:.2f}s, {ratio:.1f}x {small:.2f}s'
        print(f'[PASS] impl formatting scales: {args.methods} methods {small:.2f}s, '
              f'{args.methods * 4} methods {large:.2f}s', flush=True)


if __name__ == '__main__':
    main()
