# SPDX-License-Identifier: MIT
"""Host test of libpin's engine setting helpers: python tests/host/run_engine_settings.py (needs cc or clang)."""
import os, subprocess, sys, tempfile
S = os.path.abspath(os.path.join(os.path.dirname(__file__), '..', '..'))
exe = os.path.join(tempfile.mkdtemp(), 'engset_test' + ('.exe' if os.name == 'nt' else ''))
cc = os.environ.get('CC', 'clang' if os.name == 'nt' else 'cc')
subprocess.run([cc, '-O1', '-g', '-Wall', '-D_CRT_SECURE_NO_WARNINGS', '-I', os.path.join(S, 'include'),
                os.path.join(S, 'tests', 'host', 'test_engine_settings.c'), '-o', exe], check=True)
rc = subprocess.run([exe]).returncode | subprocess.run([exe, 'table']).returncode
sys.exit(rc)
