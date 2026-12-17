# SPDX-License-Identifier: MIT
"""Guides microapp host tests: python apps/micro/guides/test/run.py (needs clang).
1. gd.c: conversions, matching, StrategyWiki replies, positions (test_gd.c).
2. The window in the PC harness with StrategyWiki and the card faked: scripted
   presses, the requests it makes, what it saves and pins, and screenshots
   (PPM, and PNG when Pillow is there) in build/guides-host/."""
import os, subprocess, sys
HERE = os.path.dirname(os.path.abspath(__file__))
APP = os.path.dirname(HERE)
SDK = os.path.abspath(os.path.join(APP, '..', '..', '..'))
OUT = os.path.join(SDK, 'build', 'guides-host')
os.makedirs(OUT, exist_ok=True)
cc = os.environ.get('CC', 'clang')
exe = lambda n: os.path.join(OUT, n + ('.exe' if os.name == 'nt' else ''))
flags = ['-O1', '-g', '-Wall', '-Wno-unused-function', '-D_CRT_SECURE_NO_WARNINGS', '-Wno-deprecated-declarations',
         '-I', os.path.join(SDK, 'include'), '-I', os.path.join(SDK, 'runtime', 'libpinsys'), '-I', os.path.join(APP, 'src')]
json_c = os.path.join(SDK, 'runtime', 'libpinsys', 'json.c')
src = lambda *p: os.path.join(APP, *p)

subprocess.run([cc, *flags, src('test', 'test_gd.c'), src('src', 'gd.c'), json_c, '-o', exe('test_gd')], check=True)
rc = subprocess.run([exe('test_gd')]).returncode

ui = os.path.join(SDK, 'runtime', 'libpinui')
host = os.path.join(SDK, 'apps', 'modal', 'host')
subprocess.run([cc, *flags, '-DPUI_HOST', '-D_USE_MATH_DEFINES', '-DGUIDES_HOST_API', '-I', ui, os.path.join(host, 'host.c'),
                *[os.path.join(ui, f) for f in ('pui_draw.c', 'pui_input.c', 'pui_widgets.c', 'pui_theme.c', 'pui_window.c', 'pui_font_data.c', 'pui_hints.c', 'pui_textfield.c')],
                os.path.join(SDK, 'runtime', 'libpin', 'pin_hints.c'), os.path.join(SDK, 'runtime', 'libpin', 'hints_query.c'),
                src('src', 'main.c'), src('src', 'ui.c'), src('src', 'gd.c'), src('src', 'gtext.c'), src('test', 'fake_host.c'), json_c,
                '-o', exe('guides_host')], check=True)

def run(script, env=None):
    for f in ('save_positions.txt', 'save_pinned.txt'):
        if os.path.exists(os.path.join(OUT, f)) and not (env or {}).get('KEEP'): os.remove(os.path.join(OUT, f))
    e = dict(os.environ, **(env or {}))
    p = subprocess.run([exe('guides_host'), OUT, script, 'micro'], capture_output=True, text=True, env=e)
    lines = p.stderr.splitlines()
    pick = lambda k: [l[len(k):] for l in lines if l.startswith(k)]
    return p.returncode, pick('net: '), pick('card: '), pick('pin: '), p.stderr

fails = 0
def check(c, what):
    global fails
    if not c:
        fails += 1
        print('FAIL:', what)

# home: my notes listed (the game's folder), Doom's not; open it, page, pin it
r, net, card, pin, err = run('idle:2 shot:home pad:a pad:a idle:2 shot:mine pad:down pad:down idle:1 pad:x idle:2')
check(r == 0, 'exits cleanly: %s' % err[-400:])
check(not net, 'no network for your own files: %r' % net)
check(len(pin) == 1 and pin[0].startswith('org.test.kart line 1 ') and 'Your file: org.test.kart/My notes.txt' in pin[0], 'pins my notes at line 1 (the first line wraps to 2 rows): %r' % pin)
pos = open(os.path.join(OUT, 'save_positions.txt')).read()
check('org.test.kart|save:guides/org.test.kart/My notes.txt\t1' in pos, 'remembers the line: %r' % pos)
# StrategyWiki: find, download (subpages, contents, pages in its order), save, read, sections
r, net, card, pin, err = run('idle:2 pad:a pad:down pad:a idle:6 shot:results pad:a pad:a idle:150 shot:fetched pad:rb pad:rb idle:1 shot:reader pad:y idle:2 shot:sections pad:b pad:b idle:2',
                             {'HOST_DUMP': os.path.join(OUT, 'downloaded.txt')})
check(r == 0, 'download run exits cleanly: %s' % err[-400:])
check(len(net) >= 6 and 'generator=search' in net[0] and 'gsrsearch=Kart%20Racer' in net[0], 'searches the game title: %r' % net[:1])
check(any('apprefix=Kart%20Racer%2F' in n for n in net), 'lists the subpages')
check(any('Table%20of%20Contents' in n for n in net), 'reads the contents page')
ex = [n for n in net if 'prop=extracts' in n]
check([e.split('titles=')[1] for e in ex] == ['Kart%20Racer', 'Kart%20Racer%2FWalkthrough', 'Kart%20Racer%2FItems'], 'pages in contents order: %r' % ex)
check(card and card[0].startswith('local:guides/org.test.kart/Kart Racer (StrategyWiki).txt'), 'saved for the game: %r' % card)
dump = open(os.path.join(OUT, 'downloaded.txt')).read()
check(dump.startswith('%% title: Kart Racer\n%% source: https://strategywiki.org/wiki/Kart_Racer\n%% licence: CC BY-SA 4.0'), 'attribution header: %r' % dump[:160])
check('# Walkthrough\n## Cup 1\n## Race 1\n' in dump and '# Items\n' in dump and '# About this guide' in dump, 'sections: %r' % dump[:400])
# search by name: with a pad the keyboard comes up (pinui's own here: the harness has no OS keyboard)
r, net, card, pin, err = run('idle:2 pad:a pad:down pad:down pad:a idle:2 pad:down pad:down pad:down pad:a pad:right pad:a idle:1 shot:search_osk pad:start idle:6 shot:search_results')
check(any('gsrsearch=zx' in n for n in net), 'pad: types zx and searches: %r' % net[:1])
# and with a keyboard: straight into the field, Enter searches
r, net, card, pin, err = run('idle:2 k:28 k:51 k:51 k:28 idle:2 t:zelda idle:1 shot:search_kbd k:28 idle:6')
check(any('gsrsearch=zelda' in n for n in net), 'keyboard: types zelda and searches: %r' % net[:1])
# old OS: no overlay, the reader still works, X explains
r, net, card, pin, err = run('idle:2 pad:a pad:a idle:2 pad:x idle:2 shot:oldos', {'HOST_OLD_OS': '1'})
check(r == 0 and not pin, 'old OS: nothing pinned')

try:
    from PIL import Image
    for f in os.listdir(OUT):
        if f.endswith('.ppm'):
            Image.open(os.path.join(OUT, f)).save(os.path.join(OUT, f[:-4] + '.png'))
except ImportError:
    pass
print('guides host: %s' % ('all passed' if not fails else '%d FAILED' % fails))
sys.exit(rc | (fails != 0))
