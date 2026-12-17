// SPDX-License-Identifier: MIT
// Pinstant GLES sample. Validate two render passes, then animate a horizon.
#include <GLES2/gl2.h>
#include <pgl/pgl_gles.h>
#include <pinstant/pin.h>
#include <pinstant/pin_input.h>

enum { WIDTH = 640, HEIGHT = 360 };
static const char vertex[] =
    "attribute vec2 position;\n"
    "varying vec2 uv;\n"
    "void main(){uv=position*0.5+0.5;gl_Position=vec4(position,0.,1.);}\n";
static const char scene[] =
    "precision highp float;\n"
    "uniform float clockTime;\n"
    "uniform vec3 sky;\n"
    "varying vec2 uv;\n"
    "void main(){\n"
    "  vec2 p=(uv-vec2(0.5,0.39))*vec2(1.777778,1.);\n"
    "  float t=clockTime;\n"
    "  vec3 col=mix(vec3(0.94,0.16,0.38),sky,smoothstep(-0.08,0.48,p.y));\n"
    "  vec2 sun=p-vec2(0.,0.118);\n"
    "  float r=length(sun);\n"
    "  col+=vec3(0.45,0.21,0.12)*exp(-7.*r);\n"
    "  if(r<0.178 && (p.y>0.15 || fract(p.y*54.)>0.32-p.y))\n"
    "    col=mix(vec3(1.,0.13,0.3),vec3(1.,0.94,0.48),smoothstep(-.01,.28,p.y));\n"
    "  float crest=abs(p.x)*.22+.018*sin(23.*p.x+t*.4)+.012*sin(41.*p.x+t*.9);\n"
    "  if(p.y<crest)col=mix(vec3(.10,.027,.2),vec3(.46,.14,.53),smoothstep(crest-.11,crest,p.y));\n"
    "  if(p.y<0.){\n"
    "    float z=1./(0.06-p.y);\n"
    "    vec2 q=vec2(p.x*z*2.6+sin(t*.5)*.4,z*.86-t*1.3);\n"
    "    vec2 grid=abs(fract(q)-.5);\n"
    "    float g=1.-smoothstep(.009,.056,min(grid.x,grid.y));\n"
    "    col=sky+vec3(.21,.035,.19)*exp(7.*p.y)+vec3(.04,.81,.95)*g*smoothstep(0.,.24,-p.y);\n"
    "  }\n"
    "  if(t<0.)col=vec3(step(.5,uv.x),step(.5,uv.y),.25);\n"
    "  gl_FragColor=vec4(col,1.);\n"
    "}\n";
static const char composite[] =
    "precision mediump float;\n"
    "uniform sampler2D image;\n"
    "varying vec2 uv;\n"
    "void main(){gl_FragColor=texture2D(image,uv);}\n";

static GLuint compile_shader(GLenum type, const char *text)
{
    GLuint id=glCreateShader(type);
    glShaderSource(id,1,&text,NULL);
    glCompileShader(id);
    GLint ok=0;
    glGetShaderiv(id,GL_COMPILE_STATUS,&ok);
    if(!ok){
        char message[384]={0};
        glGetShaderInfoLog(id,sizeof message,NULL,message);
        pin_log("GLES shader failed: %s",message);
        glDeleteShader(id);
        return 0;
    }
    return id;
}

static GLuint make_program(const char *fragment)
{
    GLuint vs=compile_shader(GL_VERTEX_SHADER,vertex);
    GLuint fs=compile_shader(GL_FRAGMENT_SHADER,fragment);
    if(!vs || !fs) return 0;
    GLuint prog=glCreateProgram();
    glAttachShader(prog,vs);
    glAttachShader(prog,fs);
    glBindAttribLocation(prog,0,"position");
    glLinkProgram(prog);
    glDeleteShader(vs);
    glDeleteShader(fs);
    GLint ok=0;
    glGetProgramiv(prog,GL_LINK_STATUS,&ok);
    if(!ok){
        char message[384]={0};
        glGetProgramInfoLog(prog,sizeof message,NULL,message);
        pin_log("GLES link failed: %s",message);
        glDeleteProgram(prog);
        return 0;
    }
    return prog;
}

static int test_pixels(void)
{
    unsigned char pixels[16]={0};
    glReadPixels(WIDTH/2-1,HEIGHT/2-1,2,2,GL_RGBA,GL_UNSIGNED_BYTE,pixels);
    int passed=0;
    for(int i=0;i<4;i++){
        const unsigned char *p=pixels+4*i;
        int good=(i&1?p[0]>250:p[0]<5) && (i&2?p[1]>250:p[1]<5)
             && p[2]>=62 && p[2]<=66 && p[3]==255;
        if(good) ++passed;
        else pin_log("GLES pixel %d: %u %u %u %u",i,p[0],p[1],p[2],p[3]);
    }
    return passed==4 && glGetError()==GL_NO_ERROR;
}

static int render(void)
{
    pin_log("GLES version %s renderer %s",glGetString(GL_VERSION),glGetString(GL_RENDERER));
    if (!pgl_es_get_proc_address("glDrawElements")) return 2;
    GLuint first=make_program(scene), second=make_program(composite);
    if (!first || !second) return 3;
    const GLfloat quad[]={-1,-1, 1,-1, 1,1, -1,1};
    const GLushort indices[]={0,1,2,2,3,0};
    GLuint buffers[2], fbo, tex;
    glGenBuffers(2,buffers);
    glBindBuffer(GL_ARRAY_BUFFER,buffers[0]);
    glBufferData(GL_ARRAY_BUFFER,sizeof quad,quad,GL_STATIC_DRAW);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER,buffers[1]);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER,sizeof indices,indices,GL_STATIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0,2,GL_FLOAT,GL_FALSE,0,NULL);
    glActiveTexture(GL_TEXTURE0);
    glGenTextures(1,&tex);
    glBindTexture(GL_TEXTURE_2D,tex);
    glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA,WIDTH,HEIGHT,0,GL_RGBA,GL_UNSIGNED_BYTE,NULL);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
    glGenFramebuffers(1,&fbo);
    glBindFramebuffer(GL_FRAMEBUFFER,fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,tex,0);
    if(glCheckFramebufferStatus(GL_FRAMEBUFFER)!=GL_FRAMEBUFFER_COMPLETE) return 4;
    glViewport(0,0,WIDTH,HEIGHT);
    glUseProgram(first);
    glUniform3f(glGetUniformLocation(first,"sky"),.031f,.015f,.105f);
    GLint clock=glGetUniformLocation(first,"clockTime");
    glUseProgram(second);
    glUniform1i(glGetUniformLocation(second,"image"),0);
    uint64_t start=0;
    int frame=0;
    for(;;){
        pin_input_update();
        if(pin_quit_requested() || pin_key_pressed(PIN_KEY_ESCAPE) || pin_pad_pressed(0,PIN_PAD_BACK))break;
        glBindFramebuffer(GL_FRAMEBUFFER,fbo);
        glUseProgram(first);
        glUniform1f(clock,start ? (pin_time_us()-start)*.000001f : -1.f);
        glDrawElements(GL_TRIANGLES,6,GL_UNSIGNED_SHORT,NULL);
        if(!start && !test_pixels()) return 5;
        glBindFramebuffer(GL_FRAMEBUFFER,0);
        glUseProgram(second);
        glDrawElements(GL_TRIANGLES,6,GL_UNSIGNED_SHORT,NULL);
        if(!start){
            if(!test_pixels()) return 6;
            pin_log("GLES pixels passed: FBO + sampled default framebuffer");
            start=pin_time_us();
            continue;
        }
        GLenum err=glGetError();
        if(err){pin_log("GLES error %x",err);return 7;}
        int rc=pgl_es_swap_buffers();
        if(rc<0){pin_log("GLES present error %d",rc);return 8;}
        ++frame;
        if(frame==1 || frame%120==0)
            pin_log("GLES frame %d in %u us",frame,(unsigned)(pin_time_us()-start));
#ifdef PGL_TEST_FRAMES
        if(frame>=PGL_TEST_FRAMES)break;
#endif
    }
    glBindFramebuffer(GL_FRAMEBUFFER,0);
    glDeleteFramebuffers(1,&fbo);
    glDeleteTextures(1,&tex);
    glDeleteBuffers(2,buffers);
    glUseProgram(0);
    glDeleteProgram(first);
    glDeleteProgram(second);
    return 0;
}

/* Use a throwaway context before the animation. No frame is presented. */
static int test_context(void)
{
    if (pgl_es_swap_buffers() >= 0 || pgl_es_get_proc_address("glClear") ||
        pgl_es_init(0, 64) >= 0 || pgl_es_init(64, 64) < 0) return 0;

    GLint depth = 0, stencil = 0, compiled = GL_TRUE;
    glGetIntegerv(GL_DEPTH_BITS, &depth);
    glGetIntegerv(GL_STENCIL_BITS, &stencil);
    const char *bad = "void main() { gl_Position = ; }";
    GLuint shader = glCreateShader(GL_VERTEX_SHADER);
    glShaderSource(shader, 1, &bad, NULL);
    glCompileShader(shader);
    glGetShaderiv(shader, GL_COMPILE_STATUS, &compiled);
    char log[192] = {0};
    glGetShaderInfoLog(shader, sizeof log, NULL, log);
    glDeleteShader(shader);
    int ok = depth == 24 && stencil == 8 && compiled == GL_FALSE && log[0] &&
             glGetError() == GL_NO_ERROR && pgl_es_init(64, 64) < 0;
    pin_log("GLES context test %s: depth %d stencil %d compiler log %s",
            ok ? "passed" : "failed", depth, stencil, log[0] ? "present" : "missing");
    pgl_es_shutdown();
    return ok && !pgl_es_get_proc_address("glClear");
}

int pin_main(int argc,char **argv)
{
    (void)argc; (void)argv;
    if (!test_context()) return 9;
    int rc=pgl_es_init(WIDTH,HEIGHT);
    if(rc<0){pin_log("GLES init failed: %d",rc);return 1;}
    rc=render();
    pgl_es_shutdown();
    pin_log("GLES demo exit %d",rc);
    return rc;
}
