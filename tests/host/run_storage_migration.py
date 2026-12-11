"""Run the real migration wrappers and pinshell bridge without a real card."""
from pathlib import Path
import os, subprocess, tempfile
root=Path(__file__).resolve().parents[2]
shell=(root/'runtime/libpinshell/shell_abi.c').read_text().split('// rc13: all tail accesses are guarded for older kernels.')[1]
with tempfile.TemporaryDirectory(prefix='migration-bridge-') as d:
 src=Path(d)/'bridge.c';exe=Path(d)/'bridge.exe'
 src.write_text('#include <pinstant/pin_shell.h>\n'+shell)
 subprocess.run([os.environ.get('CC','clang'),'-std=c11','-Wall','-Wextra','-Werror','-I'+str(root/'include'),str(root/'tests/host/test_storage_migration.c'),str(src),'-o',str(exe)],check=True)
 subprocess.run([str(exe)],check=True)
