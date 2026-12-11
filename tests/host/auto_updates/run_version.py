#!/usr/bin/env python3
"""Native+sanitizer regression using the SDK's exact freestanding scanner."""
from pathlib import Path
import os,subprocess,tempfile
ROOT=Path(__file__).resolve().parents[3]
def main():
 with tempfile.TemporaryDirectory(prefix='pinsys-version-')as tmp:
  work=Path(tmp);source=work/'target_scan.c';binary=work/'version'
  stdio=(ROOT/'runtime/libc/stdio.c').read_text();scanner=stdio[stdio.index('struct src {'):]
  source.write_text('#include <stdio.h>\n#include <stdlib.h>\n#include <stdint.h>\n#include <string.h>\n#include <stdarg.h>\n#include <ctype.h>\n#define sscanf target_sscanf\n#define fscanf target_fscanf\n#if defined(__GNUC__) && !defined(__clang__)\n#pragma GCC diagnostic ignored "-Wmaybe-uninitialized"\n#endif\n'+scanner)
  cmd=[os.environ.get('CC','gcc'),'-O1','-g','-Wall','-Wextra','-Werror','-fsanitize=address,undefined','-fno-pie','-no-pie','-I'+str(ROOT/'include'),'-I'+str(ROOT/'runtime/libpinsys'),str(source),str(ROOT/'tests/host/auto_updates/test_version.c'),'-o',str(binary)]
  subprocess.run(cmd,check=True);subprocess.run([str(binary)],check=True)
if __name__=='__main__':main()
