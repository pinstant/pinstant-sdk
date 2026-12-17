# SPDX-License-Identifier: MIT
"""Social microapp host tests: python apps/micro/social/test/run.py (needs clang).
1. soc.c (parsing, bodies, toasts, base64).
2. The window in the PC harness against a fake store: scripted presses, the
   requests it makes, and screenshots (PPM, and PNG when Pillow is there) in
   build/social-host/."""
import os, subprocess, sys
HERE = os.path.dirname(os.path.abspath(__file__))
APP = os.path.dirname(HERE)
SDK = os.path.abspath(os.path.join(APP, '..', '..', '..'))
OUT = os.path.join(SDK, 'build', 'social-host')
os.makedirs(OUT, exist_ok=True)
cc = os.environ.get('CC', 'clang')
exe = lambda n: os.path.join(OUT, n + ('.exe' if os.name == 'nt' else ''))
flags = ['-O1', '-g', '-Wall', '-Wno-unused-function', '-D_CRT_SECURE_NO_WARNINGS', '-Wno-deprecated-declarations',
         '-I', os.path.join(SDK, 'include'), '-I', os.path.join(SDK, 'runtime', 'libpinsys'), '-I', os.path.join(APP, 'src')]
json_c = os.path.join(SDK, 'runtime', 'libpinsys', 'json.c')
src = lambda *p: os.path.join(APP, *p)

subprocess.run([cc, *flags, src('test', 'test_soc.c'), src('src', 'soc.c'), json_c, '-o', exe('test_soc')], check=True)
rc = subprocess.run([exe('test_soc')]).returncode

ui = os.path.join(SDK, 'runtime', 'libpinui')
host = os.path.join(SDK, 'apps', 'modal', 'host')
subprocess.run([cc, *flags, '-DPUI_HOST', '-D_USE_MATH_DEFINES', '-I', ui, os.path.join(host, 'host.c'),
                *[os.path.join(ui, f) for f in ('pui_draw.c', 'pui_input.c', 'pui_widgets.c', 'pui_theme.c', 'pui_window.c', 'pui_font_data.c', 'pui_hints.c', 'pui_textfield.c')],
                os.path.join(SDK, 'runtime', 'libpin', 'pin_hints.c'), os.path.join(SDK, 'runtime', 'libpin', 'hints_query.c'),
                src('src', 'main.c'), src('src', 'ui.c'), src('src', 'soc.c'), src('test', 'fake_net.c'), json_c,
                '-o', exe('social_host')], check=True)

def run(script, env=None):
    e = dict(os.environ, **(env or {}))
    p = subprocess.run([exe('social_host'), OUT, script, 'micro'], capture_output=True, text=True, env=e)
    return p.returncode, [l[5:] for l in p.stderr.splitlines() if l.startswith('net: ')], p.stderr

fails = 0
def check(c, what):
    global fails
    if not c:
        fails += 1
        print('FAIL:', what)

# friends list, a friend, chat: read, write with the keyboard, send
r, net, err = run('idle:6 shot:friends pad:a pad:down pad:a idle:2 shot:friend pad:a idle:6 shot:chat '
                  'pad:a idle:1 pad:right pad:right pad:right pad:right pad:a pad:right pad:a idle:1 shot:osk pad:start idle:1 '
                  'pad:right pad:a idle:6 shot:sent')
check(r == 0, 'chat run exits cleanly')
check(net[:1] == ['POST /pulse {}'], 'first request is the pulse: %r' % net[:1])
check(any(n.startswith('GET /friends/bob/messages?take=') for n in net), 'opens bob\'s chat: %r' % net)
check('POST /friends/bob/read {}' in net, 'marks it read')
check('POST /friends/bob/messages {"body":"56"}' in net, 'sends the typed message: %r' % net)
r, net, err = run('idle:6 pad:rb idle:2 pad:x pad:a pad:b pad:x idle:4')
check(not any('/accept' in n or '/decline' in n or '/done' in n for n in net), 'no row action while highlighted or on entry')
# requests: accept with A, decline with X
r, net, err = run('idle:6 pad:rb idle:2 shot:requests pad:a pad:a idle:4 pad:down pad:x idle:4')
check('POST /friends/eve/accept {}' in net, 'accept eve: %r' % net)
check('POST /invites/inv1/done {}' in net, 'dismiss the invite: %r' % net)
# find: type, search, add
r, net, err = run('idle:6 pad:lb idle:2 pad:a idle:1 pad:right pad:right pad:right pad:right pad:a idle:1 pad:start idle:6 shot:find pad:a pad:a idle:4')
check(any(n.startswith('GET /search?q=') for n in net), 'searches: %r' % net)
check('POST /requests {"user":"gus"}' in net, 'adds gus: %r' % net)
# An OS with OSK1: the OS keyboard instead of Social's own (a fake OSK1 here)
r, net, err = run('idle:6 pad:lb idle:2 pad:a idle:2 osk:Gu idle:1 osk:Gus idle:1 shot:find_osk osk!done idle:6 pad:a pad:a idle:4', {'HOST_OSK': '1'})
check('osk: open 1 Find people' in err, 'opens the OS keyboard, search kind: %r' % err[-300:])
check(any(n.startswith('GET /search?q=Gus') for n in net), 'Done searches what the OS keyboard typed: %r' % net)
r, net, err = run('idle:6 pad:lb idle:2 pad:a idle:2 osk:xyz idle:1 osk!cancel idle:2 pad:right pad:a idle:4', {'HOST_OSK': '1'})
check(not any(n.startswith('GET /search?q=xyz') for n in net), 'Cancel puts the text back: %r' % net)
r, net, err = run('idle:8 shot:signedout', {'HOST_SIGNED_OUT': '1'})
check(r == 0 and not net, 'signed out: no requests')
# docs/minidash-tabs.md: in the mini-dash tab (argv "tab=social w= h="), a compact home page:
# recent chat, friends online, Requests, Open full app; Back at the root hands over to the strip
TAB = {'HOST_TAB': 'tab=social w=600 h=676', 'HOST_PULSE_MSGS': '1'}
r, net, err = run('idle:6 pad:down pad:up idle:2', TAB)
check('host: request_quit 0x100' not in err, 'tab: Up within the app keeps focus')
r, net, err = run('idle:6 pad:up idle:2', TAB)
check('host: request_quit 0x100' in err, 'tab: Up at the top hands focus to the strip')
r, net, err = run('idle:6 shot:tab_home pad:a idle:6 shot:tab_chat pad:b idle:2 pad:b idle:2', TAB)
check(net[:1] == ['POST /pulse {}'], 'tab: pulses first: %r' % net[:1])
check(any(n.startswith('GET /friends/ann/messages?take=') for n in net), 'tab: A on the newest chat opens it: %r' % net)
check('host: request_quit 0x100' in err, 'tab: Back at the root unfocuses (not a quit): %r' % err[-400:])
r, net, err = run('idle:6 pad:down pad:down idle:1 pad:a pad:a idle:2 shot:tab_friend pad:b idle:2 '
                  'pad:down pad:down pad:down pad:down pad:down pad:down pad:a idle:4 shot:tab_requests pad:b idle:2 '
                  'pad:down pad:down pad:down pad:down pad:down pad:down pad:right pad:a idle:2', TAB)
check('host: request_quit 0x200' in err, 'tab: Open full app asks the console to open it full: %r' % err[-400:])
r, net, err = run('idle:6 shot:tab_empty', {'HOST_TAB': 'tab=social w=600 h=676'})
check(r == 0, 'tab without recent messages')

try:
    from PIL import Image
    for f in os.listdir(OUT):
        if f.endswith('.ppm'):
            Image.open(os.path.join(OUT, f)).save(os.path.join(OUT, f[:-4] + '.png'))
except ImportError:
    pass
print('social host: %s' % ('all passed' if not fails else '%d FAILED' % fails))
sys.exit(rc | (fails != 0))
