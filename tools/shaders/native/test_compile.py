# SPDX-License-Identifier: MIT
"""Shader translation checks, optionally including native code generation."""
from pathlib import Path
import os
import unittest
from compile import generate, translate

SDK = Path(__file__).resolve().parents[3]
WORLD = SDK / "ports/quake/src"
CHECK = SDK / "tests/host/pgl_native"
VS = (WORLD / "world.vert").read_text()
FS = (WORLD / "world.frag").read_text()


class Programs(unittest.TestCase):
    def test_layout(self):
        vs, fs, params, attrs = translate(VS, "uniform vec3 light;\nuniform float gain;\n" + FS)
        self.assertEqual(params["gain"], ("float", 19))
        self.assertEqual(params["illumination"], ("sampler2D", 1))
        self.assertIn("offset=76", vs)
        self.assertIn("offset=76", fs)
        self.assertEqual(attrs[2], ("lightUV", 2))

    def test_limits(self):
        for extra in ("uniform float a[8];", "uniform sampler2D third;",
                      "uniform mat4 other; uniform float last;", "uniform int mvp;",
                      "uniform samplerCube sky;", "flat in float f;"):
            with self.subTest(declaration=extra), self.assertRaises(ValueError):
                translate(VS, extra + FS)
        with self.assertRaises(ValueError):
            translate(VS.replace("location = 2", "location = 4"), FS)

    @unittest.skipUnless(os.environ.get("PGL_REGENERATE"), "requires prepared Mesa compiler")
    def test_headers(self):
        for folder, stem, symbol, header in ((CHECK, "check", "check_program", "check.h"),
                                              (WORLD, "world", "quake_world", "world_program.h")):
            vs, fs = ((folder / (stem + ext)).read_text() for ext in (".vert", ".frag"))
            self.assertEqual(generate(symbol, *translate(vs, fs)), (folder / header).read_text())


if __name__ == "__main__":
    unittest.main()
