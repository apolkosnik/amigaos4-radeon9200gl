/* SPDX-License-Identifier: MIT */
#include "r9200_internal.h"
#include "r9200_libc.h"

static void mat4_identity(float m[16])
{
    r9200_memset(m, 0, 16 * sizeof(float));
    m[0] = m[5] = m[10] = m[15] = 1.0f;
}

static void mat4_mul(float out[16], const float a[16], const float b[16])
{
    float r[16];
    for (int col = 0; col < 4; col++) {
        for (int row = 0; row < 4; row++) {
            r[col * 4 + row] =
                a[0 * 4 + row] * b[col * 4 + 0] +
                a[1 * 4 + row] * b[col * 4 + 1] +
                a[2 * 4 + row] * b[col * 4 + 2] +
                a[3 * 4 + row] * b[col * 4 + 3];
        }
    }
    r9200_memcpy(out, r, 16 * sizeof(float));
}

static float *cur_matrix(MesaContext ctx)
{
    switch (ctx->matrix_mode) {
        case GL_PROJECTION: return ctx->proj_stack[ctx->proj_top];
        case GL_TEXTURE:    return ctx->tex_stack[ctx->tex_top];
        default:            return ctx->mv_stack[ctx->mv_top];
    }
}

void r9200_fixed_init(MesaContext ctx)
{
    ctx->matrix_mode = GL_MODELVIEW;
    ctx->mv_top = ctx->proj_top = ctx->tex_top = 0;
    mat4_identity(ctx->mv_stack[0]);
    mat4_identity(ctx->proj_stack[0]);
    mat4_identity(ctx->tex_stack[0]);
    ctx->cur_color[0] = ctx->cur_color[1] = ctx->cur_color[2] = ctx->cur_color[3] = 1.0f;
    ctx->cur_tex[0] = ctx->cur_tex[1] = 0.0f;
}

void r9200_fixed_get_mvp(MesaContext ctx, float out_mvp[16])
{
    mat4_mul(out_mvp, ctx->proj_stack[ctx->proj_top], ctx->mv_stack[ctx->mv_top]);
}

void r9200_glMatrixMode(GLenum mode)
{
    MesaContext ctx = r9200_get_current_ctx();
    if (ctx) ctx->matrix_mode = mode;
}

void r9200_glLoadIdentity(void)
{
    MesaContext ctx = r9200_get_current_ctx();
    if (ctx) mat4_identity(cur_matrix(ctx));
}

void r9200_glLoadMatrixf(const GLfloat *m)
{
    MesaContext ctx = r9200_get_current_ctx();
    if (ctx && m) r9200_memcpy(cur_matrix(ctx), m, 16 * sizeof(float));
}

void r9200_glLoadMatrixd(const GLdouble *m)
{
    MesaContext ctx = r9200_get_current_ctx();
    if (!ctx || !m) return;
    float *dst = cur_matrix(ctx);
    for (int i = 0; i < 16; i++) dst[i] = (float)m[i];
}

void r9200_glMultMatrixf(const GLfloat *m)
{
    MesaContext ctx = r9200_get_current_ctx();
    if (ctx && m) mat4_mul(cur_matrix(ctx), cur_matrix(ctx), m);
}

void r9200_glMultMatrixd(const GLdouble *m)
{
    float fm[16];
    if (!m) return;
    for (int i = 0; i < 16; i++) fm[i] = (float)m[i];
    r9200_glMultMatrixf(fm);
}

void r9200_glPushMatrix(void)
{
    MesaContext ctx = r9200_get_current_ctx();
    if (!ctx) return;
    if (ctx->matrix_mode == GL_PROJECTION && ctx->proj_top + 1 < R9200_MAX_MATRIX_STACK) {
        r9200_memcpy(ctx->proj_stack[ctx->proj_top + 1], ctx->proj_stack[ctx->proj_top], 64);
        ctx->proj_top++;
    } else if (ctx->matrix_mode == GL_TEXTURE && ctx->tex_top + 1 < R9200_MAX_MATRIX_STACK) {
        r9200_memcpy(ctx->tex_stack[ctx->tex_top + 1], ctx->tex_stack[ctx->tex_top], 64);
        ctx->tex_top++;
    } else if (ctx->mv_top + 1 < R9200_MAX_MATRIX_STACK) {
        r9200_memcpy(ctx->mv_stack[ctx->mv_top + 1], ctx->mv_stack[ctx->mv_top], 64);
        ctx->mv_top++;
    }
}

void r9200_glPopMatrix(void)
{
    MesaContext ctx = r9200_get_current_ctx();
    if (!ctx) return;
    if (ctx->matrix_mode == GL_PROJECTION && ctx->proj_top > 0) ctx->proj_top--;
    else if (ctx->matrix_mode == GL_TEXTURE && ctx->tex_top > 0) ctx->tex_top--;
    else if (ctx->mv_top > 0) ctx->mv_top--;
}

void r9200_glOrtho(GLdouble left, GLdouble right, GLdouble bottom, GLdouble top,
                   GLdouble zNear, GLdouble zFar)
{
    float m[16];
    mat4_identity(m);
    if (right == left || top == bottom || zFar == zNear) return;
    m[0]  = (float)(2.0 / (right - left));
    m[5]  = (float)(2.0 / (top - bottom));
    m[10] = (float)(-2.0 / (zFar - zNear));
    m[12] = (float)(-(right + left) / (right - left));
    m[13] = (float)(-(top + bottom) / (top - bottom));
    m[14] = (float)(-(zFar + zNear) / (zFar - zNear));
    r9200_glMultMatrixf(m);
}

void r9200_glFrustum(GLdouble left, GLdouble right, GLdouble bottom, GLdouble top,
                     GLdouble zNear, GLdouble zFar)
{
    float m[16];
    r9200_memset(m, 0, sizeof(m));
    if (right == left || top == bottom || zFar == zNear || zNear <= 0.0) return;
    m[0]  = (float)(2.0 * zNear / (right - left));
    m[5]  = (float)(2.0 * zNear / (top - bottom));
    m[8]  = (float)((right + left) / (right - left));
    m[9]  = (float)((top + bottom) / (top - bottom));
    m[10] = (float)(-(zFar + zNear) / (zFar - zNear));
    m[11] = -1.0f;
    m[14] = (float)(-2.0 * zFar * zNear / (zFar - zNear));
    r9200_glMultMatrixf(m);
}

void r9200_glTranslatef(GLfloat x, GLfloat y, GLfloat z)
{
    float m[16];
    mat4_identity(m);
    m[12] = x; m[13] = y; m[14] = z;
    r9200_glMultMatrixf(m);
}

void r9200_glTranslated(GLdouble x, GLdouble y, GLdouble z)
{
    r9200_glTranslatef((GLfloat)x, (GLfloat)y, (GLfloat)z);
}

void r9200_glScalef(GLfloat x, GLfloat y, GLfloat z)
{
    float m[16];
    mat4_identity(m);
    m[0] = x; m[5] = y; m[10] = z;
    r9200_glMultMatrixf(m);
}

void r9200_glScaled(GLdouble x, GLdouble y, GLdouble z)
{
    r9200_glScalef((GLfloat)x, (GLfloat)y, (GLfloat)z);
}

void r9200_glRotatef(GLfloat angle, GLfloat x, GLfloat y, GLfloat z)
{
    float len = r9200_sqrtf(x * x + y * y + z * z);
    float rad = angle * 0.017453292519943295f;
    float c = r9200_cosf(rad), s = r9200_sinf(rad), ic = 1.0f - c;
    float m[16];
    if (len < 1e-6f) return;
    x /= len; y /= len; z /= len;
    mat4_identity(m);
    m[0]  = x * x * ic + c;     m[4]  = x * y * ic - z * s; m[8]  = x * z * ic + y * s;
    m[1]  = y * x * ic + z * s; m[5]  = y * y * ic + c;     m[9]  = y * z * ic - x * s;
    m[2]  = z * x * ic - y * s; m[6]  = z * y * ic + x * s; m[10] = z * z * ic + c;
    r9200_glMultMatrixf(m);
}

void r9200_glRotated(GLdouble angle, GLdouble x, GLdouble y, GLdouble z)
{
    r9200_glRotatef((GLfloat)angle, (GLfloat)x, (GLfloat)y, (GLfloat)z);
}

/* Immediate mode & legacy client arrays */
void r9200_glBegin(GLenum mode)
{
    MesaContext ctx = r9200_get_current_ctx();
    if (!ctx) return;
    ctx->in_begin   = 1;
    ctx->begin_mode = mode;
    ctx->imm_count  = 0;
}

void r9200_glEnd(void)
{
    MesaContext ctx = r9200_get_current_ctx();
    if (!ctx || !ctx->in_begin) return;
    ctx->in_begin = 0;
    if (ctx->imm_count > 0)
        r9200_draw_fixed_verts(ctx, ctx->begin_mode, ctx->imm_verts, ctx->imm_count);
    ctx->imm_count = 0;
}

static void emit_imm(MesaContext ctx, float x, float y, float z, float w)
{
    if (!ctx || !ctx->in_begin) return;
    if (ctx->imm_count >= ctx->imm_cap) {
        int ncap = ctx->imm_cap ? ctx->imm_cap * 2 : 256;
        R9200ImmVert *nv = (R9200ImmVert *)r9200_realloc(
            ctx->imm_verts, (size_t)ctx->imm_cap * sizeof(R9200ImmVert),
            (size_t)ncap * sizeof(R9200ImmVert));
        if (!nv) return;
        ctx->imm_verts = nv;
        ctx->imm_cap   = ncap;
    }
    R9200ImmVert *v = &ctx->imm_verts[ctx->imm_count++];
    v->x = x; v->y = y; v->z = z; v->w = w;
    v->r = ctx->cur_color[0]; v->g = ctx->cur_color[1];
    v->b = ctx->cur_color[2]; v->a = ctx->cur_color[3];
    v->u = ctx->cur_tex[0];   v->v = ctx->cur_tex[1];
}

void r9200_glVertex2f(GLfloat x, GLfloat y) { emit_imm(r9200_get_current_ctx(), x, y, 0.0f, 1.0f); }
void r9200_glVertex2i(GLint x, GLint y)     { emit_imm(r9200_get_current_ctx(), (float)x, (float)y, 0.0f, 1.0f); }
void r9200_glVertex3f(GLfloat x, GLfloat y, GLfloat z) { emit_imm(r9200_get_current_ctx(), x, y, z, 1.0f); }
void r9200_glVertex3fv(const GLfloat *v)    { if (v) emit_imm(r9200_get_current_ctx(), v[0], v[1], v[2], 1.0f); }
void r9200_glVertex4f(GLfloat x, GLfloat y, GLfloat z, GLfloat w) { emit_imm(r9200_get_current_ctx(), x, y, z, w); }

void r9200_glColor3f(GLfloat r, GLfloat g, GLfloat b)
{
    MesaContext ctx = r9200_get_current_ctx();
    if (ctx) { ctx->cur_color[0] = r; ctx->cur_color[1] = g; ctx->cur_color[2] = b; ctx->cur_color[3] = 1.0f; }
}
void r9200_glColor4f(GLfloat r, GLfloat g, GLfloat b, GLfloat a)
{
    MesaContext ctx = r9200_get_current_ctx();
    if (ctx) { ctx->cur_color[0] = r; ctx->cur_color[1] = g; ctx->cur_color[2] = b; ctx->cur_color[3] = a; }
}
void r9200_glColor3fv(const GLfloat *v) { if (v) r9200_glColor3f(v[0], v[1], v[2]); }
void r9200_glColor4fv(const GLfloat *v) { if (v) r9200_glColor4f(v[0], v[1], v[2], v[3]); }
void r9200_glColor3ub(GLubyte r, GLubyte g, GLubyte b) { r9200_glColor4f(r/255.0f, g/255.0f, b/255.0f, 1.0f); }
void r9200_glColor4ub(GLubyte r, GLubyte g, GLubyte b, GLubyte a) { r9200_glColor4f(r/255.0f, g/255.0f, b/255.0f, a/255.0f); }
void r9200_glColor4ubv(const GLubyte *v) { if (v) r9200_glColor4ub(v[0], v[1], v[2], v[3]); }

void r9200_glTexCoord2f(GLfloat s, GLfloat t)
{
    MesaContext ctx = r9200_get_current_ctx();
    if (ctx) { ctx->cur_tex[0] = s; ctx->cur_tex[1] = t; }
}
void r9200_glTexCoord2fv(const GLfloat *v) { if (v) r9200_glTexCoord2f(v[0], v[1]); }

void r9200_glEnableClientState(GLenum array)
{
    MesaContext ctx = r9200_get_current_ctx();
    if (!ctx) return;
    if (array == GL_VERTEX_ARRAY)        ctx->ff_vert_arr  = GL_TRUE;
    if (array == GL_COLOR_ARRAY)         ctx->ff_color_arr = GL_TRUE;
    if (array == GL_TEXTURE_COORD_ARRAY) ctx->ff_tex_arr   = GL_TRUE;
}

void r9200_glDisableClientState(GLenum array)
{
    MesaContext ctx = r9200_get_current_ctx();
    if (!ctx) return;
    if (array == GL_VERTEX_ARRAY)        ctx->ff_vert_arr  = GL_FALSE;
    if (array == GL_COLOR_ARRAY)         ctx->ff_color_arr = GL_FALSE;
    if (array == GL_TEXTURE_COORD_ARRAY) ctx->ff_tex_arr   = GL_FALSE;
}

void r9200_glVertexPointer(GLint size, GLenum type, GLsizei stride, const void *pointer)
{
    MesaContext ctx = r9200_get_current_ctx();
    if (!ctx) return;
    ctx->ff_vert_ptr.size = size; ctx->ff_vert_ptr.type = type;
    ctx->ff_vert_ptr.stride = stride; ctx->ff_vert_ptr.offset = (uintptr_t)pointer;
    ctx->ff_vert_ptr.buffer_id = ctx->bound_array_buf;
}

void r9200_glColorPointer(GLint size, GLenum type, GLsizei stride, const void *pointer)
{
    MesaContext ctx = r9200_get_current_ctx();
    if (!ctx) return;
    ctx->ff_color_ptr.size = size; ctx->ff_color_ptr.type = type;
    ctx->ff_color_ptr.normalized = (type == GL_UNSIGNED_BYTE);
    ctx->ff_color_ptr.stride = stride; ctx->ff_color_ptr.offset = (uintptr_t)pointer;
    ctx->ff_color_ptr.buffer_id = ctx->bound_array_buf;
}

void r9200_glTexCoordPointer(GLint size, GLenum type, GLsizei stride, const void *pointer)
{
    MesaContext ctx = r9200_get_current_ctx();
    if (!ctx) return;
    ctx->ff_tex_ptr.size = size; ctx->ff_tex_ptr.type = type;
    ctx->ff_tex_ptr.stride = stride; ctx->ff_tex_ptr.offset = (uintptr_t)pointer;
    ctx->ff_tex_ptr.buffer_id = ctx->bound_array_buf;
}
