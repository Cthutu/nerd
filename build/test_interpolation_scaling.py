#!/usr/bin/env python3
"""Check that lexing many interpolated strings uses memory linear in source size.

Regression: each text chunk of an interpolated string used to reserve scratch
space for the rest of the file, so a large source with many `$"..."` strings
exhausted the lexer's 4 GB string arena ("Arena overflow"). The generated
program here has about 36,000 text chunks in roughly 750 KB of source, which
needed far more than 4 GB before the fix.
"""
import argparse
import os
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument('--nerd', type=Path, default=ROOT / '_bin/nerd-debug')
    parser.add_argument('--strings', type=int, default=12000,
                        help='Number of interpolated strings to generate')
    args = parser.parse_args()
    nerd = args.nerd.resolve()
    with tempfile.TemporaryDirectory(prefix='nerd-interpolation-scaling-') as directory:
        work = Path(directory)
        # Spread the strings over small functions so only lexing grows.
        lines = []
        per_function = 100
        functions = (args.strings + per_function - 1) // per_function
        for f in range(functions):
            lines.append(f'part{f} :: fn (value: i32) {{')
            for i in range(per_function):
                lines.append(f'    prn($"line {f}.{i} has value {{value}} and twice {{value * 2}}")')
            lines.append('}')
            lines.append('')
        lines.append('main :: fn () {')
        lines += [f'    part{f}({f})' for f in range(functions)]
        lines.append('}')
        source = work / 'many.n'
        source.write_text('\n'.join(lines) + '\n', encoding='utf-8')
        env = dict(os.environ, NERD_LIB_PATH=str(ROOT / 'mods'))
        result = subprocess.run([str(nerd), 'check', str(source)], env=env,
                                capture_output=True, text=True, encoding='utf-8',
                                timeout=300)
        assert result.returncode == 0, (result.stdout, result.stderr)
        size = source.stat().st_size
        print(f'[PASS] {functions * per_function} interpolated strings in {size // 1024} KB '
              'lex within the string arena', flush=True)


if __name__ == '__main__':
    main()
