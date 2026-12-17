// SPDX-License-Identifier: GPL-2.0-or-later
// Included from gl_rsurf.c. World vertices are immutable until a map change.
// Queue visible faces per brush so dynamic lights are ready before drawing.
#include "world_program.h"

struct world_batch {
    unsigned first, count;
    int texture, light;
    glpoly_t *head, *tail;
};
static struct world_batch *world_batches;
static unsigned *world_indices;
static unsigned world_by_light[MAX_LIGHTMAPS];
static float *world_vertices;
static unsigned world_nb, world_ni, world_nv;
static unsigned world_bc, world_ic, world_vc;
static GLuint world_vao, world_vbo, world_ebo, world_program;
static GLint world_matrix;

static void *World_Grow(void *old, unsigned *cap, unsigned needed, unsigned bytes)
{
    if (needed <= *cap) return old;
    *cap = needed + needed / 2 + 64;
    void *p = realloc(old, (size_t)*cap * bytes);
    if (!p) Sys_Error("Out of memory building world geometry");
    return p;
}

static void World_Reset(void)
{
    world_nb = world_ni = world_nv = 0;
}

static void World_Append(glpoly_t *poly)
{
    unsigned stride = VERTEXSIZE * sizeof(float);
    poly->first_vertex = world_nv;
    world_nv += poly->numverts;
    world_vertices = World_Grow(world_vertices, &world_vc, world_nv, stride);
    memcpy(world_vertices + poly->first_vertex * VERTEXSIZE, poly->verts, poly->numverts * stride);
}

static void World_Upload(void)
{
    if (!world_program) {
        world_program = pglCreateProgram(&quake_world);
        if (!world_program) Sys_Error("Failed to load native world shaders");
        glUseProgram(world_program);
        world_matrix = glGetUniformLocation(world_program, "mvp");
        glUniform1i(glGetUniformLocation(world_program, "diffuse"), 0);
        glUniform1i(glGetUniformLocation(world_program, "illumination"), 1);
        glUseProgram(0);
        glGenVertexArrays(1, &world_vao);
        glGenBuffers(1, &world_vbo);
        glGenBuffers(1, &world_ebo);
    }
    glBindVertexArray(world_vao);
    glBindBuffer(GL_ARRAY_BUFFER, world_vbo);
    glBufferData(GL_ARRAY_BUFFER, world_nv * VERTEXSIZE * sizeof(float), world_vertices, GL_STATIC_DRAW);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, world_ebo);
    for (unsigned i = 0; i < 3; i++) {
        unsigned offset = i == 0 ? 0 : i == 1 ? 3 : 5;
        glVertexAttribPointer(i, i ? 2 : 3, GL_FLOAT, GL_FALSE, VERTEXSIZE * sizeof(float),
                              (const void *)(size_t)(offset * sizeof(float)));
        glEnableVertexAttribArray(i);
    }
    glBindVertexArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    free(world_vertices);
    world_vertices = NULL;
    world_vc = 0;
    GLenum error = glGetError();
    if (error) Sys_Error("World upload GL error %x", error);
}

static void World_Queue(glpoly_t *poly, int texture, int light)
{
    if (poly->numverts < 3) return;
    // Texture chains can alternate between lightmap pages. Keep the first
    // occurrence of each pair in order and append the rest to the same draw.
    unsigned slot = world_by_light[light];
    if (slot >= world_nb || world_batches[slot].texture != texture ||
        world_batches[slot].light != light) {
        world_batches = World_Grow(world_batches, &world_bc, world_nb + 1, sizeof *world_batches);
        slot = world_by_light[light] = world_nb++;
        world_batches[slot] = (struct world_batch){ .texture = texture, .light = light };
    }
    struct world_batch *b = &world_batches[slot];
    if (b->tail) b->tail->chain = poly;
    else b->head = poly;
    b->tail = poly;
    poly->chain = NULL;
    world_ni += (poly->numverts - 2) * 3;
}

static void World_Indices(void)
{
    world_indices = World_Grow(world_indices, &world_ic, world_ni, sizeof *world_indices);
    unsigned n = 0;
    for (unsigned i = 0; i < world_nb; i++) {
        struct world_batch *b = &world_batches[i];
        b->first = n;
        for (glpoly_t *poly = b->head; poly; poly = poly->chain) {
            for (int j = 2; j < poly->numverts; j++) {
                world_indices[n++] = poly->first_vertex;
                world_indices[n++] = poly->first_vertex + j - 1;
                world_indices[n++] = poly->first_vertex + j;
            }
        }
        b->count = n - b->first;
    }
}

static void World_Flush(void)
{
    if (!world_nb) return;
    World_Indices();
    float mvp[16];
    pglGetMVP(mvp);
    glUseProgram(world_program);
    glUniformMatrix4fv(world_matrix, 1, GL_FALSE, mvp);
    glBindVertexArray(world_vao);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, world_ni * sizeof *world_indices, world_indices, GL_STREAM_DRAW);
    int light = -1;
    for (unsigned i = 0; i < world_nb; i++) {
        const struct world_batch *b = &world_batches[i];
        if (light != b->light) {
            light = b->light;
            glActiveTexture(GL_TEXTURE1);
            glBindTexture(GL_TEXTURE_2D, lightmap_textures + light);
            R_UploadLightmap(light);
            glActiveTexture(GL_TEXTURE0);
        }
        GL_Bind(b->texture);
        glDrawElements(GL_TRIANGLES, b->count, GL_UNSIGNED_INT,
                       (const void *)(size_t)(b->first * sizeof *world_indices));
    }
    glBindVertexArray(0);
    glUseProgram(0);
    world_nb = world_ni = 0;
    GLenum error = glGetError();
    if (error) Sys_Error("World draw GL error %x", error);
}
