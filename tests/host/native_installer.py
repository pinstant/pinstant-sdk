"""Installer checks in disposable directories, never a shared SDK installation."""
import hashlib
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

SDK = Path(__file__).resolve().parents[2]
WINDOWS = os.name == 'nt'


def main():
    archive = Path(sys.argv[1]).resolve()
    with tempfile.TemporaryDirectory(prefix='native install ü ') as temporary:
        tools = Path(temporary) / 'tools'
        tools.mkdir()
        script = SDK / 'tools' / ('install-native-tools.ps1' if WINDOWS else 'install-native-tools.sh')
        target = tools / script.name
        shutil.copyfile(script, target)
        prefix = ['powershell', '-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', str(target),
                  '-Platform', 'windows-x86_64', '-Archive'] if WINDOWS else ['sh', str(target)]
        bad = tools / 'corrupt archive'
        bad.write_bytes(b'not the authenticated archive')
        result = subprocess.run(prefix + [str(bad)], capture_output=True, text=True)
        assert result.returncode != 0 and 'SHA256 mismatch' in result.stdout + result.stderr, (result.returncode, result.stdout, result.stderr)
        assert not (tools / 'native').exists()
        result = subprocess.run(prefix + [str(archive)], capture_output=True, text=True)
        assert result.returncode == 0, result.stdout + result.stderr
        host = 'windows-x86_64' if WINDOWS else 'linux-x86_64-musl'
        root = tools / 'native' / host
        before = {p.name: hashlib.sha256(p.read_bytes()).hexdigest() for p in root.iterdir()}
        for tool in ('pin', 'pinctl', 'pinpub'):
            binary = root / (tool + '.exe' if WINDOWS else tool)
            assert subprocess.run([str(binary), '--help'], capture_output=True).returncode == 0
        result = subprocess.run(prefix + [str(archive)], capture_output=True, text=True)
        assert result.returncode != 0 and 'Destination exists' in result.stdout + result.stderr
        assert before == {p.name: hashlib.sha256(p.read_bytes()).hexdigest() for p in root.iterdir()}
        if WINDOWS and len(sys.argv) > 2:
            # Preserve a forward UNC spelling: Path.resolve() can hide the
            # provider-qualified Resolve-Path.Path regression in tar.exe.
            linux = subprocess.run(prefix[:-2] + ['linux-x86_64-musl', '-Archive', sys.argv[2]],
                                   capture_output=True, text=True)
            assert linux.returncode == 0, linux.stdout + linux.stderr
            linux_root = tools / 'native/linux-x86_64-musl'
            assert all((linux_root / name).is_file() for name in ('pin', 'pinctl', 'pinpub'))
            print('Windows PowerShell: Linux archive on forward UNC path installed safely')
    print('Installer: corrupt archive refused before writes; verified install and executables passed; existing install preserved')


if __name__ == '__main__':
    main()
