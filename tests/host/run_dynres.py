# SPDX-License-Identifier: MIT
"""Host test of the dynamic resolution controller: python tests/host/run_dynres.py (needs cc or clang)."""
import os, subprocess, sys, tempfile
S = os.path.abspath(os.path.join(os.path.dirname(__file__), '..', '..'))
exe = os.path.join(tempfile.mkdtemp(), 'dynres_test' + ('.exe' if os.name == 'nt' else ''))
cc = os.environ.get('CC', 'clang' if os.name == 'nt' else 'cc')
subprocess.run([cc, '-O1', '-g', '-Wall', '-Wextra', '-D_CRT_SECURE_NO_WARNINGS', '-I', os.path.join(S, 'include'),
                os.path.join(S, 'tests', 'host', 'test_dynres.c'), '-o', exe], check=True)
sys.exit(subprocess.run([exe]).returncode)
