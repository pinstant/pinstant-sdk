"""Synthetic recovery-only store selection; no real config or network access."""
import subprocess
import run_https_tests as h
h.FLAGS.append('-DPINSYS_DEFER_STORE_MIGRATION=1')
exe=h.build(output_name='test_store_recovery')
raise SystemExit(subprocess.run([exe,'0',h.T+'/certs','recovery']).returncode)
