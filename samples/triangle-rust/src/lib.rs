// triangle-rust - Pinstant SDK sample in Rust: pgl (OpenGL 1.1 subset) on
//   the V3D GPU. A spinning colour triangle over a textured, depth-tested
//   quad. Left/Right change the speed, Esc exits.
// SPDX-License-Identifier: MIT
#![no_std]

extern crate alloc;

use alloc::vec::Vec;
use pinstant::input::{self, Key};
use pinstant_gl::{self as pgl, gl::*};

const W: i32 = 1280;
const H: i32 = 720;

fn make_checker() -> GLuint {
    let mut px = Vec::with_capacity(64 * 64 * 4);
    for y in 0..64 {
        for x in 0..64 {
            let on = ((x >> 3) ^ (y >> 3)) & 1 == 1;
            px.extend_from_slice(if on { &[230, 230, 230, 255] } else { &[40, 60, 110, 255] });
        }
    }
    let mut t: GLuint = 0;
    unsafe {
        glGenTextures(1, &mut t);
        glBindTexture(GL_TEXTURE_2D, t);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR as GLint);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST as GLint);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT as GLint);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT as GLint);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA as GLint, 64, 64, 0, GL_RGBA, GL_UNSIGNED_BYTE, px.as_ptr().cast());
    }
    t
}

fn game() {
    pgl::init(W, H);
    let tex = make_checker();
    let (mut angle, mut speed) = (0.0f32, 1.5f32);
    let aspect = W as f64 / H as f64;

    while !input::quit_requested() {
        input::update();
        if input::pressed(Key::ESCAPE) {
            break;
        }
        if input::down(Key::LEFT) { speed -= 0.05; }
        if input::down(Key::RIGHT) { speed += 0.05; }
        if !input::paused() {
            angle += speed;
        }
        unsafe {
            glViewport(0, 0, W, H);
            glClearColor(0.05, 0.05, 0.12, 1.0);
            glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
            glEnable(GL_DEPTH_TEST);
            glDepthFunc(GL_LEQUAL);
            glMatrixMode(GL_PROJECTION);
            glLoadIdentity();
            glFrustum(-0.1 * aspect, 0.1 * aspect, -0.1, 0.1, 0.1, 100.0);
            glMatrixMode(GL_MODELVIEW);
            glLoadIdentity();
            glTranslatef(0.0, -0.3, -4.0);
            glRotatef(-60.0, 1.0, 0.0, 0.0);

            // floor: textured quad
            glEnable(GL_TEXTURE_2D);
            glBindTexture(GL_TEXTURE_2D, tex);
            glColor4f(1.0, 1.0, 1.0, 1.0);
            glBegin(GL_QUADS);
            glTexCoord2f(0.0, 0.0); glVertex3f(-3.0, -3.0, 0.0);
            glTexCoord2f(4.0, 0.0); glVertex3f(3.0, -3.0, 0.0);
            glTexCoord2f(4.0, 4.0); glVertex3f(3.0, 3.0, 0.0);
            glTexCoord2f(0.0, 4.0); glVertex3f(-3.0, 3.0, 0.0);
            glEnd();

            // spinning triangle standing on it
            glDisable(GL_TEXTURE_2D);
            glRotatef(90.0, 1.0, 0.0, 0.0);
            glRotatef(angle, 0.0, 1.0, 0.0);
            glBegin(GL_TRIANGLES);
            glColor3f(1.0, 0.2, 0.2); glVertex3f(-1.0, 0.0, 0.0);
            glColor3f(0.2, 1.0, 0.2); glVertex3f(1.0, 0.0, 0.0);
            glColor3f(0.2, 0.4, 1.0); glVertex3f(0.0, 1.6, 0.0);
            glEnd();
        }
        pgl::swap(); // submit to the GPU, present at vsync
    }
    pgl::shutdown();
}

pinstant::main!(game);
