#!/usr/bin/env python3
"""Transient compiler display: native console/PTY lifecycle and CLI streams."""
import argparse
import os
from pathlib import Path
import shlex
import subprocess
import tempfile
import time

ROOT = Path(__file__).resolve().parents[1]


def probe(binary, folder, scenario, extra_env=None, child_command=None):
    env = os.environ.copy()
    for key in ('CI', 'NERD_PROGRESS', 'NO_COLOR', 'NERD_PROFILE', 'NERD_MEMORY_PROFILE'):
        env.pop(key, None)
    env['TERM'] = 'xterm-256color'
    env.update(extra_env or {})
    report = folder / (scenario + '.txt')
    command = [str(binary), scenario, str(report)]
    if child_command:
        command.append(subprocess.list2cmdline(child_command) if os.name == 'nt'
                       else shlex.join(child_command))
    if os.name == 'nt':
        startup = subprocess.STARTUPINFO()
        startup.dwFlags |= subprocess.STARTF_USESHOWWINDOW
        startup.wShowWindow = 0
        result = subprocess.run(command, env=env, timeout=20,
                                creationflags=subprocess.CREATE_NEW_CONSOLE,
                                startupinfo=startup)
        assert result.returncode == 0, (scenario, result.returncode)
        return report.read_text()
    import errno
    import fcntl
    import pty
    import select
    import signal
    import struct
    import termios
    master, slave = pty.openpty()
    fcntl.ioctl(slave, termios.TIOCSWINSZ, struct.pack('HHHH', 25, 80, 0, 0))
    process = subprocess.Popen(command, stderr=slave, stdout=slave, env=env)
    os.close(slave)
    output = bytearray()
    deadline = time.monotonic() + 20
    signalled = False
    try:
        while time.monotonic() < deadline:
            if scenario == 'interrupt' and b'[o-o]' in output and not signalled:
                process.send_signal(signal.SIGINT)
                signalled = True
            ready, _, _ = select.select([master], [], [], .1)
            if ready:
                try:
                    part = os.read(master, 65536)
                except OSError as error:
                    if error.errno == errno.EIO:
                        break
                    raise
                if not part:
                    break
                output.extend(part)
            elif process.poll() is not None:
                break
        result = process.wait(timeout=2)
        assert result == (-signal.SIGINT if scenario == 'interrupt' else 0), result
    finally:
        if process.poll() is None:
            process.kill()
            process.wait()
        os.close(master)
    return output.decode('utf-8', errors='replace')


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--nerd', type=Path, required=True)
    args = parser.parse_args()
    compiler = args.nerd.resolve()
    with tempfile.TemporaryDirectory(prefix='nerd-progress-') as directory:
        folder = Path(directory)
        binary = folder / ('progress.exe' if os.name == 'nt' else 'progress')
        command = shlex.split(os.environ.get('CC', 'clang')) + [
            '-std=c23', '-D_GNU_SOURCE', '-D_CRT_SECURE_NO_WARNINGS',
            '-I' + str(ROOT / 'src'), '-O1',
            '-Wall', '-Wextra', '-Werror',
            str(ROOT / 'tests/core/build-progress.c'),
            str(ROOT / 'src/compiler/build/progress.c'),
            *map(str, sorted((ROOT / 'src/core').glob('*.c'))), '-o', str(binary)]
        if os.name != 'nt':
            command += ['-pthread']
        subprocess.run(command, check=True, cwd=ROOT)
        for scenario in ('success', 'diagnostic', 'resize'):
            output = probe(binary, folder, scenario)
            assert '[o-o] nerd' in output, (scenario, output)
            assert 'project/main.n' in output, output
            assert 'parse 400' in output and '1/2 LLVM modules' in output, output
            assert 'bad?[2J?module-b.n' in output, output
            if os.name == 'nt':
                ended = output.split('ended cursor=')[1].split('\n', 1)
                assert ended[0] == ('0,1' if scenario == 'diagnostic' else '0,0'), ended
                assert '[o-o]' not in ended[1] and 'module-b.n' not in ended[1], ended
                if scenario == 'diagnostic':
                    assert 'diagnostic must survive' in ended[1], ended
            else:
                assert output.endswith('\r\x1b[J') or scenario == 'diagnostic', output
                if scenario == 'diagnostic':
                    tail = output.split('diagnostic must survive', 1)[1]
                    assert '[o-o]' not in tail and '\x1b[2K' not in tail, tail
        for env in ({'NERD_PROGRESS': '0'}, {'CI': '1'}, {'TERM': 'dumb'}):
            assert '[o-o]' not in probe(binary, folder, 'disabled', env)
        assert '[o-o]' not in probe(binary, folder, 'fast')
        if os.name != 'nt':
            output = probe(binary, folder, 'interrupt')
            assert output.endswith('\r\x1b[J'), output
        source = folder / 'main.n'
        source.write_text('main :: fn () { prn("hello") }\n')
        env = os.environ.copy()
        env['NERD_LIB_PATH'] = str(ROOT / 'mods')
        tool = folder / ('opt.exe' if os.name == 'nt' else 'opt')
        subprocess.run(shlex.split(os.environ.get('CC', 'clang')) + [
            '-std=c23', '-D_POSIX_C_SOURCE=200809L', '-D_CRT_SECURE_NO_WARNINGS',
            str(ROOT / 'tests/core/progress-tool.c'), '-o', str(tool)], check=True)
        terminal_env = {'NERD_LIB_PATH': str(ROOT / 'mods'),
                        'PATH': str(folder) + os.pathsep + env['PATH']}
        child_command = [str(compiler), 'build', '--release', '--jobs', '4',
                         '-o', str(folder / 'terminal-app'), str(source)]
        for fail in (False, True):
            settings = dict(terminal_env)
            if fail:
                settings['NERD_PROGRESS_TOOL_FAIL'] = '1'
            output = probe(binary, folder, 'compiler', settings, child_command)
            assert '[o-o] nerd' in output and 'optimise (opt)' in output, output
            if os.name == 'nt':
                ended = output.split('ended cursor=')[1]
                assert '[o-o]' not in ended, ended
                assert ('exit=1' if fail else 'exit=0') in ended, ended
                if fail:
                    assert 'synthetic opt failure' in ended, ended
                else:
                    assert ended.startswith('0,0\n'), ended
            elif fail:
                assert 'synthetic opt failure' in output, output
            else:
                assert output.endswith('\r\x1b[J'), output
        for arguments, expected in [(['check'], b''), (['run'], b'hello\n'),
                                    (['build', '--jobs', '4', '-o', str(folder / 'app')], b'')]:
            result = subprocess.run([str(compiler), *arguments, str(source)],
                                    capture_output=True, env=env, timeout=60)
            assert result.returncode == 0, result.stderr
            assert result.stdout.replace(b'\r\n', b'\n') == expected, result.stdout
            assert result.stderr == b'', result.stderr
        source.write_text('main :: fn () { unknown_name() }\n')
        result = subprocess.run([str(compiler), 'check', str(source)],
                                capture_output=True, env=env, timeout=60)
        assert result.returncode != 0 and b'unknown_name' in result.stderr, result
        assert b'[o-o]' not in result.stderr
    print('Build progress: terminal cleanup, diagnostics, counters, resizing and quiet CLI passed')


if __name__ == '__main__':
    main()
