// {title} - Pinstant GLES starter. SPDX-License-Identifier: MIT
#include <pinstant/pin.h>
#include <pinstant/pin_input.h>
#include <pgl/pgl_gles.h>
#include <GLES2/gl2.h>

static GLuint shader(GLenum stage, const char *source)
{
    GLuint s = glCreateShader(stage);
    glShaderSource(s, 1, &source, NULL);
    glCompileShader(s);
    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char message[256] = {0};
        glGetShaderInfoLog(s, sizeof message, NULL, message);
        pin_log("Shader failed: %s", message);
        glDeleteShader(s);
        return 0;
    }
    return s;
}

int pin_main(int argc, char **argv)
{
    (void)argc; (void)argv;
    int result = pgl_es_init(640, 360);
    if (result < 0) return result;
    GLuint vs = shader(GL_VERTEX_SHADER,
        "attribute vec2 pos; varying vec2 uv; uniform float phase;"
        "void main(){uv=pos*0.5+0.5;gl_Position=vec4(pos.x+0.2*sin(phase),pos.y,0.,1.);}");
    GLuint fs = shader(GL_FRAGMENT_SHADER,
        "precision mediump float; varying vec2 uv;"
        "void main(){gl_FragColor=vec4(uv.y,0.2+uv.x*0.7,1.-uv.y*0.4,1.);}");
    GLuint program = glCreateProgram();
    if (vs && fs) {
        glAttachShader(program, vs);
        glAttachShader(program, fs);
        glBindAttribLocation(program, 0, "pos");
        glLinkProgram(program);
    }
    GLint linked = 0;
    glGetProgramiv(program, GL_LINK_STATUS, &linked);
    if (linked) {
        const GLfloat tri[] = {0.f, 0.76f, -0.47f, -0.64f, 0.47f, -0.64f};
        glUseProgram(program);
        GLint phase = glGetUniformLocation(program, "phase");
        glViewport(0, 0, 640, 360);
        GLuint vbo;
        glGenBuffers(1, &vbo);
        glBindBuffer(GL_ARRAY_BUFFER, vbo);
        glBufferData(GL_ARRAY_BUFFER, sizeof tri, tri, GL_STATIC_DRAW);
        glEnableVertexAttribArray(0);
        glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, NULL);
        while (!pin_quit_requested()) {
            pin_input_update();
            if (pin_key_pressed(PIN_KEY_ESCAPE) || pin_pad_pressed(0, PIN_PAD_BACK)) break;
            glClearColor(0.03f, 0.04f, 0.12f, 1.f);
            glClear(GL_COLOR_BUFFER_BIT);
            glUniform1f(phase, (GLfloat)pin_time());
            glDrawArrays(GL_TRIANGLES, 0, 3);
            result = pgl_es_swap_buffers();
            if (result < 0) break;
        }
        glDeleteBuffers(1, &vbo);
        glUseProgram(0);
    } else {
        char message[256] = {0};
        glGetProgramInfoLog(program, sizeof message, NULL, message);
        pin_log("Link failed: %s", message);
        result = 1;
    }
    glDeleteProgram(program);
    glDeleteShader(vs);
    glDeleteShader(fs);
    pgl_es_shutdown();
    return result;
}
