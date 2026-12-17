"""Host test of libpinmm's pure part (STUN, candidates, ChaCha20-Poly1305 packets, replay window)."""
import os, subprocess, sys
SDK = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
M = os.path.join(SDK, 'runtime', 'mbedtls')
out = os.path.join(SDK, 'tests', 'host', 'https', 'build'); os.makedirs(out, exist_ok=True)
exe = os.path.join(out, 'test_mm_proto' + ('.exe' if os.name == 'nt' else ''))
srcs = [os.path.join(SDK, 'tests', 'host', 'test_mm_proto.c'), os.path.join(SDK, 'runtime', 'libpinmm', 'mm_proto.c')] + \
       [os.path.join(M, 'library', f + '.c') for f in ('chachapoly', 'chacha20', 'poly1305', 'platform_util', 'platform', 'constant_time')]
flags = ['-O1', '-g', '-w', '-D_CRT_SECURE_NO_WARNINGS', '-I', os.path.join(SDK, 'runtime', 'libpinmm'),
         '-I', os.path.join(M, 'include'), '-I', os.path.join(M, 'pin'), '-DMBEDTLS_CONFIG_FILE="mbedtls_config_pin.h"']
subprocess.run([os.environ.get('CC', 'clang')] + flags + srcs + ['-o', exe], check=True)
sys.exit(subprocess.run([exe]).returncode)
