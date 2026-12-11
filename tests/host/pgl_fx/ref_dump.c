// ref_dump.c - tests/tools/test_pgl_fx.py: evaluate the C twins of the pgl
// effect programs (pgl/pgl_fx_ref.h) on a grid of inputs and write inputs and
// results, so the test can run the GLSL on the same numbers.
//   ref_dump <out.bin>
// File: int32 N, int32 TS, then noise (TS*TS*4 bytes), texture A (TS*TS*4),
// texture B (TS*TS*4), portal parameters (32 floats), then for each of
// portal, glass, blur_down, blur_up: N*N results (4 floats each, row-major).
// Inputs per pixel (x, y in 0..N-1) are the formulas below; the test has the
// same ones in GLSL.
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The Pinstant SDK authors
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pgl/pgl_fx.h>
#include <pgl/pgl_fx_ref.h>
#define N 48
#define TS 64
// pgl_fx.c needs the GL entry points and pgl_fx_begin only for the ring mesh
void glBegin(unsigned m) { (void)m; } void glEnd(void) { }
void glColor4f(float r, float g, float b, float a) { (void)r; (void)g; (void)b; (void)a; }
void glTexCoord2f(float s, float t) { (void)s; (void)t; } void glVertex2f(float x, float y) { (void)x; (void)y; }
int pgl_fx_begin(int p, const float *q, int n) { (void)p; (void)q; (void)n; return 0; } void pgl_fx_end(void) { }
int main(int argc, char **argv)
{
    if (argc < 2) return 2;
    static unsigned char noise[TS * TS * 4], ta[TS * TS * 4], tb[TS * TS * 4];
    pgl_fx_noise_rgba(noise, TS);
    unsigned s = 12345;
    for (int i = 0; i < TS * TS * 4; i++) { s = s * 1103515245u + 12345u; ta[i] = (unsigned char)(s >> 16); }
    for (int i = 0; i < TS * TS * 4; i++) { s = s * 1103515245u + 12345u; tb[i] = (unsigned char)(s >> 17); }
    struct pgl_fx_portal p; pgl_fx_portal_defaults(&p);
    p.time = 3.7f; p.seed = 0.31f; p.perimeter = 1264.0f; p.dissolve = 0.2f;
    float pp[32]; pgl_fx_portal_pack(&p, pp);
    FILE *f = fopen(argv[1], "wb");
    int hdr[2] = { N, TS };
    fwrite(hdr, 4, 2, f); fwrite(noise, 1, sizeof noise, f); fwrite(ta, 1, sizeof ta, f); fwrite(tb, 1, sizeof tb, f);
    fwrite(pp, 4, 32, f);
    struct pgl_fx_ref_tex tn = { noise, TS, TS, 1 }, tA = { ta, TS, TS, 0 }, tB = { tb, TS, TS, 0 };
    static const float gp[4] = { 0.05f, 0.04f, 0.06f, 0.7f }, bp[2] = { 1.0f / TS, 1.0f / TS };
    for (int k = 0; k < 4; k++)
        for (int y = 0; y < N; y++)
            for (int x = 0; x < N; x++) {
                float fx = (float)x / N, fy = (float)y / N, o[4];
                if (k == 0) {
                    float uv[2] = { fx, -6.0f + 110.0f * fy }, col[4] = { 0.3f * fx, 1.0f, 0.8f, 1.0f };
                    pgl_fx_ref_portal(pp, &tn, uv, col, o);
                } else if (k == 1) {
                    float uv[2] = { fx, fy }, col[4] = { fy, fx, 0.9f, 0.03f };
                    pgl_fx_ref_glass(gp, &tA, &tB, uv, col, o);
                } else {
                    float uv[2] = { fx, fy }, col[4] = { 1.0f, 0.9f, 0.8f, 1.0f };
                    if (k == 2) pgl_fx_ref_blur_down(bp, &tA, uv, col, o); else pgl_fx_ref_blur_up(bp, &tA, uv, col, o);
                }
                fwrite(o, 4, 4, f);
            }
    fclose(f);
    return 0;
}
