"""Fake card for the engine registry host tests (PLATFORM_PLAN.md 6d/6e):

  org.test.nesa   engine "Alpha NES": nes (system, metadata + art), gb (system)
  org.test.nesb   engine "Beta NES":  nes (system, named "Famicom"), doom-wad (runtime)
  com.test.nesgame   engine-run game for nes, tags homebrew + retro
  com.test.snesgame  engine-run game for snes (no engine installed)
  com.test.doomgame  engine-run game for doom-wad, tag shooter
  com.pinstant.sample.hello  native game (copied from samples/hello)

SPDX-License-Identifier: MIT
"""
import json, os, shutil


def _put(card, gid, manifest, files=()):
    d = os.path.join(card, 'pinstant', 'games', gid)
    os.makedirs(d, exist_ok=True)
    for rel, data in files:
        p = os.path.join(d, rel)
        os.makedirs(os.path.dirname(p), exist_ok=True)
        open(p, 'wb').write(data)
    manifest = dict(manifest, id=gid)
    json.dump(manifest, open(os.path.join(d, 'manifest.json'), 'w'), indent=1)


def make_engine_card(card, hello_pkg):
    media = os.path.join(hello_pkg, 'media')
    png = lambda n: open(os.path.join(media, n), 'rb').read()
    shutil.copytree(hello_pkg, os.path.join(card, 'pinstant', 'games', 'com.pinstant.sample.hello'))
    os.makedirs(os.path.join(card, 'pinstant', 'saves'), exist_ok=True)
    nes_sys = {'name': 'Nintendo Entertainment System', 'maker': 'Nintendo', 'year': 1985, 'generation': 3,
               'description': 'An 8-bit home console.',
               'media': {'icon': 'media/systems/nes/icon.png', 'hero': 'media/systems/nes/hero.png',
                         'logo': 'media/systems/nes/logo.png', 'card': 'media/systems/nes/card.png'}}
    _put(card, 'org.test.nesa', {
        'title': 'Alpha NES', 'version': 3, 'version_name': '0.3', 'type': 'engine', 'entry': 'engine.elf',
        'sdk_api': 1, 'duo': True, 'tags': ['emulator'],
        'provides': [
            {'format': 'nes', 'name': 'NES', 'extensions': ['.nes'], 'format_api': 1, 'kind': 'system', 'system': nes_sys},
            {'format': 'gb', 'name': 'Game Boy', 'extensions': ['.gb'], 'format_api': 2, 'kind': 'system',
             'system': {'name': 'Game Boy', 'maker': 'Nintendo', 'year': 1989, 'generation': 4}}]},
        [('engine.elf', b'\x7fELF'), ('media/systems/nes/icon.png', png('icon.png')),
         ('media/systems/nes/hero.png', png('hero.png')), ('media/systems/nes/logo.png', png('logo.png')),
         ('media/systems/nes/card.png', png('card.png'))])
    _put(card, 'org.test.nesb', {
        'title': 'Beta NES', 'version': 7, 'version_name': '1.7', 'type': 'engine', 'entry': 'engine.elf',
        'sdk_api': 1,
        'provides': [
            {'format': 'nes', 'name': 'Famicom', 'extensions': ['.nes', '.fds'], 'kind': 'system',
             'system': {'name': 'Family Computer', 'maker': 'Nintendo', 'year': 1983, 'generation': 3}},
            {'format': 'doom-wad', 'name': 'Doom WAD', 'extensions': ['.wad'], 'kind': 'runtime'}]},
        [('engine.elf', b'\x7fELF')])
    _put(card, 'com.test.nesgame', {'title': 'NES Homebrew', 'version': 1, 'type': 'game', 'sdk_api': 1,
                                    'requires': {'format': 'nes'}, 'content': ['rom.nes'],
                                    'tags': ['homebrew', 'retro', 'emulated']},   # "emulated" is derived: ignored
         [('rom.nes', b'NES\x1a')])
    _put(card, 'com.test.snesgame', {'title': 'SNES Thing', 'version': 1, 'type': 'game', 'sdk_api': 1,
                                     'requires': {'format': 'snes'}, 'content': ['rom.sfc'], 'tags': ['retro']},
         [('rom.sfc', b'SNES')])
    _put(card, 'com.test.doomgame', {'title': 'Freedoom', 'version': 1, 'type': 'game', 'sdk_api': 1,
                                     'requires': {'format': 'doom-wad'}, 'content': ['freedoom.wad'],
                                     'tags': ['shooter']},
         [('freedoom.wad', b'IWAD')])
