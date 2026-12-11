"""Direct launchers from real UNC cwd; no cmd.exe/global changes."""
import json
import os
import shutil
import subprocess
import sys
import uuid
from pathlib import Path

SDK = Path(sys.argv[1]) if len(sys.argv) > 1 else Path(__file__).resolve().parents[2]
ARCHIVE = Path(os.environ.get('PIN_NATIVE_UNC_ARCHIVE') or '//server.example.invalid/share/native-unc')   # a UNC folder holding the archive
ARCHIVE.mkdir(exist_ok=True)
SCRATCH = ARCHIVE / ('scratch-' + uuid.uuid4().hex)
SCRATCH.mkdir()
print('Created UNC scratch', SCRATCH, flush=True)
receipts = {}


def run(engine, tool, *args, settings=None, expected=0):
    env = os.environ.copy()
    for key in ('PINSTANT_SDK', 'PIN_PY', 'PIN_PYTHON', 'PIN_REQUIRE_NATIVE'):
        env.pop(key, None)
    env.update(settings or {})
    command = [engine, '-NoProfile', '-ExecutionPolicy', 'Bypass', '-File',
               str(SDK / 'tools' / f'{tool}.ps1'), *map(str, args)]
    print(engine, tool, args, flush=True)
    result = subprocess.run(command, cwd=SCRATCH, env=env, capture_output=True,
                            text=True, encoding='utf-8', errors='replace')
    assert result.returncode == expected, (command, result.returncode, result.stdout, result.stderr)
    assert 'UNC paths are not supported' not in result.stdout + result.stderr
    receipts[engine + ' ' + tool + ' ' + str(args) + ' ' + str(settings)] = dict(
        exit=result.returncode, stdout=result.stdout, stderr=result.stderr, cwd=str(SCRATCH))
    return result.stdout + result.stderr


try:
    for engine in ('powershell', 'pwsh'):
        if not shutil.which(engine):
            continue
        for tool in ('pin', 'pinctl', 'pinpub'):
            assert 'usage:' in run(engine, tool, '--help', settings={'PIN_PYTHON': 'C:/no-python.exe'}).lower()
            assert 'usage:' in run(engine, tool, '--help', settings={'PIN_PY': '1', 'PIN_PYTHON': sys.executable}).lower()
            assert 'conflicts' in run(engine, tool, '--help', settings={'PIN_PY': '1', 'PIN_REQUIRE_NATIVE': '1'}, expected=2)
        assert 'native Rust' in run(engine, 'pin', 'doctor')
        target = 'relative project ü & ' + engine
        run(engine, 'pin', 'new', 'test.unc', target, '--title', 'UNC ü & title')
        manifest = json.loads((SCRATCH / target / 'pin.json').read_text(encoding='utf-8'))
        assert manifest['manifest']['title'] == 'UNC ü & title'
        assert 'Unsupported native' in run(engine, 'pin', '--help', settings={
            'PROCESSOR_ARCHITECTURE': 'ARM64', 'PROCESSOR_ARCHITEW6432': ''}, expected=2)
        probe = SCRATCH / f'probe-{engine}.ps1'
        probe.write_text('''param([string]$Launcher)
$cwdBefore = (Get-Location).Path
$sdkBefore = [Environment]::GetEnvironmentVariable('PINSTANT_SDK','Process')
& $Launcher --help
if ($LASTEXITCODE -ne 0) { exit 91 }
if ((Get-Location).Path -ne $cwdBefore) { exit 92 }
if ([Environment]::GetEnvironmentVariable('PINSTANT_SDK','Process') -ne $sdkBefore) { exit 93 }
Write-Output 'UNC cwd and environment restored'
''', encoding='utf-8-sig')
        probe_env = os.environ.copy()
        for key in ('PINSTANT_SDK', 'PIN_PY', 'PIN_PYTHON', 'PIN_REQUIRE_NATIVE'):
            probe_env.pop(key, None)
        result = subprocess.run([engine, '-NoProfile', '-ExecutionPolicy', 'Bypass', '-File',
                                 str(probe), str(SDK / 'tools/pin.ps1')], cwd=SCRATCH, env=probe_env,
                                capture_output=True, text=True)
        assert result.returncode == 0 and 'environment restored' in result.stdout, (
            result.returncode, result.stdout, result.stderr)
    # Missing-binary tests rename only the isolated checkout, never the live SDK.
    shared = str(SDK).startswith(('//', '\\\\'))
    if not shared:
        native = SDK / 'tools/native/windows-x86_64'
        hidden = native.with_name('windows-x86_64.ps1-test-hidden')
        assert not hidden.exists()
        native.rename(hidden)
        try:
            assert 'Missing executable' in run('powershell', 'pin', '--help', expected=2)
            assert 'usage:' in run('powershell', 'pin', '--help', settings={
                'PIN_PY': '1', 'PIN_PYTHON': sys.executable}).lower()
        finally:
            hidden.rename(native)
    receipt = ARCHIVE / ('shared-validation.json' if shared else 'isolated-validation.json')
    receipt.write_text(json.dumps(receipts, indent=2) + '\n', encoding='utf-8')
    print('PowerShell 5/7 real UNC cwd: native helps/doctor, Python fallback/conflicts, relative Unicode project, architecture guard and cwd/env preservation passed')
finally:
    assert SCRATCH.resolve().parent == ARCHIVE.resolve() and SCRATCH.name.startswith('scratch-')
    shutil.rmtree(SCRATCH)
