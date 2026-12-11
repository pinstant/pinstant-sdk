#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The Pinstant SDK authors
"""Fuzz the shared Lua runtime and the store-bridge host (tests/fuzz/fuzz_bridge.c).

    python tests/fuzz/run_fuzz.py [--seconds 60] [--target lua,json,manifest,template,url]

Builds one libFuzzer program with host clang (--asan adds AddressSanitizer;
it does not start on every Windows build, so it is off by default) and runs
each target for the given time, starting from tests/fuzz/corpus/<target>/.
New inputs go to build/host/fuzz/<target>/ (not kept in the repository); a
crash leaves its input in build/host/fuzz/ and makes this script fail.
"""
import argparse, os, subprocess, sys

SDK = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
sys.path.insert(0, os.path.join(SDK, 'tools', 'pinbridge'))
import hostbuild  # noqa: E402

TARGETS = ['lua', 'json', 'manifest', 'template', 'url']


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--seconds', type=int, default=60, help='per target')
    ap.add_argument('--target', default=','.join(TARGETS))
    ap.add_argument('--asan', action='store_true', help='also build with AddressSanitizer')
    a = ap.parse_args()
    san = 'fuzzer,address' if a.asan else 'fuzzer'
    exe = hostbuild.build(os.path.join(SDK, 'tests', 'fuzz', 'fuzz_bridge.c'), 'fuzz_bridge_asan' if a.asan else 'fuzz_bridge',
                          extra_flags=['-fsanitize=' + san.replace('fuzzer', 'fuzzer-no-link'), '-O1'], link_flags=['-fsanitize=' + san],
                          tag='.asan' if a.asan else '.fuzz')
    work = os.path.join(SDK, 'build', 'host', 'fuzz')
    bad = 0
    for t in a.target.split(','):
        seed = os.path.join(SDK, 'tests', 'fuzz', 'corpus', t)
        new = os.path.join(work, t)
        os.makedirs(new, exist_ok=True)
        cmd = [exe, new] + ([seed] if os.path.isdir(seed) else []) + \
              [f'-max_total_time={a.seconds}', '-max_len=4096', '-timeout=20', '-rss_limit_mb=2048', '-print_final_stats=1',
               f'-artifact_prefix={work}{os.sep}{t}-']
        dic = os.path.join(SDK, 'tests', 'fuzz', t + '.dict')
        if os.path.exists(dic):
            cmd.append('-dict=' + dic)
        r = subprocess.run(cmd, env=dict(os.environ, PIN_FUZZ=t), capture_output=True, text=True, errors='replace')
        stats = {ln.rsplit(':', 1)[0].strip(): ln.rsplit(':', 1)[1].strip() for ln in r.stderr.splitlines() if ln.startswith('stat::')}
        cov = [ln for ln in r.stderr.splitlines() if ' cov: ' in ln]
        covn = cov[-1].split(' cov: ')[1].split()[0] if cov else '?'
        print(f'{t:9s} {"ok  " if r.returncode == 0 else "FAIL"} runs {stats.get("stat::number_of_executed_units", "?"):>9s}  '
              f'coverage {covn:>5s}  corpus {len(os.listdir(new)):>5d}  peak {stats.get("stat::peak_rss_mb", "?")} MB')
        if r.returncode:
            bad += 1
            print(r.stderr[-3000:])
    print('fuzz: ' + ('no findings' if not bad else f'{bad} target(s) with findings'))
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main())
