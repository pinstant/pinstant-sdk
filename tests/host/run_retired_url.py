#!/usr/bin/env python3
"""Synthetic host roots only; no store requests, credentials or Pi access."""
from pathlib import Path
import subprocess,tempfile
from run_https_tests import build
ROOT=Path(__file__).resolve().parents[2]
def main():
 exe=build(str(ROOT/'tests/host/test_retired_url.c'),'retired_url',shell=True)
 for source in ('setting','account'):
  with tempfile.TemporaryDirectory(prefix='pin-retired-url-')as root:
   subprocess.run([exe,root,source],check=True)
if __name__=='__main__':main()
