"""Exercise staged native launcher candidates; no console/network actions.

Run with Python on Windows and Linux after installing that host's pinned bundle.
Only the private tools/native host directory is temporarily renamed for failure tests.
"""
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

SDK = Path(__file__).resolve().parents[2]
WINDOWS = os.name == 'nt'
HOST = 'windows-x86_64' if WINDOWS else 'linux-x86_64-musl'


def run(tool, *args, env=None, cwd=None, expected=0):
    launcher = SDK / 'tools' / (tool + '.cmd' if WINDOWS else 'bin/' + tool)
    command = [str(launcher), *map(str, args)]
    if WINDOWS:
        # cmd quoting differs from the MSVCRT argv quoting used by Popen lists.
        command = '"' + os.environ['COMSPEC'] + '" /d /s /c "' + subprocess.list2cmdline(command) + '"'
    settings = os.environ.copy()
    for name in ('PIN_PY', 'PIN_REQUIRE_NATIVE', 'PINSTANT_SDK', 'PIN_PYTHON'):
        settings.pop(name, None)
    settings.update(env or {})
    result = subprocess.run(command, cwd=cwd, env=settings, capture_output=True,
                            text=True, encoding='utf-8', errors='replace')
    assert result.returncode == expected, (command, result.returncode, result.stdout, result.stderr)
    return result.stdout + result.stderr


def main():
    for tool in ('pin', 'pinctl', 'pinpub'):
        assert 'usage:' in run(tool, '--help', env={'PIN_PYTHON': '/missing/python'}).lower()
        assert 'usage:' in run(tool, '--help', env={'PIN_PY': '1', 'PIN_PYTHON': sys.executable}).lower()
        assert 'conflicts' in run(tool, '--help', env={'PIN_PY': '1', 'PIN_REQUIRE_NATIVE': '1'}, expected=2)
    assert 'native Rust' in run('pin', 'doctor')
    with tempfile.TemporaryDirectory(prefix='native launcher ') as temporary:
        folder = Path(temporary)
        no_python = folder / 'no-python'
        no_python.mkdir()
        if not WINDOWS:
            for name in ('uname', 'dirname'):
                (no_python / name).symlink_to(shutil.which(name))
        for tool in ('pin', 'pinctl', 'pinpub'):
            assert 'usage:' in run(tool, '--help', env={'PATH': str(no_python)}).lower()
        # Relative target proves that the launcher retains its caller's cwd;
        # spaces, Unicode and an ampersand exercise argument forwarding.
        target = 'fixture space ü & title'
        title = 'Launcher ü & title'
        run('pin', 'new', 'test.launcher', target, '--title', title, cwd=folder)
        manifest = json.loads((folder / target / 'pin.json').read_text(encoding='utf-8'))['manifest']
        assert manifest['title'] == title, manifest
        run('pin', 'build', cwd=folder / target)
        assert list((folder / target / 'build').glob('*.elf'))
        # An explicit SDK override is preserved by the wrapper.
        result = run('pin', 'doctor', env={'PINSTANT_SDK': str(SDK)})
        assert str(SDK) in result
        if WINDOWS:
            assert 'Unsupported native' in run('pin', '--help', env={
                'PROCESSOR_ARCHITECTURE': 'ARM64', 'PROCESSOR_ARCHITEW6432': ''}, expected=2)
        else:
            fake = folder / 'fakebin'
            fake.mkdir()
            (fake / 'uname').write_text('#!/bin/sh\ncase "$1" in -s) echo Linux;; -m) echo aarch64;; esac\n')
            (fake / 'uname').chmod(0o755)
            assert 'Unsupported native' in run('pin', '--help', env={
                'PATH': str(fake) + os.pathsep + os.environ['PATH']}, expected=2)
        native = SDK / 'tools/native' / HOST
        hidden = native.with_name(HOST + '.launcher-test-hidden')
        assert not hidden.exists()
        native.rename(hidden)
        try:
            for tool in ('pin', 'pinctl', 'pinpub'):
                assert 'Missing executable' in run(tool, '--help', expected=2)
                assert 'usage:' in run(tool, '--help', env={
                    'PIN_PY': '1', 'PIN_PYTHON': sys.executable}).lower()
        finally:
            hidden.rename(native)
    print(f'{HOST}: native help/doctor/build, cwd/Unicode/arguments/environment, fallback/conflict/unsupported/missing passed')


if __name__ == '__main__':
    main()
