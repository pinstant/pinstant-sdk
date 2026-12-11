"""A vendored SDK must not borrow the surrounding game's Git history. MIT."""
import importlib.util
import subprocess
import os
import sys
from types import SimpleNamespace
from unittest.mock import patch
from pathlib import Path

SDK = Path(__file__).resolve().parents[2]


def test_vendored_sdk_uses_build_info_inside_game_repository(tmp_path):
    game = tmp_path / 'game'
    game.mkdir()
    subprocess.run(['git', 'init', str(game)], check=True, capture_output=True)
    subprocess.run(['git', '-C', str(game), '-c', 'user.name=Fixture', '-c', 'user.email=fixture@example.invalid',
                    'commit', '--allow-empty', '-m', 'fixture game commit'], check=True, capture_output=True)
    vendor = game / 'pinstant-sdk'
    vendor.mkdir()
    (vendor / 'VERSION').write_text('1.0.0-rc12\n')
    (vendor / 'BUILD_INFO').write_text('+170.8f052ff\n')
    spec = importlib.util.spec_from_file_location('pin_stamp_test', SDK / 'tools/pin.py')
    pin = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(pin)
    pin.SDK = str(vendor)
    assert pin.sdk_build_meta() == '+170.8f052ff'
    assert pin.sdk_built() == '1.0.0-rc12+170.8f052ff'


def _check_note_considers_flags(tmp_path, header_time):
    spec = importlib.util.spec_from_file_location('pin_note_test', SDK / 'tools/pin.py')
    pin = importlib.util.module_from_spec(spec)
    sys.modules[spec.name] = pin
    spec.loader.exec_module(pin)
    note = tmp_path / 'build/obj/_pin_note.o'
    note.parent.mkdir(parents=True)
    note.write_bytes(b'old note')
    os.utime(note, (42, 42))
    project = {'manifest': {'id': 'org.test.note'}, 'build': {'sources': []}}
    with patch.object(pin, 'load_project', return_value=project), \
         patch.object(pin, 'project_sdk_check'), \
         patch.object(pin, 'Toolchain', return_value=SimpleNamespace(ld='ld.lld')), \
         patch.object(pin, 'build_sdk_libs'), \
         patch.object(pin, 'base_cflags', return_value=[]), \
         patch.object(pin, 'newest', return_value=header_time), \
         patch.object(pin, 'compile_one', return_value=True) as compile_one, \
         patch.object(pin, 'run'), patch.object(pin, 'check_elf', return_value={}), \
         patch.object(pin, 'stage'), \
         patch.object(pin.pinlib, 'resolve_project', return_value={'packages': []}):
        pin.cmd_build(SimpleNamespace(dir=str(tmp_path)))
    note_calls = [call for call in compile_one.call_args_list if call.args[2] == str(note)]
    assert len(note_calls) == 1
    assert note_calls[0].args[4] == header_time  # Preserve dependencies for the inner cache.


def test_changed_headers_recompile_the_elf_note(tmp_path):
    _check_note_considers_flags(tmp_path, 123)


def test_old_headers_still_check_changed_note_flags(tmp_path):
    _check_note_considers_flags(tmp_path, 1)  # Existing note is newer; flags still need checking.


def _load_pin(name):
    spec = importlib.util.spec_from_file_location(name, SDK / 'tools/pin.py')
    pin = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(pin)
    return pin


def test_project_source_commit_names_the_project_repository(tmp_path):
    pin = _load_pin('pin_source_commit_test')
    assert pin.project_source_commit(str(tmp_path)) == ''          # not a repository
    game = tmp_path / 'game'
    game.mkdir()
    git = ['git', '-C', str(game), '-c', 'user.name=Fixture', '-c', 'user.email=fixture@example.invalid']
    subprocess.run(['git', 'init', str(game)], check=True, capture_output=True)
    assert pin.project_source_commit(str(game)) == ''              # no commit yet
    (game / 'main.c').write_text('int x;\n')
    subprocess.run(git + ['add', 'main.c'], check=True, capture_output=True)
    subprocess.run(git + ['commit', '-m', 'fixture'], check=True, capture_output=True)
    head = subprocess.run(git + ['rev-parse', 'HEAD'], check=True, capture_output=True, text=True).stdout.strip()
    sub = game / 'engines' / 'one'
    sub.mkdir(parents=True)
    (game / 'build.o').write_text('untracked output')
    assert pin.project_source_commit(str(sub)) == head             # a folder inside it; untracked files do not count
    (game / 'main.c').write_text('int y;\n')
    assert pin.project_source_commit(str(game)) == head + '+dirty'
