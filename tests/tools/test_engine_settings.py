# SPDX-License-Identifier: MIT
"""Engine settings in a manifest ("settings", docs/making-an-engine.md): what pinpkg accepts.

    python -m pytest tests/tools/test_engine_settings.py
"""
import os
import sys

SDK = os.path.abspath(os.path.join(os.path.dirname(__file__), '..', '..'))
sys.path.insert(0, os.path.join(SDK, 'tools', 'pinpkg'))
import pinpkg  # noqa: E402

GOOD = [
    {'id': 'scale', 'label': 'Scaling', 'type': 'choice', 'default': 'pixel',
     'options': [{'value': 'pixel', 'label': 'Pixel perfect'}, {'value': 'fit', 'label': 'Fit screen'}]},
    {'id': 'show_fps', 'label': 'Show FPS', 'type': 'toggle', 'default': False},
    {'id': 'volume', 'label': 'Volume', 'type': 'range', 'min': 0, 'max': 100, 'step': 10, 'default': 80},
]


def errs(st):
    return pinpkg.validate_engine_settings(st)


def test_good_settings():
    assert errs(GOOD) == []
    assert errs([]) == []
    assert errs([{'id': 'a', 'label': 'A', 'type': 'toggle'},                         # defaults are optional
                 {'id': 'r', 'label': 'R', 'type': 'range', 'min': -5, 'max': 5}]) == []


def test_bad_settings():
    t = {'id': 'a', 'label': 'A', 'type': 'toggle'}
    c = {'id': 'c', 'label': 'C', 'type': 'choice', 'options': [{'value': 'x', 'label': 'X'}, {'value': 'y', 'label': 'Y'}]}
    r = {'id': 'r', 'label': 'R', 'type': 'range', 'min': 0, 'max': 10}
    bad = [
        ({}, 'must be a list'),
        ([dict(t, id=f'i{k}') for k in range(9)], 'at most 8'),
        ([1], 'must be an object'),
        ([dict(t, id='Bad')], '"id"'),
        ([dict(t, id='a' * 24)], '"id"'),
        ([t, dict(t)], 'repeats'),
        ([dict(t, label='')], '"label"'),
        ([dict(t, type='slider')], '"type"'),
        ([dict(t, default='yes')], 'true or false'),
        ([dict(t, colour='red')], 'unknown keys'),
        ([dict(c, options=c['options'][:1])], '2-8 "options"'),
        ([dict(c, options=[{'value': 'x', 'label': 'X'}, {'value': 'x', 'label': 'Y'}])], 'repeats'),
        ([dict(c, options=[{'value': 'x', 'label': 'X'}, {'value': 'y'}])], 'each option'),
        ([dict(c, default='z')], 'one of its option values'),
        ([dict(r, max=0)], '"min" < "max"'),
        ([dict(r, min=0.5)], '"min" < "max"'),
        ([dict(r, step=0)], 'positive'),
        ([dict(r, step=3)], 'multiple of step'),
        ([dict(r, max=5000)], 'at most 1000'),
        ([dict(r, step=2, default=3)], 'on a step'),
        ([dict(r, default=True)], 'on a step'),
    ]
    for st, want in bad:
        e = errs(st)
        assert e and any(want in x for x in e), (st, e)


def test_only_engines_have_settings():
    m = {'id': 'org.ci.game', 'title': 'G', 'version': 1, 'type': 'game', 'settings': GOOD}
    assert any('only for "type": "engine"' in e for e in pinpkg.validate_manifest(m, None))
    m = {'id': 'org.ci.engine', 'title': 'E', 'version': 1, 'type': 'engine', 'settings': [{'id': 'x'}]}
    assert any('settings[0]' in e for e in pinpkg.validate_manifest(m, None))
