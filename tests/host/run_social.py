# SPDX-License-Identifier: MIT
"""Host test of pin_social.h (SOC1 helpers, version gate): python tests/host/run_social.py (needs cc or clang)."""
import os, subprocess, sys, tempfile
S = os.path.abspath(os.path.join(os.path.dirname(__file__), '..', '..'))
exe = os.path.join(tempfile.mkdtemp(), 'social_test' + ('.exe' if os.name == 'nt' else ''))
cc = os.environ.get('CC', 'clang' if os.name == 'nt' else 'cc')
subprocess.run([cc, '-O1', '-g', '-Wall', '-D_CRT_SECURE_NO_WARNINGS', '-I', os.path.join(S, 'include'),
                os.path.join(S, 'tests', 'host', 'test_social.c'), '-o', exe], check=True)
sys.exit(subprocess.run([exe]).returncode)
