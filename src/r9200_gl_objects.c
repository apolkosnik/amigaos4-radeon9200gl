/* SPDX-License-Identifier: MIT */
#include "r9200_internal.h"
#include "r9200_libc.h"

/* --------------------------------------------------------------------------
 * Object table lookup helpers
 * -------------------------------------------------------------------------- */

R9200Buffer *r9200_find_buffer(MesaContext ctx, GLuint id)
{
    if (!ctx || id == 0 || id >= R9200_MAX_OBJECTS) return NULL;
    return ctx->buffers[id];
}

R9200VAO *r9200_find_vao(MesaContext ctx, GLuint id)
{
    if (!ctx) return NULL;
    if (id == 0) return &ctx->default_vao;
    if (id >= R9200_MAX_OBJECTS) return NULL;
    return ctx->vaos[id];
}

R9200Texture *r9200_find_texture(MesaContext ctx, GLuint id)
{
    if (!ctx || id == 0 || id >= R9200_MAX_OBJECTS) return NULL;
    return ctx->textures[id];
}

R9200Sampler *r9200_find_sampler(MesaContext ctx, GLuint id)
{
    if (!ctx || id == 0 || id >= R9200_MAX_OBJECTS) return NULL;
    return ctx->samplers[id];
}

R9200Renderbuffer *r9200_find_rbo(MesaContext ctx, GLuint id)
{
    if (!ctx || id == 0 || id >= R9200_MAX_OBJECTS) return NULL;
    return ctx->rbos[id];
}

R9200FBO *r9200_find_fbo(MesaContext ctx, GLuint id)
{
    if (!ctx || id == 0 || id >= R9200_MAX_OBJECTS) return NULL;
    return ctx->fbos[id];
}

static GLuint alloc_id(void **table, GLuint *cursor)
{
    GLuint start = *cursor;
    if (start == 0 || start >= R9200_MAX_OBJECTS) start = 1;
    for (GLuint i = 0; i < R9200_MAX_OBJECTS - 1; i++) {
        GLuint id = 1 + ((start - 1 + i) % (R9200_MAX_OBJECTS - 1));
        if (table[id] == NULL) {
            *cursor = (id + 1 < R9200_MAX_OBJECTS) ? (id + 1) : 1;
            return id;
        }
    }
    return 0;
}

void r9200_objects_destroy_all(MesaContext ctx)
{
    if (!ctx) return;
    for (GLuint i = 1; i < R9200_MAX_OBJECTS; i++) {
        if (ctx->buffers[i]) {
            r9200_free(ctx->buffers[i]->data);
            r9200_free(ctx->buffers[i]);
            ctx->buffers[i] = NULL;
        }
        if (ctx->vaos[i]) {
            r9200_free(ctx->vaos[i]);
            ctx->vaos[i] = NULL;
        }
        if (ctx->textures[i]) {
            r9200_w3d_tex_destroy(ctx->textures[i]);
            r9200_free(ctx->textures[i]->rgba);
            r9200_free(ctx->textures[i]->w3d_padded);
            r9200_free(ctx->textures[i]);
            ctx->textures[i] = NULL;
        }
        if (ctx->samplers[i]) {
            r9200_free(ctx->samplers[i]);
            ctx->samplers[i] = NULL;
        }
        if (ctx->rbos[i]) {
            r9200_free(ctx->rbos[i]->rgba);
            r9200_free(ctx->rbos[i]->depth);
            r9200_free(ctx->rbos[i]);
            ctx->rbos[i] = NULL;
        }
        if (ctx->fbos[i]) {
            r9200_free(ctx->fbos[i]);
            ctx->fbos[i] = NULL;
        }
    }
}

/* --------------------------------------------------------------------------
 * Render target helper
 * -------------------------------------------------------------------------- */

int r9200_get_render_target(MesaContext ctx, GLuint fbo_id, R9200RenderTarget *out)
{
    r9200_memset(out, 0, sizeof(*out));
    if (!ctx) return 0;
    if (fbo_id == 0) {
        if (!ctx->draw_surface || !ctx->draw_surface->cpu_color) return 0;
        out->is_default_fbo = 1;
        out->is_srgb = 0;
        out->width   = ctx->draw_surface->width;
        out->height  = ctx->draw_surface->height;
        out->rgba    = ctx->draw_surface->cpu_color;
        out->depth   = ctx->draw_surface->cpu_depth;
        out->drawable = ctx->draw_surface;
        return 1;
    }

    R9200FBO *fbo = r9200_find_fbo(ctx, fbo_id);
    if (!fbo) return 0;

    if (fbo->color_type[0] == GL_TEXTURE) {
        R9200Texture *tex = r9200_find_texture(ctx, fbo->color_obj[0]);
        if (!tex || !tex->rgba || tex->width <= 0 || tex->height <= 0) return 0;
        out->is_default_fbo = 0;
        out->is_srgb = tex->is_srgb;
        out->width   = tex->width;
        out->height  = tex->height;
        out->rgba    = tex->rgba;
        out->tex     = tex;
    } else if (fbo->color_type[0] == GL_RENDERBUFFER) {
        R9200Renderbuffer *rbo = r9200_find_rbo(ctx, fbo->color_obj[0]);
        if (!rbo || !rbo->rgba || rbo->width <= 0 || rbo->height <= 0) return 0;
        out->is_default_fbo = 0;
        out->is_srgb = (rbo->internal_format == GL_SRGB8_ALPHA8);
        out->width   = rbo->width;
        out->height  = rbo->height;
        out->rgba    = rbo->rgba;
    } else {
        return 0;
    }

    if (fbo->depth_type == GL_RENDERBUFFER) {
        R9200Renderbuffer *drbo = r9200_find_rbo(ctx, fbo->depth_obj);
        if (drbo && drbo->depth && drbo->width == out->width && drbo->height == out->height)
            out->depth = drbo->depth;
    }
    return 1;
}

/* --------------------------------------------------------------------------
 * Buffer objects (VBO, IBO, UBO, PBO, Copy)
 * -------------------------------------------------------------------------- */

static GLuint *get_buf_slot(MesaContext ctx, GLenum target)
{
    switch (target) {
        case GL_ARRAY_BUFFER:         return &ctx->bound_array_buf;
        case GL_ELEMENT_ARRAY_BUFFER: {
            R9200VAO *vao = r9200_find_vao(ctx, ctx->bound_vao);
            return vao ? &vao->element_buffer : &ctx->bound_element_buf;
        }
        case GL_UNIFORM_BUFFER:       return &ctx->bound_ubo_buf;
        case GL_COPY_READ_BUFFER:     return &ctx->bound_copy_read_buf;
        case GL_COPY_WRITE_BUFFER:    return &ctx->bound_copy_write_buf;
        case GL_PIXEL_PACK_BUFFER:    return &ctx->bound_pbo_pack;
        case GL_PIXEL_UNPACK_BUFFER:  return &ctx->bound_pbo_unpack;
        default:                      return NULL;
    }
}

void r9200_glGenBuffers(GLsizei n, GLuint *buffers)
{
    MesaContext ctx = r9200_get_current_ctx();
    if (!ctx || !buffers || n <= 0) return;
    for (GLsizei i = 0; i < n; i++) {
        GLuint id = alloc_id((void **)ctx->buffers, &ctx->next_buf_id);
        if (id == 0) { buffers[i] = 0; continue; }
        R9200Buffer *b = (R9200Buffer *)r9200_calloc(1, sizeof(*b));
        if (!b) { buffers[i] = 0; continue; }
        b->id = id;
        ctx->buffers[id] = b;
        buffers[i] = id;
    }
}

void r9200_glDeleteBuffers(GLsizei n, const GLuint *buffers)
{
    MesaContext ctx = r9200_get_current_ctx();
    if (!ctx || !buffers || n <= 0) return;
    for (GLsizei i = 0; i < n; i++) {
        GLuint id = buffers[i];
        R9200Buffer *b = r9200_find_buffer(ctx, id);
        if (!b) continue;
        if (ctx->bound_array_buf == id) ctx->bound_array_buf = 0;
        if (ctx->bound_element_buf == id) ctx->bound_element_buf = 0;
        if (ctx->bound_ubo_buf == id) ctx->bound_ubo_buf = 0;
        if (ctx->bound_copy_read_buf == id) ctx->bound_copy_read_buf = 0;
        if (ctx->bound_copy_write_buf == id) ctx->bound_copy_write_buf = 0;
        if (ctx->bound_pbo_pack == id) ctx->bound_pbo_pack = 0;
        if (ctx->bound_pbo_unpack == id) ctx->bound_pbo_unpack = 0;
        for (int u = 0; u < R9200_MAX_UBO_BINDINGS; u++) {
            if (ctx->ubo_bindings[u].buffer_id == id) ctx->ubo_bindings[u].buffer_id = 0;
        }
        r9200_free(b->data);
        r9200_free(b);
        ctx->buffers[id] = NULL;
    }
}

GLboolean r9200_glIsBuffer(GLuint buffer)
{
    return r9200_find_buffer(r9200_get_current_ctx(), buffer) ? GL_TRUE : GL_FALSE;
}

void r9200_glBindBuffer(GLenum target, GLuint buffer)
{
    MesaContext ctx = r9200_get_current_ctx();
    GLuint *slot;
    if (!ctx) return;
    slot = get_buf_slot(ctx, target);
    if (!slot) return;
    if (buffer != 0 && !r9200_find_buffer(ctx, buffer) && buffer < R9200_MAX_OBJECTS) {
        R9200Buffer *b = (R9200Buffer *)r9200_calloc(1, sizeof(*b));
        if (b) { b->id = buffer; b->target = target; ctx->buffers[buffer] = b; }
    }
    *slot = buffer;
}

void r9200_glBindBufferBase(GLenum target, GLuint index, GLuint buffer)
{
    MesaContext ctx = r9200_get_current_ctx();
    if (!ctx) return;
    r9200_glBindBuffer(target, buffer);
    if (target == GL_UNIFORM_BUFFER && index < R9200_MAX_UBO_BINDINGS) {
        R9200Buffer *b = r9200_find_buffer(ctx, buffer);
        ctx->ubo_bindings[index].buffer_id = buffer;
        ctx->ubo_bindings[index].offset = 0;
        ctx->ubo_bindings[index].size   = b ? (GLsizeiptr)b->size : 0;
    }
}

void r9200_glBindBufferRange(GLenum target, GLuint index, GLuint buffer,
                             GLintptr offset, GLsizeiptr size)
{
    MesaContext ctx = r9200_get_current_ctx();
    if (!ctx) return;
    r9200_glBindBuffer(target, buffer);
    if (target == GL_UNIFORM_BUFFER && index < R9200_MAX_UBO_BINDINGS) {
        ctx->ubo_bindings[index].buffer_id = buffer;
        ctx->ubo_bindings[index].offset = offset;
        ctx->ubo_bindings[index].size   = size;
    }
}

void r9200_glBufferData(GLenum target, GLsizeiptr size, const void *data, GLenum usage)
{
    MesaContext ctx = r9200_get_current_ctx();
    GLuint *slot;
    R9200Buffer *b;
    if (!ctx || size < 0) return;
    slot = get_buf_slot(ctx, target);
    if (!slot || *slot == 0) return;
    b = r9200_find_buffer(ctx, *slot);
    if (!b) return;

    r9200_free(b->data);
    b->data = NULL;
    b->size = (size_t)size;
    b->usage = usage;
    b->target = target;
    b->mapped = 0;

    if (size > 0) {
        b->data = (uint8_t *)r9200_alloc((size_t)size);
        if (!b->data) { b->size = 0; r9200_set_error(ctx, GL_OUT_OF_MEMORY); return; }
        if (data) r9200_memcpy(b->data, data, (size_t)size);
        else      r9200_memset(b->data, 0, (size_t)size);
    }
}

void r9200_glBufferStorage(GLenum target, GLsizeiptr size, const void *data, GLbitfield flags)
{
    (void)flags;
    r9200_glBufferData(target, size, data, GL_STATIC_DRAW);
}

void r9200_glBufferSubData(GLenum target, GLintptr offset, GLsizeiptr size, const void *data)
{
    MesaContext ctx = r9200_get_current_ctx();
    GLuint *slot;
    R9200Buffer *b;
    if (!ctx || !data || offset < 0 || size <= 0) return;
    slot = get_buf_slot(ctx, target);
    if (!slot || *slot == 0) return;
    b = r9200_find_buffer(ctx, *slot);
    if (!b || !b->data) return;
    if ((size_t)offset + (size_t)size > b->size) {
        r9200_set_error(ctx, GL_INVALID_VALUE);
        return;
    }
    r9200_memcpy(b->data + offset, data, (size_t)size);
}

void r9200_glGetBufferSubData(GLenum target, GLintptr offset, GLsizeiptr size, void *data)
{
    MesaContext ctx = r9200_get_current_ctx();
    GLuint *slot;
    R9200Buffer *b;
    if (!ctx || !data || offset < 0 || size <= 0) return;
    slot = get_buf_slot(ctx, target);
    if (!slot || *slot == 0) return;
    b = r9200_find_buffer(ctx, *slot);
    if (!b || !b->data) return;
    if ((size_t)offset + (size_t)size > b->size) return;
    r9200_memcpy(data, b->data + offset, (size_t)size);
}

void r9200_glCopyBufferSubData(GLenum readTarget, GLenum writeTarget,
                               GLintptr readOffset, GLintptr writeOffset, GLsizeiptr size)
{
    MesaContext ctx = r9200_get_current_ctx();
    GLuint *rs, *ws;
    R9200Buffer *rb, *wb;
    if (!ctx || readOffset < 0 || writeOffset < 0 || size <= 0) return;
    rs = get_buf_slot(ctx, readTarget);
    ws = get_buf_slot(ctx, writeTarget);
    if (!rs || !ws) return;
    rb = r9200_find_buffer(ctx, *rs);
    wb = r9200_find_buffer(ctx, *ws);
    if (!rb || !wb || !rb->data || !wb->data) return;
    if ((size_t)readOffset + (size_t)size > rb->size ||
        (size_t)writeOffset + (size_t)size > wb->size) return;
    r9200_memmove(wb->data + writeOffset, rb->data + readOffset, (size_t)size);
}

void *r9200_glMapBufferRange(GLenum target, GLintptr offset, GLsizeiptr length, GLbitfield access)
{
    MesaContext ctx = r9200_get_current_ctx();
    GLuint *slot;
    R9200Buffer *b;
    if (!ctx || offset < 0 || length < 0) return NULL;
    slot = get_buf_slot(ctx, target);
    if (!slot || *slot == 0) return NULL;
    b = r9200_find_buffer(ctx, *slot);
    if (!b || !b->data || (size_t)offset + (size_t)length > b->size) return NULL;
    b->mapped = 1;
    b->map_offset = (size_t)offset;
    b->map_length = (size_t)length;
    b->map_access = access;
    return b->data + offset;
}

void *r9200_glMapBuffer(GLenum target, GLenum access)
{
    MesaContext ctx = r9200_get_current_ctx();
    GLuint *slot = ctx ? get_buf_slot(ctx, target) : NULL;
    R9200Buffer *b = (slot && *slot) ? r9200_find_buffer(ctx, *slot) : NULL;
    if (!b) return NULL;
    return r9200_glMapBufferRange(target, 0, (GLsizeiptr)b->size, access);
}

void r9200_glFlushMappedBufferRange(GLenum target, GLintptr offset, GLsizeiptr length)
{
    (void)target; (void)offset; (void)length;
}

GLboolean r9200_glUnmapBuffer(GLenum target)
{
    MesaContext ctx = r9200_get_current_ctx();
    GLuint *slot = ctx ? get_buf_slot(ctx, target) : NULL;
    R9200Buffer *b = (slot && *slot) ? r9200_find_buffer(ctx, *slot) : NULL;
    if (!b) return GL_FALSE;
    b->mapped = 0;
    return GL_TRUE;
}

void r9200_glGetBufferParameteriv(GLenum target, GLenum pname, GLint *params)
{
    MesaContext ctx = r9200_get_current_ctx();
    GLuint *slot = ctx ? get_buf_slot(ctx, target) : NULL;
    R9200Buffer *b = (slot && *slot) ? r9200_find_buffer(ctx, *slot) : NULL;
    if (!b || !params) return;
    if (pname == GL_BUFFER_SIZE) *params = (GLint)b->size;
    else if (pname == GL_BUFFER_USAGE) *params = (GLint)b->usage;
    else *params = 0;
}

/* --------------------------------------------------------------------------
 * Vertex Array Objects (VAO)
 * -------------------------------------------------------------------------- */

void r9200_glGenVertexArrays(GLsizei n, GLuint *arrays)
{
    MesaContext ctx = r9200_get_current_ctx();
    if (!ctx || !arrays || n <= 0) return;
    for (GLsizei i = 0; i < n; i++) {
        GLuint id = alloc_id((void **)ctx->vaos, &ctx->next_vao_id);
        if (id == 0) { arrays[i] = 0; continue; }
        R9200VAO *v = (R9200VAO *)r9200_calloc(1, sizeof(*v));
        if (!v) { arrays[i] = 0; continue; }
        v->id = id;
        for (int a = 0; a < R9200_MAX_ATTRIBS; a++) {
            v->attribs[a].size = 4;
            v->attribs[a].type = GL_FLOAT;
        }
        ctx->vaos[id] = v;
        arrays[i] = id;
    }
}

void r9200_glDeleteVertexArrays(GLsizei n, const GLuint *arrays)
{
    MesaContext ctx = r9200_get_current_ctx();
    if (!ctx || !arrays || n <= 0) return;
    for (GLsizei i = 0; i < n; i++) {
        GLuint id = arrays[i];
        if (id == 0 || id >= R9200_MAX_OBJECTS || !ctx->vaos[id]) continue;
        if (ctx->bound_vao == id) ctx->bound_vao = 0;
        r9200_free(ctx->vaos[id]);
        ctx->vaos[id] = NULL;
    }
}

void r9200_glBindVertexArray(GLuint array)
{
    MesaContext ctx = r9200_get_current_ctx();
    if (!ctx) return;
    if (array != 0 && array < R9200_MAX_OBJECTS && !ctx->vaos[array]) {
        R9200VAO *v = (R9200VAO *)r9200_calloc(1, sizeof(*v));
        if (v) { v->id = array; ctx->vaos[array] = v; }
    }
    ctx->bound_vao = array;
}

GLboolean r9200_glIsVertexArray(GLuint array)
{
    MesaContext ctx = r9200_get_current_ctx();
    return (ctx && array > 0 && array < R9200_MAX_OBJECTS && ctx->vaos[array]) ? GL_TRUE : GL_FALSE;
}

void r9200_glEnableVertexAttribArray(GLuint index)
{
    MesaContext ctx = r9200_get_current_ctx();
    R9200VAO *vao = ctx ? r9200_find_vao(ctx, ctx->bound_vao) : NULL;
    if (vao && index < R9200_MAX_ATTRIBS) vao->attribs[index].enabled = GL_TRUE;
}

void r9200_glDisableVertexAttribArray(GLuint index)
{
    MesaContext ctx = r9200_get_current_ctx();
    R9200VAO *vao = ctx ? r9200_find_vao(ctx, ctx->bound_vao) : NULL;
    if (vao && index < R9200_MAX_ATTRIBS) vao->attribs[index].enabled = GL_FALSE;
}

void r9200_glVertexAttribPointer(GLuint index, GLint size, GLenum type,
                                 GLboolean normalized, GLsizei stride, const void *pointer)
{
    MesaContext ctx = r9200_get_current_ctx();
    R9200VAO *vao = ctx ? r9200_find_vao(ctx, ctx->bound_vao) : NULL;
    if (!vao || index >= R9200_MAX_ATTRIBS) return;
    vao->attribs[index].size       = size;
    vao->attribs[index].type       = type;
    vao->attribs[index].normalized = normalized;
    vao->attribs[index].is_integer = GL_FALSE;
    vao->attribs[index].stride     = stride;
    vao->attribs[index].offset     = (uintptr_t)pointer;
    vao->attribs[index].buffer_id  = ctx->bound_array_buf;
}

void r9200_glVertexAttribIPointer(GLuint index, GLint size, GLenum type,
                                  GLsizei stride, const void *pointer)
{
    MesaContext ctx = r9200_get_current_ctx();
    R9200VAO *vao = ctx ? r9200_find_vao(ctx, ctx->bound_vao) : NULL;
    if (!vao || index >= R9200_MAX_ATTRIBS) return;
    vao->attribs[index].size       = size;
    vao->attribs[index].type       = type;
    vao->attribs[index].normalized = GL_FALSE;
    vao->attribs[index].is_integer = GL_TRUE;
    vao->attribs[index].stride     = stride;
    vao->attribs[index].offset     = (uintptr_t)pointer;
    vao->attribs[index].buffer_id  = ctx->bound_array_buf;
}

void r9200_glVertexAttribDivisor(GLuint index, GLuint divisor)
{
    MesaContext ctx = r9200_get_current_ctx();
    R9200VAO *vao = ctx ? r9200_find_vao(ctx, ctx->bound_vao) : NULL;
    if (vao && index < R9200_MAX_ATTRIBS) vao->attribs[index].divisor = divisor;
}

void r9200_glVertexAttrib4f(GLuint index, GLfloat x, GLfloat y, GLfloat z, GLfloat w)
{
    MesaContext ctx = r9200_get_current_ctx();
    if (!ctx || index >= R9200_MAX_ATTRIBS) return;
    ctx->default_attrib[index][0] = x; ctx->default_attrib[index][1] = y;
    ctx->default_attrib[index][2] = z; ctx->default_attrib[index][3] = w;
}

void r9200_glVertexAttrib4fv(GLuint index, const GLfloat *v)
{
    if (v) r9200_glVertexAttrib4f(index, v[0], v[1], v[2], v[3]);
}

/* --------------------------------------------------------------------------
 * Textures & Samplers
 * -------------------------------------------------------------------------- */

void r9200_glActiveTexture(GLenum texture)
{
    MesaContext ctx = r9200_get_current_ctx();
    if (!ctx) return;
    if (texture >= GL_TEXTURE0 && texture < GL_TEXTURE0 + R9200_MAX_TEX_UNITS)
        ctx->active_tex_unit = texture - GL_TEXTURE0;
}

static GLuint *get_tex_slot(MesaContext ctx, GLenum target)
{
    GLuint u = ctx->active_tex_unit;
    switch (target) {
        case GL_TEXTURE_2D:       return &ctx->bound_tex_2d[u];
        case GL_TEXTURE_CUBE_MAP: return &ctx->bound_tex_cube[u];
        case GL_TEXTURE_3D:       return &ctx->bound_tex_3d[u];
        case GL_TEXTURE_2D_ARRAY: return &ctx->bound_tex_2d_array[u];
        default:                  return &ctx->bound_tex_2d[u];
    }
}

void r9200_glGenTextures(GLsizei n, GLuint *textures)
{
    MesaContext ctx = r9200_get_current_ctx();
    if (!ctx || !textures || n <= 0) return;
    for (GLsizei i = 0; i < n; i++) {
        GLuint id = alloc_id((void **)ctx->textures, &ctx->next_tex_id);
        if (id == 0) { textures[i] = 0; continue; }
        R9200Texture *t = (R9200Texture *)r9200_calloc(1, sizeof(*t));
        if (!t) { textures[i] = 0; continue; }
        t->id = id;
        t->min_filter = GL_NEAREST_MIPMAP_LINEAR;
        t->mag_filter = GL_LINEAR;
        t->wrap_s = GL_REPEAT;
        t->wrap_t = GL_REPEAT;
        t->wrap_r = GL_REPEAT;
        t->swizzle[0] = GL_RED; t->swizzle[1] = GL_GREEN;
        t->swizzle[2] = GL_BLUE; t->swizzle[3] = GL_ALPHA;
        t->w3d_dirty = 1;
        ctx->textures[id] = t;
        textures[i] = id;
    }
}

void r9200_glDeleteTextures(GLsizei n, const GLuint *textures)
{
    MesaContext ctx = r9200_get_current_ctx();
    if (!ctx || !textures || n <= 0) return;
    for (GLsizei i = 0; i < n; i++) {
        GLuint id = textures[i];
        R9200Texture *t = r9200_find_texture(ctx, id);
        if (!t) continue;
        for (int u = 0; u < R9200_MAX_TEX_UNITS; u++) {
            if (ctx->bound_tex_2d[u] == id) ctx->bound_tex_2d[u] = 0;
            if (ctx->bound_tex_cube[u] == id) ctx->bound_tex_cube[u] = 0;
            if (ctx->bound_tex_3d[u] == id) ctx->bound_tex_3d[u] = 0;
            if (ctx->bound_tex_2d_array[u] == id) ctx->bound_tex_2d_array[u] = 0;
        }
        r9200_w3d_tex_destroy(t);
        r9200_free(t->rgba);
        r9200_free(t->w3d_padded);
        r9200_free(t);
        ctx->textures[id] = NULL;
    }
}

GLboolean r9200_glIsTexture(GLuint texture)
{
    return r9200_find_texture(r9200_get_current_ctx(), texture) ? GL_TRUE : GL_FALSE;
}

void r9200_glBindTexture(GLenum target, GLuint texture)
{
    MesaContext ctx = r9200_get_current_ctx();
    GLuint *slot;
    if (!ctx) return;
    slot = get_tex_slot(ctx, target);
    if (texture != 0 && texture < R9200_MAX_OBJECTS && !ctx->textures[texture]) {
        R9200Texture *t = (R9200Texture *)r9200_calloc(1, sizeof(*t));
        if (t) {
            t->id = texture; t->target = target;
            t->min_filter = GL_NEAREST_MIPMAP_LINEAR; t->mag_filter = GL_LINEAR;
            t->wrap_s = t->wrap_t = t->wrap_r = GL_REPEAT;
            t->w3d_dirty = 1;
            ctx->textures[texture] = t;
        }
    }
    *slot = texture;
    if (texture != 0) {
        R9200Texture *t = r9200_find_texture(ctx, texture);
        if (t && t->target == 0) t->target = target;
    }
}

static float half_to_float(uint16_t h)
{
    uint32_t s = (uint32_t)(h >> 15) << 31;
    uint32_t e = (h >> 10) & 0x1Fu;
    uint32_t m = h & 0x3FFu;
    union { uint32_t u; float f; } out;
    if (e == 0) {
        if (m == 0) { out.u = s; return out.f; }
        /* Subnormal */
        float v = (float)m / 1024.0f * (1.0f / 16384.0f);
        return s ? -v : v;
    } else if (e == 31) {
        out.u = s | 0x7F800000u | (m << 13);
        return out.f;
    }
    out.u = s | ((e + 112u) << 23) | (m << 13);
    return out.f;
}

static int format_components(GLenum fmt)
{
    switch (fmt) {
        case GL_RGBA:
        case GL_BGRA_EXT:
        case GL_RGBA_INTEGER:
            return 4;
        case GL_RGB:
        case GL_BGR_EXT:
            return 3;
        case GL_RG:
        case GL_LUMINANCE_ALPHA:
            return 2;
        default:
            return 1;
    }
}

static int type_bytes_per_pixel(GLenum fmt, GLenum type)
{
    int comps = format_components(fmt);
    switch (type) {
        case GL_UNSIGNED_BYTE:
        case GL_BYTE:
            return comps;
        case GL_UNSIGNED_SHORT_5_6_5:
        case GL_UNSIGNED_SHORT_4_4_4_4:
        case GL_UNSIGNED_SHORT_5_5_5_1:
            return 2;
        case GL_UNSIGNED_SHORT:
        case GL_SHORT:
        case GL_HALF_FLOAT:
            return comps * 2;
        case GL_UNSIGNED_INT_8_8_8_8:
        case GL_UNSIGNED_INT_8_8_8_8_REV:
        case GL_UNSIGNED_INT_2_10_10_10_REV:
            return 4;
        case GL_FLOAT:
        case GL_UNSIGNED_INT:
        case GL_INT:
            return comps * 4;
        default:
            return comps;
    }
}

static void unpack_pixel_to_rgba8(const uint8_t *src, GLenum fmt, GLenum type, uint8_t dst[4])
{
    uint8_t r = 0, g = 0, b = 0, a = 255;

    if (type == GL_UNSIGNED_BYTE) {
        switch (fmt) {
            case GL_RGBA:            r = src[0]; g = src[1]; b = src[2]; a = src[3]; break;
            case GL_BGRA_EXT:        b = src[0]; g = src[1]; r = src[2]; a = src[3]; break;
            case GL_RGB:             r = src[0]; g = src[1]; b = src[2]; a = 255;    break;
            case GL_BGR_EXT:         b = src[0]; g = src[1]; r = src[2]; a = 255;    break;
            case GL_RG:              r = src[0]; g = src[1]; b = 0;      a = 255;    break;
            case GL_RED:             r = src[0]; g = 0;      b = 0;      a = 255;    break;
            case GL_ALPHA:           r = 255;    g = 255;    b = 255;    a = src[0]; break;
            case GL_LUMINANCE:       r = g = b = src[0];                 a = 255;    break;
            case GL_LUMINANCE_ALPHA: r = g = b = src[0];                 a = src[1]; break;
            default:                 r = src[0]; g = src[0]; b = src[0]; a = 255;    break;
        }
    } else if (type == GL_UNSIGNED_SHORT_5_6_5) {
        uint16_t v = *(const uint16_t *)src;
        r = (uint8_t)(((v >> 11) & 0x1F) * 255 / 31);
        g = (uint8_t)(((v >>  5) & 0x3F) * 255 / 63);
        b = (uint8_t)(( v        & 0x1F) * 255 / 31);
        a = 255;
    } else if (type == GL_UNSIGNED_SHORT_4_4_4_4) {
        uint16_t v = *(const uint16_t *)src;
        r = (uint8_t)(((v >> 12) & 0xF) * 17);
        g = (uint8_t)(((v >>  8) & 0xF) * 17);
        b = (uint8_t)(((v >>  4) & 0xF) * 17);
        a = (uint8_t)(( v        & 0xF) * 17);
    } else if (type == GL_UNSIGNED_SHORT_5_5_5_1) {
        uint16_t v = *(const uint16_t *)src;
        r = (uint8_t)(((v >> 11) & 0x1F) * 255 / 31);
        g = (uint8_t)(((v >>  6) & 0x1F) * 255 / 31);
        b = (uint8_t)(((v >>  1) & 0x1F) * 255 / 31);
        a = (v & 1) ? 255 : 0;
    } else if (type == GL_UNSIGNED_INT_8_8_8_8_REV) {
        uint32_t v = *(const uint32_t *)src;
        if (fmt == GL_BGRA_EXT) {
            b = (uint8_t)(v & 0xFF); g = (uint8_t)((v >> 8) & 0xFF);
            r = (uint8_t)((v >> 16) & 0xFF); a = (uint8_t)((v >> 24) & 0xFF);
        } else {
            r = (uint8_t)(v & 0xFF); g = (uint8_t)((v >> 8) & 0xFF);
            b = (uint8_t)((v >> 16) & 0xFF); a = (uint8_t)((v >> 24) & 0xFF);
        }
    } else if (type == GL_FLOAT) {
        const float *fp = (const float *)src;
        int c = format_components(fmt);
        r = (uint8_t)(r9200_clampf(fp[0], 0.0f, 1.0f) * 255.0f + 0.5f);
        g = (c >= 2) ? (uint8_t)(r9200_clampf(fp[1], 0.0f, 1.0f) * 255.0f + 0.5f) : 0;
        b = (c >= 3) ? (uint8_t)(r9200_clampf(fp[2], 0.0f, 1.0f) * 255.0f + 0.5f) : 0;
        a = (c >= 4) ? (uint8_t)(r9200_clampf(fp[3], 0.0f, 1.0f) * 255.0f + 0.5f) : 255;
    } else if (type == GL_HALF_FLOAT) {
        const uint16_t *hp = (const uint16_t *)src;
        int c = format_components(fmt);
        r = (uint8_t)(r9200_clampf(half_to_float(hp[0]), 0.0f, 1.0f) * 255.0f + 0.5f);
        g = (c >= 2) ? (uint8_t)(r9200_clampf(half_to_float(hp[1]), 0.0f, 1.0f) * 255.0f + 0.5f) : 0;
        b = (c >= 3) ? (uint8_t)(r9200_clampf(half_to_float(hp[2]), 0.0f, 1.0f) * 255.0f + 0.5f) : 0;
        a = (c >= 4) ? (uint8_t)(r9200_clampf(half_to_float(hp[3]), 0.0f, 1.0f) * 255.0f + 0.5f) : 255;
    } else if (type == GL_UNSIGNED_SHORT) {
        const uint16_t *sp = (const uint16_t *)src;
        int c = format_components(fmt);
        r = (uint8_t)(sp[0] >> 8);
        g = (c >= 2) ? (uint8_t)(sp[1] >> 8) : 0;
        b = (c >= 3) ? (uint8_t)(sp[2] >> 8) : 0;
        a = (c >= 4) ? (uint8_t)(sp[3] >> 8) : 255;
    }

    dst[0] = r; dst[1] = g; dst[2] = b; dst[3] = a;
}

static void upload_tex_rect(MesaContext ctx, R9200Texture *t,
                            int xoff, int yoff, int w, int h,
                            GLenum format, GLenum type, const void *pixels)
{
    const uint8_t *base = (const uint8_t *)pixels;
    int bpp, row_pixels, align, src_stride;

    if (!t || !t->rgba || w <= 0 || h <= 0) return;
    if (ctx->bound_pbo_unpack != 0) {
        R9200Buffer *pbo = r9200_find_buffer(ctx, ctx->bound_pbo_unpack);
        if (!pbo || !pbo->data) return;
        base = pbo->data + (uintptr_t)pixels;
    }
    if (!base) return;

    bpp = type_bytes_per_pixel(format, type);
    row_pixels = (ctx->unpack_row_length > 0) ? ctx->unpack_row_length : w;
    align = (ctx->unpack_alignment > 0) ? ctx->unpack_alignment : 4;
    src_stride = ((row_pixels * bpp + align - 1) / align) * align;

    base += (size_t)ctx->unpack_skip_rows * (size_t)src_stride +
            (size_t)ctx->unpack_skip_pixels * (size_t)bpp;

    /* Fast path: tightly packed RGBA8 */
    if (format == GL_RGBA && type == GL_UNSIGNED_BYTE) {
        for (int y = 0; y < h; y++) {
            int dy = yoff + y;
            if (dy < 0 || dy >= t->height) continue;
            int cw = w;
            if (xoff + cw > t->width) cw = t->width - xoff;
            if (cw <= 0) continue;
            r9200_memcpy(t->rgba + ((size_t)dy * (size_t)t->width + (size_t)xoff) * 4,
                         base + (size_t)y * (size_t)src_stride,
                         (size_t)cw * 4);
        }
    } else {
        for (int y = 0; y < h; y++) {
            int dy = yoff + y;
            if (dy < 0 || dy >= t->height) continue;
            const uint8_t *srow = base + (size_t)y * (size_t)src_stride;
            uint8_t *drow = t->rgba + ((size_t)dy * (size_t)t->width + (size_t)xoff) * 4;
            for (int x = 0; x < w; x++) {
                if (xoff + x < 0 || xoff + x >= t->width) continue;
                unpack_pixel_to_rgba8(srow + x * bpp, format, type, drow + x * 4);
            }
        }
    }
    t->w3d_dirty = 1;
}

static void tex_alloc_storage(R9200Texture *t, GLenum internalformat, int w, int h)
{
    if (!t || w <= 0 || h <= 0) return;
    if (t->width != w || t->height != h || !t->rgba) {
        r9200_w3d_tex_destroy(t);
        r9200_free(t->rgba);
        r9200_free(t->w3d_padded);
        t->w3d_padded = NULL;
        t->rgba = (uint8_t *)r9200_calloc((size_t)w * (size_t)h, 4);
        t->width  = w;
        t->height = h;
    }
    t->internal_format = internalformat;
    t->is_srgb = (internalformat == GL_SRGB8_ALPHA8 || internalformat == GL_SRGB8 || internalformat == GL_SRGB);
    t->w3d_dirty = 1;
}

void r9200_glTexStorage2D(GLenum target, GLsizei levels, GLenum internalformat,
                          GLsizei width, GLsizei height)
{
    MesaContext ctx = r9200_get_current_ctx();
    GLuint *slot;
    R9200Texture *t;
    if (!ctx || width <= 0 || height <= 0) return;
    slot = get_tex_slot(ctx, target);
    t = r9200_find_texture(ctx, *slot);
    if (!t) return;
    t->target = target;
    t->levels = levels > 0 ? levels : 1;
    tex_alloc_storage(t, internalformat, width, height);
}

void r9200_glTexStorage3D(GLenum target, GLsizei levels, GLenum internalformat,
                          GLsizei width, GLsizei height, GLsizei depth)
{
    MesaContext ctx = r9200_get_current_ctx();
    GLuint *slot;
    R9200Texture *t;
    if (!ctx || width <= 0 || height <= 0) return;
    slot = get_tex_slot(ctx, target);
    t = r9200_find_texture(ctx, *slot);
    if (!t) return;
    t->target = target;
    t->depth  = depth > 0 ? depth : 1;
    t->levels = levels > 0 ? levels : 1;
    tex_alloc_storage(t, internalformat, width, height);
}

void r9200_glTexImage2D(GLenum target, GLint level, GLint internalformat,
                        GLsizei width, GLsizei height, GLint border,
                        GLenum format, GLenum type, const void *pixels)
{
    MesaContext ctx = r9200_get_current_ctx();
    GLuint *slot;
    R9200Texture *t;
    (void)border;
    if (!ctx || level != 0) return; /* Only level 0 stored; R200/egui uses base level */
    if (target >= GL_TEXTURE_CUBE_MAP_POSITIVE_X && target <= GL_TEXTURE_CUBE_MAP_NEGATIVE_Z)
        slot = get_tex_slot(ctx, GL_TEXTURE_CUBE_MAP);
    else
        slot = get_tex_slot(ctx, target);
    t = r9200_find_texture(ctx, *slot);
    if (!t) return;
    tex_alloc_storage(t, (GLenum)internalformat, width, height);
    if (pixels || ctx->bound_pbo_unpack != 0)
        upload_tex_rect(ctx, t, 0, 0, width, height, format, type, pixels);
}

void r9200_glTexSubImage2D(GLenum target, GLint level, GLint xoffset, GLint yoffset,
                           GLsizei width, GLsizei height, GLenum format, GLenum type,
                           const void *pixels)
{
    MesaContext ctx = r9200_get_current_ctx();
    GLuint *slot;
    R9200Texture *t;
    if (!ctx || level != 0) return;
    slot = get_tex_slot(ctx, target);
    t = r9200_find_texture(ctx, *slot);
    if (!t) return;
    upload_tex_rect(ctx, t, xoffset, yoffset, width, height, format, type, pixels);
}

void r9200_glTexSubImage3D(GLenum target, GLint level, GLint xoffset, GLint yoffset, GLint zoffset,
                           GLsizei width, GLsizei height, GLsizei depth, GLenum format, GLenum type,
                           const void *pixels)
{
    (void)depth;
    if (zoffset == 0)
        r9200_glTexSubImage2D(target, level, xoffset, yoffset, width, height, format, type, pixels);
}

void r9200_glCopyTexSubImage2D(GLenum target, GLint level, GLint xoffset, GLint yoffset,
                               GLint x, GLint y, GLsizei width, GLsizei height)
{
    MesaContext ctx = r9200_get_current_ctx();
    R9200RenderTarget src;
    R9200Texture *dst;
    if (!ctx || level != 0) return;
    dst = r9200_find_texture(ctx, *get_tex_slot(ctx, target));
    if (!dst || !dst->rgba) return;
    if (!r9200_get_render_target(ctx, ctx->bound_read_fbo, &src)) return;
    if (src.is_default_fbo && src.drawable && src.drawable->hw_dirty)
        r9200_w3d_sync_to_cpu(src.drawable);

    for (int row = 0; row < height; row++) {
        int sy = src.is_default_fbo ? (src.height - 1 - (y + row)) : (y + row);
        int dy = yoffset + row;
        if (sy < 0 || sy >= src.height || dy < 0 || dy >= dst->height) continue;
        for (int col = 0; col < width; col++) {
            int sx = x + col, dx = xoffset + col;
            if (sx < 0 || sx >= src.width || dx < 0 || dx >= dst->width) continue;
            r9200_memcpy(dst->rgba + ((size_t)dy * dst->width + dx) * 4,
                         src.rgba  + ((size_t)sy * src.width  + sx) * 4, 4);
        }
    }
    dst->w3d_dirty = 1;
}

void r9200_glTexParameteri(GLenum target, GLenum pname, GLint param)
{
    MesaContext ctx = r9200_get_current_ctx();
    R9200Texture *t;
    if (!ctx) return;
    t = r9200_find_texture(ctx, *get_tex_slot(ctx, target));
    if (!t) return;
    switch (pname) {
        case GL_TEXTURE_MIN_FILTER: t->min_filter = (GLenum)param; break;
        case GL_TEXTURE_MAG_FILTER: t->mag_filter = (GLenum)param; break;
        case GL_TEXTURE_WRAP_S:     t->wrap_s = (GLenum)param; break;
        case GL_TEXTURE_WRAP_T:     t->wrap_t = (GLenum)param; break;
        case GL_TEXTURE_WRAP_R:     t->wrap_r = (GLenum)param; break;
        case GL_TEXTURE_SWIZZLE_R:  t->swizzle[0] = (GLenum)param; break;
        case GL_TEXTURE_SWIZZLE_G:  t->swizzle[1] = (GLenum)param; break;
        case GL_TEXTURE_SWIZZLE_B:  t->swizzle[2] = (GLenum)param; break;
        case GL_TEXTURE_SWIZZLE_A:  t->swizzle[3] = (GLenum)param; break;
        default: break;
    }
}

void r9200_glTexParameterf(GLenum target, GLenum pname, GLfloat param)
{
    r9200_glTexParameteri(target, pname, (GLint)param);
}

void r9200_glTexParameteriv(GLenum target, GLenum pname, const GLint *params)
{
    if (params) r9200_glTexParameteri(target, pname, params[0]);
}

void r9200_glTexParameterfv(GLenum target, GLenum pname, const GLfloat *params)
{
    if (params) r9200_glTexParameterf(target, pname, params[0]);
}

void r9200_glGenerateMipmap(GLenum target)
{
    (void)target;
}

/* Samplers */
void r9200_glGenSamplers(GLsizei count, GLuint *samplers)
{
    MesaContext ctx = r9200_get_current_ctx();
    if (!ctx || !samplers || count <= 0) return;
    for (GLsizei i = 0; i < count; i++) {
        GLuint id = alloc_id((void **)ctx->samplers, &ctx->next_samp_id);
        if (id == 0) { samplers[i] = 0; continue; }
        R9200Sampler *s = (R9200Sampler *)r9200_calloc(1, sizeof(*s));
        if (!s) { samplers[i] = 0; continue; }
        s->id = id;
        s->min_filter = GL_NEAREST_MIPMAP_LINEAR;
        s->mag_filter = GL_LINEAR;
        s->wrap_s = s->wrap_t = s->wrap_r = GL_REPEAT;
        ctx->samplers[id] = s;
        samplers[i] = id;
    }
}

void r9200_glDeleteSamplers(GLsizei count, const GLuint *samplers)
{
    MesaContext ctx = r9200_get_current_ctx();
    if (!ctx || !samplers || count <= 0) return;
    for (GLsizei i = 0; i < count; i++) {
        GLuint id = samplers[i];
        R9200Sampler *s = r9200_find_sampler(ctx, id);
        if (!s) continue;
        for (int u = 0; u < R9200_MAX_TEX_UNITS; u++)
            if (ctx->bound_sampler[u] == id) ctx->bound_sampler[u] = 0;
        r9200_free(s);
        ctx->samplers[id] = NULL;
    }
}

void r9200_glBindSampler(GLuint unit, GLuint sampler)
{
    MesaContext ctx = r9200_get_current_ctx();
    if (ctx && unit < R9200_MAX_TEX_UNITS)
        ctx->bound_sampler[unit] = sampler;
}

void r9200_glSamplerParameteri(GLuint sampler, GLenum pname, GLint param)
{
    MesaContext ctx = r9200_get_current_ctx();
    R9200Sampler *s = r9200_find_sampler(ctx, sampler);
    if (!s) return;
    switch (pname) {
        case GL_TEXTURE_MIN_FILTER: s->min_filter = (GLenum)param; break;
        case GL_TEXTURE_MAG_FILTER: s->mag_filter = (GLenum)param; break;
        case GL_TEXTURE_WRAP_S:     s->wrap_s = (GLenum)param; break;
        case GL_TEXTURE_WRAP_T:     s->wrap_t = (GLenum)param; break;
        case GL_TEXTURE_WRAP_R:     s->wrap_r = (GLenum)param; break;
        default: break;
    }
}

void r9200_glSamplerParameterf(GLuint sampler, GLenum pname, GLfloat param)
{
    r9200_glSamplerParameteri(sampler, pname, (GLint)param);
}

void r9200_glSamplerParameteriv(GLuint sampler, GLenum pname, const GLint *param)
{
    if (param) r9200_glSamplerParameteri(sampler, pname, param[0]);
}

void r9200_glSamplerParameterfv(GLuint sampler, GLenum pname, const GLfloat *param)
{
    if (param) r9200_glSamplerParameterf(sampler, pname, param[0]);
}

/* --------------------------------------------------------------------------
 * Renderbuffers & Framebuffer Objects (FBO)
 * -------------------------------------------------------------------------- */

void r9200_glGenRenderbuffers(GLsizei n, GLuint *renderbuffers)
{
    MesaContext ctx = r9200_get_current_ctx();
    if (!ctx || !renderbuffers || n <= 0) return;
    for (GLsizei i = 0; i < n; i++) {
        GLuint id = alloc_id((void **)ctx->rbos, &ctx->next_rbo_id);
        if (id == 0) { renderbuffers[i] = 0; continue; }
        R9200Renderbuffer *r = (R9200Renderbuffer *)r9200_calloc(1, sizeof(*r));
        if (!r) { renderbuffers[i] = 0; continue; }
        r->id = id;
        ctx->rbos[id] = r;
        renderbuffers[i] = id;
    }
}

void r9200_glDeleteRenderbuffers(GLsizei n, const GLuint *renderbuffers)
{
    MesaContext ctx = r9200_get_current_ctx();
    if (!ctx || !renderbuffers || n <= 0) return;
    for (GLsizei i = 0; i < n; i++) {
        GLuint id = renderbuffers[i];
        R9200Renderbuffer *r = r9200_find_rbo(ctx, id);
        if (!r) continue;
        if (ctx->bound_rbo == id) ctx->bound_rbo = 0;
        r9200_free(r->rgba);
        r9200_free(r->depth);
        r9200_free(r);
        ctx->rbos[id] = NULL;
    }
}

void r9200_glBindRenderbuffer(GLenum target, GLuint renderbuffer)
{
    MesaContext ctx = r9200_get_current_ctx();
    (void)target;
    if (!ctx) return;
    ctx->bound_rbo = renderbuffer;
}

void r9200_glRenderbufferStorage(GLenum target, GLenum internalformat, GLsizei width, GLsizei height)
{
    MesaContext ctx = r9200_get_current_ctx();
    R9200Renderbuffer *r;
    (void)target;
    if (!ctx || width <= 0 || height <= 0) return;
    r = r9200_find_rbo(ctx, ctx->bound_rbo);
    if (!r) return;
    r9200_free(r->rgba);  r->rgba  = NULL;
    r9200_free(r->depth); r->depth = NULL;
    r->internal_format = internalformat;
    r->width  = width;
    r->height = height;
    if (internalformat == GL_DEPTH_COMPONENT16 ||
        internalformat == GL_DEPTH_COMPONENT24 ||
        internalformat == GL_DEPTH_COMPONENT32F ||
        internalformat == GL_DEPTH24_STENCIL8 ||
        internalformat == GL_DEPTH32F_STENCIL8 ||
        internalformat == GL_DEPTH_COMPONENT) {
        r->depth = (float *)r9200_alloc((size_t)width * (size_t)height * sizeof(float));
        if (r->depth) {
            for (size_t i = 0; i < (size_t)width * (size_t)height; i++) r->depth[i] = 1.0f;
        }
    } else {
        r->rgba = (uint8_t *)r9200_calloc((size_t)width * (size_t)height, 4);
    }
}

void r9200_glRenderbufferStorageMultisample(GLenum target, GLsizei samples, GLenum internalformat,
                                            GLsizei width, GLsizei height)
{
    (void)samples;
    r9200_glRenderbufferStorage(target, internalformat, width, height);
}

void r9200_glGenFramebuffers(GLsizei n, GLuint *framebuffers)
{
    MesaContext ctx = r9200_get_current_ctx();
    if (!ctx || !framebuffers || n <= 0) return;
    for (GLsizei i = 0; i < n; i++) {
        GLuint id = alloc_id((void **)ctx->fbos, &ctx->next_fbo_id);
        if (id == 0) { framebuffers[i] = 0; continue; }
        R9200FBO *f = (R9200FBO *)r9200_calloc(1, sizeof(*f));
        if (!f) { framebuffers[i] = 0; continue; }
        f->id = id;
        f->draw_buffers[0] = GL_COLOR_ATTACHMENT0;
        f->num_draw_buffers = 1;
        f->read_buffer = GL_COLOR_ATTACHMENT0;
        ctx->fbos[id] = f;
        framebuffers[i] = id;
    }
}

void r9200_glDeleteFramebuffers(GLsizei n, const GLuint *framebuffers)
{
    MesaContext ctx = r9200_get_current_ctx();
    if (!ctx || !framebuffers || n <= 0) return;
    for (GLsizei i = 0; i < n; i++) {
        GLuint id = framebuffers[i];
        R9200FBO *f = r9200_find_fbo(ctx, id);
        if (!f) continue;
        if (ctx->bound_draw_fbo == id) ctx->bound_draw_fbo = 0;
        if (ctx->bound_read_fbo == id) ctx->bound_read_fbo = 0;
        r9200_free(f);
        ctx->fbos[id] = NULL;
    }
}

void r9200_glBindFramebuffer(GLenum target, GLuint framebuffer)
{
    MesaContext ctx = r9200_get_current_ctx();
    if (!ctx) return;
    if (target == GL_FRAMEBUFFER || target == GL_DRAW_FRAMEBUFFER)
        ctx->bound_draw_fbo = framebuffer;
    if (target == GL_FRAMEBUFFER || target == GL_READ_FRAMEBUFFER)
        ctx->bound_read_fbo = framebuffer;
}

static R9200FBO *target_fbo(MesaContext ctx, GLenum target)
{
    GLuint id = (target == GL_READ_FRAMEBUFFER) ? ctx->bound_read_fbo : ctx->bound_draw_fbo;
    return r9200_find_fbo(ctx, id);
}

void r9200_glFramebufferTexture2D(GLenum target, GLenum attachment, GLenum textarget,
                                  GLuint texture, GLint level)
{
    MesaContext ctx = r9200_get_current_ctx();
    R9200FBO *f = ctx ? target_fbo(ctx, target) : NULL;
    (void)textarget;
    if (!f) return;
    if (attachment >= GL_COLOR_ATTACHMENT0 && attachment < GL_COLOR_ATTACHMENT0 + R9200_MAX_COLOR_ATTACH) {
        int idx = (int)(attachment - GL_COLOR_ATTACHMENT0);
        f->color_type[idx]  = texture ? GL_TEXTURE : GL_NONE;
        f->color_obj[idx]   = texture;
        f->color_level[idx] = level;
    } else if (attachment == GL_DEPTH_ATTACHMENT || attachment == GL_DEPTH_STENCIL_ATTACHMENT) {
        f->depth_type = texture ? GL_TEXTURE : GL_NONE;
        f->depth_obj  = texture;
    }
}

void r9200_glFramebufferTextureLayer(GLenum target, GLenum attachment, GLuint texture,
                                     GLint level, GLint layer)
{
    (void)layer;
    r9200_glFramebufferTexture2D(target, attachment, GL_TEXTURE_2D_ARRAY, texture, level);
}

void r9200_glFramebufferRenderbuffer(GLenum target, GLenum attachment, GLenum renderbuffertarget,
                                     GLuint renderbuffer)
{
    MesaContext ctx = r9200_get_current_ctx();
    R9200FBO *f = ctx ? target_fbo(ctx, target) : NULL;
    (void)renderbuffertarget;
    if (!f) return;
    if (attachment >= GL_COLOR_ATTACHMENT0 && attachment < GL_COLOR_ATTACHMENT0 + R9200_MAX_COLOR_ATTACH) {
        int idx = (int)(attachment - GL_COLOR_ATTACHMENT0);
        f->color_type[idx] = renderbuffer ? GL_RENDERBUFFER : GL_NONE;
        f->color_obj[idx]  = renderbuffer;
    } else if (attachment == GL_DEPTH_ATTACHMENT || attachment == GL_DEPTH_STENCIL_ATTACHMENT) {
        f->depth_type = renderbuffer ? GL_RENDERBUFFER : GL_NONE;
        f->depth_obj  = renderbuffer;
    }
}

GLenum r9200_glCheckFramebufferStatus(GLenum target)
{
    MesaContext ctx = r9200_get_current_ctx();
    GLuint id;
    if (!ctx) return GL_FRAMEBUFFER_COMPLETE;
    id = (target == GL_READ_FRAMEBUFFER) ? ctx->bound_read_fbo : ctx->bound_draw_fbo;
    if (id == 0) return GL_FRAMEBUFFER_COMPLETE;
    R9200FBO *f = r9200_find_fbo(ctx, id);
    if (!f) return GL_FRAMEBUFFER_INCOMPLETE_ATTACHMENT;
    if (f->color_type[0] != GL_NONE || f->depth_type != GL_NONE)
        return GL_FRAMEBUFFER_COMPLETE;
    return GL_FRAMEBUFFER_INCOMPLETE_MISSING_ATTACHMENT;
}

void r9200_glBlitFramebuffer(GLint srcX0, GLint srcY0, GLint srcX1, GLint srcY1,
                             GLint dstX0, GLint dstY0, GLint dstX1, GLint dstY1,
                             GLbitfield mask, GLenum filter)
{
    MesaContext ctx = r9200_get_current_ctx();
    R9200RenderTarget src, dst;
    if (!ctx || !(mask & GL_COLOR_BUFFER_BIT)) return;
    if (!r9200_get_render_target(ctx, ctx->bound_read_fbo, &src)) return;
    if (!r9200_get_render_target(ctx, ctx->bound_draw_fbo, &dst)) return;

    if (src.is_default_fbo && src.drawable && src.drawable->hw_dirty)
        r9200_w3d_sync_to_cpu(src.drawable);
    if (dst.is_default_fbo && dst.drawable && dst.drawable->hw_dirty)
        r9200_w3d_sync_to_cpu(dst.drawable);

    r9200_sw_blit_fbo(&src, &dst, srcX0, srcY0, srcX1, srcY1, dstX0, dstY0, dstX1, dstY1, filter);
    if (dst.tex) dst.tex->w3d_dirty = 1;
    if (dst.is_default_fbo && dst.drawable) {
        dst.drawable->cpu_dirty = 1;
        dst.drawable->hw_dirty  = 0;
    }
}

void r9200_glReadPixels(GLint x, GLint y, GLsizei width, GLsizei height,
                        GLenum format, GLenum type, void *pixels)
{
    MesaContext ctx = r9200_get_current_ctx();
    R9200RenderTarget src;
    uint8_t *dst_base = (uint8_t *)pixels;
    int bpp, row_pixels, align, dst_stride;

    if (!ctx || width <= 0 || height <= 0) return;
    if (ctx->bound_pbo_pack != 0) {
        R9200Buffer *pbo = r9200_find_buffer(ctx, ctx->bound_pbo_pack);
        if (!pbo || !pbo->data) return;
        dst_base = pbo->data + (uintptr_t)pixels;
    }
    if (!dst_base) return;
    if (!r9200_get_render_target(ctx, ctx->bound_read_fbo, &src)) return;

    if (src.is_default_fbo && src.drawable && src.drawable->hw_dirty)
        r9200_w3d_sync_to_cpu(src.drawable);

    bpp = type_bytes_per_pixel(format, type);
    row_pixels = (ctx->pack_row_length > 0) ? ctx->pack_row_length : width;
    align = (ctx->pack_alignment > 0) ? ctx->pack_alignment : 4;
    dst_stride = ((row_pixels * bpp + align - 1) / align) * align;

    dst_base += (size_t)ctx->pack_skip_rows * (size_t)dst_stride +
                (size_t)ctx->pack_skip_pixels * (size_t)bpp;

    for (int row = 0; row < height; row++) {
        int sy = src.is_default_fbo ? (src.height - 1 - (y + row)) : (y + row);
        uint8_t *drow = dst_base + (size_t)row * (size_t)dst_stride;
        if (sy < 0 || sy >= src.height) {
            r9200_memset(drow, 0, (size_t)width * (size_t)bpp);
            continue;
        }
        for (int col = 0; col < width; col++) {
            int sx = x + col;
            uint8_t rgba[4] = { 0, 0, 0, 255 };
            if (sx >= 0 && sx < src.width)
                r9200_memcpy(rgba, src.rgba + ((size_t)sy * src.width + sx) * 4, 4);
            if (format == GL_RGBA && type == GL_UNSIGNED_BYTE) {
                r9200_memcpy(drow + col * 4, rgba, 4);
            } else if (format == GL_BGRA_EXT && type == GL_UNSIGNED_BYTE) {
                drow[col * 4 + 0] = rgba[2]; drow[col * 4 + 1] = rgba[1];
                drow[col * 4 + 2] = rgba[0]; drow[col * 4 + 3] = rgba[3];
            } else if (format == GL_RGB && type == GL_UNSIGNED_BYTE) {
                drow[col * 3 + 0] = rgba[0]; drow[col * 3 + 1] = rgba[1]; drow[col * 3 + 2] = rgba[2];
            } else {
                drow[col * bpp] = rgba[0];
            }
        }
    }
}
