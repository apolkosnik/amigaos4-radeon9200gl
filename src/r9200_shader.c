/* SPDX-License-Identifier: MIT */
#include "r9200_internal.h"
#include "r9200_libc.h"

/* --------------------------------------------------------------------------
 * Object lookups & cleanup
 * -------------------------------------------------------------------------- */

R9200Shader *r9200_find_shader(MesaContext ctx, GLuint id)
{
    if (!ctx || id == 0 || id >= R9200_MAX_OBJECTS) return NULL;
    return ctx->shaders[id];
}

R9200Program *r9200_find_program(MesaContext ctx, GLuint id)
{
    if (!ctx || id == 0 || id >= R9200_MAX_OBJECTS) return NULL;
    return ctx->programs[id];
}

void r9200_shader_destroy_all(MesaContext ctx)
{
    if (!ctx) return;
    for (GLuint i = 1; i < R9200_MAX_OBJECTS; i++) {
        if (ctx->shaders[i]) {
            r9200_free(ctx->shaders[i]->source);
            r9200_free(ctx->shaders[i]);
            ctx->shaders[i] = NULL;
        }
        if (ctx->programs[i]) {
            r9200_free(ctx->programs[i]);
            ctx->programs[i] = NULL;
        }
    }
}

/* --------------------------------------------------------------------------
 * Lightweight GLSL ES 3.00 / desktop GLSL lexer & reflection parser
 * -------------------------------------------------------------------------- */

static int is_space(char c)
{
    return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\f' || c == '\v';
}

static int is_ident_start(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
}

static int is_ident_char(char c)
{
    return is_ident_start(c) || (c >= '0' && c <= '9');
}

static const char *skip_ws_comments(const char *p)
{
    while (*p) {
        if (is_space(*p)) { p++; continue; }
        if (p[0] == '/' && p[1] == '/') {
            p += 2;
            while (*p && *p != '\n') p++;
            continue;
        }
        if (p[0] == '/' && p[1] == '*') {
            p += 2;
            while (*p && !(p[0] == '*' && p[1] == '/')) p++;
            if (*p) p += 2;
            continue;
        }
        if (*p == '#') {
            /* Preprocessor directive line */
            while (*p && *p != '\n') p++;
            continue;
        }
        break;
    }
    return p;
}

static const char *read_token(const char *p, char *buf, size_t cap)
{
    size_t n = 0;
    p = skip_ws_comments(p);
    if (!*p) { buf[0] = '\0'; return p; }

    if (is_ident_start(*p)) {
        while (is_ident_char(*p)) {
            if (n + 1 < cap) buf[n++] = *p;
            p++;
        }
    } else if (*p >= '0' && *p <= '9') {
        while ((*p >= '0' && *p <= '9') || *p == '.' || *p == 'x' || *p == 'X' ||
               (*p >= 'a' && *p <= 'f') || (*p >= 'A' && *p <= 'F') || *p == 'u' || *p == 'U') {
            if (n + 1 < cap) buf[n++] = *p;
            p++;
        }
    } else {
        if (cap > 1) buf[n++] = *p;
        p++;
    }
    buf[n] = '\0';
    return p;
}

static int parse_int_simple(const char *s)
{
    int neg = 0, v = 0;
    if (*s == '-') { neg = 1; s++; }
    while (*s >= '0' && *s <= '9') {
        v = v * 10 + (*s - '0');
        s++;
    }
    return neg ? -v : v;
}

static GLenum glsl_type_to_enum(const char *t)
{
    if (r9200_strcmp(t, "float") == 0)     return GL_FLOAT;
    if (r9200_strcmp(t, "vec2") == 0)      return GL_FLOAT_VEC2;
    if (r9200_strcmp(t, "vec3") == 0)      return GL_FLOAT_VEC3;
    if (r9200_strcmp(t, "vec4") == 0)      return GL_FLOAT_VEC4;
    if (r9200_strcmp(t, "int") == 0)       return GL_INT;
    if (r9200_strcmp(t, "ivec2") == 0)     return GL_INT_VEC2;
    if (r9200_strcmp(t, "ivec3") == 0)     return GL_INT_VEC3;
    if (r9200_strcmp(t, "ivec4") == 0)     return GL_INT_VEC4;
    if (r9200_strcmp(t, "uint") == 0)      return GL_UNSIGNED_INT;
    if (r9200_strcmp(t, "uvec2") == 0)     return GL_UNSIGNED_INT_VEC2;
    if (r9200_strcmp(t, "uvec3") == 0)     return GL_UNSIGNED_INT_VEC3;
    if (r9200_strcmp(t, "uvec4") == 0)     return GL_UNSIGNED_INT_VEC4;
    if (r9200_strcmp(t, "mat2") == 0)      return GL_FLOAT_MAT2;
    if (r9200_strcmp(t, "mat3") == 0)      return GL_FLOAT_MAT3;
    if (r9200_strcmp(t, "mat4") == 0)      return GL_FLOAT_MAT4;
    if (r9200_strcmp(t, "sampler2D") == 0 ||
        r9200_strcmp(t, "isampler2D") == 0 ||
        r9200_strcmp(t, "usampler2D") == 0 ||
        r9200_strcmp(t, "sampler2DShadow") == 0)
        return GL_SAMPLER_2D;
    if (r9200_strcmp(t, "samplerCube") == 0)     return GL_SAMPLER_CUBE;
    if (r9200_strcmp(t, "sampler3D") == 0)       return GL_SAMPLER_3D;
    if (r9200_strcmp(t, "sampler2DArray") == 0)  return GL_SAMPLER_2D_ARRAY;
    return GL_FLOAT;
}

static int is_precision_or_qualifier(const char *t)
{
    return r9200_strcmp(t, "highp") == 0 ||
           r9200_strcmp(t, "mediump") == 0 ||
           r9200_strcmp(t, "lowp") == 0 ||
           r9200_strcmp(t, "flat") == 0 ||
           r9200_strcmp(t, "smooth") == 0 ||
           r9200_strcmp(t, "noperspective") == 0 ||
           r9200_strcmp(t, "centroid") == 0 ||
           r9200_strcmp(t, "invariant") == 0 ||
           r9200_strcmp(t, "readonly") == 0 ||
           r9200_strcmp(t, "writeonly") == 0 ||
           r9200_strcmp(t, "coherent") == 0;
}

static void add_uniform(R9200Program *prog, const char *name, GLenum type)
{
    if (!prog || !name || !name[0]) return;
    /* Deduplicate if declared in both VS and FS */
    for (int i = 0; i < prog->num_uniforms; i++) {
        if (r9200_strcmp(prog->uniforms[i].name, name) == 0)
            return;
    }
    if (prog->num_uniforms >= R9200_MAX_UNIFORMS) return;
    R9200UniformInfo *u = &prog->uniforms[prog->num_uniforms];
    r9200_memset(u, 0, sizeof(*u));
    r9200_strncpy(u->name, name, sizeof(u->name));
    u->type     = type;
    u->location = prog->num_uniforms;
    u->size     = 1;
    if (type == GL_FLOAT_MAT4) {
        u->val.f[0] = u->val.f[5] = u->val.f[10] = u->val.f[15] = 1.0f;
    } else if (type == GL_FLOAT_VEC4) {
        u->val.f[0] = u->val.f[1] = u->val.f[2] = u->val.f[3] = 1.0f;
    }
    prog->num_uniforms++;
}

static void add_ubo_block(R9200Program *prog, const char *name, GLuint est_size)
{
    if (!prog || !name || !name[0]) return;
    for (int i = 0; i < prog->num_ubo_blocks; i++) {
        if (r9200_strcmp(prog->ubo_blocks[i].name, name) == 0)
            return;
    }
    if (prog->num_ubo_blocks >= R9200_MAX_UBO_BLOCKS) return;
    R9200UBOBlockInfo *b = &prog->ubo_blocks[prog->num_ubo_blocks];
    r9200_memset(b, 0, sizeof(*b));
    r9200_strncpy(b->name, name, sizeof(b->name));
    b->binding   = 0;
    b->data_size = est_size > 0 ? est_size : 64;
    prog->num_ubo_blocks++;
}

static void add_attrib(R9200Program *prog, const char *name, GLint loc, GLenum type)
{
    if (!prog || !name || !name[0]) return;
    for (int i = 0; i < prog->num_attribs; i++) {
        if (r9200_strcmp(prog->attribs[i].name, name) == 0) {
            if (loc >= 0) prog->attribs[i].location = loc;
            prog->attribs[i].type = type;
            return;
        }
    }
    if (prog->num_attribs >= R9200_MAX_ATTRIBS) return;
    R9200AttribInfo *a = &prog->attribs[prog->num_attribs];
    r9200_strncpy(a->name, name, sizeof(a->name));
    a->location = (loc >= 0) ? loc : prog->num_attribs;
    a->type     = type;
    prog->num_attribs++;
}

/* Parse top-level `layout(...)`, `uniform ...`, `in ...`, `attribute ...` declarations */
static void parse_glsl_decls(R9200Program *prog, const char *src, int is_vs)
{
    const char *p = src;
    char tok[128];
    int brace_depth = 0;
    int pending_loc = -1;

    if (!src) return;

    while (*p) {
        p = read_token(p, tok, sizeof(tok));
        if (!tok[0]) break;

        if (tok[0] == '{') { brace_depth++; pending_loc = -1; continue; }
        if (tok[0] == '}') { if (brace_depth > 0) brace_depth--; pending_loc = -1; continue; }
        if (brace_depth > 0) continue;

        if (r9200_strcmp(tok, "layout") == 0) {
            pending_loc = -1;
            p = read_token(p, tok, sizeof(tok)); /* '(' */
            if (tok[0] == '(') {
                int paren = 1;
                while (*p && paren > 0) {
                    p = read_token(p, tok, sizeof(tok));
                    if (tok[0] == '(') paren++;
                    else if (tok[0] == ')') paren--;
                    else if (r9200_strcmp(tok, "location") == 0) {
                        p = read_token(p, tok, sizeof(tok)); /* '=' */
                        if (tok[0] == '=') {
                            p = read_token(p, tok, sizeof(tok));
                            pending_loc = parse_int_simple(tok);
                        }
                    }
                }
            }
            continue;
        }

        if (r9200_strcmp(tok, "uniform") == 0) {
            char t1[128], t2[128];
            /* Skip precision/memory qualifiers */
            do {
                p = read_token(p, t1, sizeof(t1));
            } while (is_precision_or_qualifier(t1));

            p = read_token(p, t2, sizeof(t2));
            if (t2[0] == '{') {
                /* Uniform block: uniform BlockName { ... } [instanceName]; */
                int bd = 1;
                GLuint est_size = 16;
                while (*p && bd > 0) {
                    p = read_token(p, tok, sizeof(tok));
                    if (tok[0] == '{') bd++;
                    else if (tok[0] == '}') bd--;
                    else if (tok[0] == ';') est_size += 16;
                }
                add_ubo_block(prog, t1, est_size);
                /* Skip optional instance name up to ';' */
                while (*p) {
                    p = read_token(p, tok, sizeof(tok));
                    if (tok[0] == ';' || !tok[0]) break;
                }
            } else {
                /* Regular uniform: uniform [prec] type name; */
                GLenum utype = glsl_type_to_enum(t1);
                add_uniform(prog, t2, utype);
                while (*p) {
                    p = read_token(p, tok, sizeof(tok));
                    if (tok[0] == ';' || !tok[0]) break;
                }
            }
            pending_loc = -1;
            continue;
        }

        if (is_vs && (r9200_strcmp(tok, "in") == 0 || r9200_strcmp(tok, "attribute") == 0)) {
            char t1[128], t2[128];
            do {
                p = read_token(p, t1, sizeof(t1));
            } while (is_precision_or_qualifier(t1));
            p = read_token(p, t2, sizeof(t2));
            add_attrib(prog, t2, pending_loc, glsl_type_to_enum(t1));
            pending_loc = -1;
            while (*p) {
                p = read_token(p, tok, sizeof(tok));
                if (tok[0] == ';' || !tok[0]) break;
            }
            continue;
        }

        if (tok[0] == ';') pending_loc = -1;
    }
}

/* Classify linked VS+FS into a fast hardware or CPU pipeline */
static void classify_program(R9200Program *prog, const char *vs, const char *fs)
{
    prog->pipe_kind = R9200_PIPE_SIMPLE_COLOR;
    prog->has_mvp = 0;        prog->mvp_loc = -1;
    prog->has_color_uni = 0;  prog->color_uni_loc = -1;
    prog->has_screen_size_uni = 0; prog->screen_size_uni_loc = -1;
    prog->sampler_loc = -1;
    prog->ubo_locals_idx = -1;
    prog->flip_y_adjust = 0;
    prog->present_neg_uv = 0;
    prog->loc_pos = 0;
    prog->loc_uv = -1;
    prog->loc_color = -1;
    prog->color_is_u32 = 0;

    if (!vs) vs = "";
    if (!fs) fs = "";

    /* Detect naga's ADJUST_COORDINATE_SPACE y-negation */
    if (r9200_strstr(vs, "-gl_Position.y") != NULL ||
        r9200_strstr(vs, "-(gl_Position.y)") != NULL) {
        prog->flip_y_adjust = 1;
    }

    /* Find primary sampler2D, mat4 MVP, vec4 color, vec2 screen_size uniforms */
    for (int i = 0; i < prog->num_uniforms; i++) {
        R9200UniformInfo *u = &prog->uniforms[i];
        if (u->type == GL_SAMPLER_2D && prog->sampler_loc < 0)
            prog->sampler_loc = u->location;
        if (u->type == GL_FLOAT_MAT4 && !prog->has_mvp) {
            prog->has_mvp = 1;
            prog->mvp_loc = u->location;
        }
        if (u->type == GL_FLOAT_VEC4 && !prog->has_color_uni &&
            (r9200_strstr(u->name, "color") || r9200_strstr(u->name, "Color") || r9200_strstr(u->name, "col"))) {
            prog->has_color_uni = 1;
            prog->color_uni_loc = u->location;
        }
        if (u->type == GL_FLOAT_VEC2 && !prog->has_screen_size_uni &&
            (r9200_strstr(u->name, "screen") || r9200_strstr(u->name, "size") || r9200_strstr(u->name, "res"))) {
            prog->has_screen_size_uni = 1;
            prog->screen_size_uni_loc = u->location;
        }
    }

    /* Inspect vertex attributes */
    for (int i = 0; i < prog->num_attribs; i++) {
        R9200AttribInfo *a = &prog->attribs[i];
        if (a->location == 0 || r9200_strstr(a->name, "pos") || r9200_strstr(a->name, "Pos")) {
            prog->loc_pos = a->location;
        }
        if (r9200_strstr(a->name, "tex") || r9200_strstr(a->name, "uv") ||
            r9200_strstr(a->name, "UV") || r9200_strstr(a->name, "location1")) {
            prog->loc_uv = a->location;
        }
        if (r9200_strstr(a->name, "col") || r9200_strstr(a->name, "Col") ||
            r9200_strstr(a->name, "location2")) {
            prog->loc_color = a->location;
            if (a->type == GL_UNSIGNED_INT || a->type == GL_INT)
                prog->color_is_u32 = 1;
        }
    }

    /* 1. Detect wgpu-hal::gles fullscreen present shader (gl_VertexID + present_texture) */
    if (r9200_strstr(vs, "gl_VertexID") != NULL &&
        (r9200_strstr(fs, "present_texture") != NULL || prog->sampler_loc >= 0)) {
        if (r9200_strstr(vs, "-pos.y") != NULL)
            prog->present_neg_uv = 1;
        if (r9200_strstr(fs, "linear_to_srgb") != NULL || r9200_strstr(fs, "0.0031308") != NULL)
            prog->pipe_kind = R9200_PIPE_WGPU_PRESENT_SRGB;
        else
            prog->pipe_kind = R9200_PIPE_WGPU_PRESENT;
        R9200_LOG(1, "Program %lu classified as WGPU_PRESENT (srgb=%ld, neg_uv=%ld)",
                  (unsigned long)prog->id,
                  (long)(prog->pipe_kind == R9200_PIPE_WGPU_PRESENT_SRGB),
                  (long)prog->present_neg_uv);
        return;
    }

    /* 2. Detect egui-wgpu shader (3 attribs: vec2 pos, vec2 uv, uint color + UBO screen_size + sampler2D) */
    int has_u32_color = (prog->color_is_u32 || r9200_strstr(vs, "255u") != NULL || r9200_strstr(vs, "255.0") != NULL);
    int has_screen_ubo = (prog->num_ubo_blocks > 0 &&
                          (r9200_strstr(vs, "screen_size") != NULL ||
                           r9200_strstr(vs, "_group_0_binding_0") != NULL ||
                           r9200_strstr(vs, "2.0 *") != NULL));
    if (has_screen_ubo && prog->sampler_loc >= 0 && has_u32_color) {
        prog->ubo_locals_idx = 0;
        if (prog->loc_uv < 0)    prog->loc_uv = 1;
        if (prog->loc_color < 0) prog->loc_color = 2;
        prog->color_is_u32 = 1;
        /* Distinguish linear framebuffer vs gamma framebuffer */
        if (r9200_strstr(fs, "0.04045") != NULL || r9200_strstr(fs, "linear_from_gamma") != NULL)
            prog->pipe_kind = R9200_PIPE_EGUI_LINEAR;
        else
            prog->pipe_kind = R9200_PIPE_EGUI_GAMMA;
        R9200_LOG(1, "Program %lu classified as EGUI (%s, flip_y=%ld, sampler_loc=%ld)",
                  (unsigned long)prog->id,
                  prog->pipe_kind == R9200_PIPE_EGUI_LINEAR ? "LINEAR" : "GAMMA",
                  (long)prog->flip_y_adjust, (long)prog->sampler_loc);
        return;
    }

    /* 3. General textured / colored shaders */
    if (prog->sampler_loc >= 0) {
        prog->pipe_kind = R9200_PIPE_SIMPLE_TEX;
        if (prog->loc_uv < 0 && prog->num_attribs >= 2) prog->loc_uv = 1;
        R9200_LOG(1, "Program %lu classified as SIMPLE_TEX (mvp=%ld, sampler=%ld)",
                  (unsigned long)prog->id, (long)prog->has_mvp, (long)prog->sampler_loc);
    } else if (prog->has_color_uni && prog->loc_color < 0) {
        prog->pipe_kind = R9200_PIPE_SOLID_COLOR;
        R9200_LOG(1, "Program %lu classified as SOLID_COLOR", (unsigned long)prog->id);
    } else {
        prog->pipe_kind = R9200_PIPE_SIMPLE_COLOR;
        if (prog->loc_color < 0 && prog->num_attribs >= 2) prog->loc_color = 1;
        R9200_LOG(1, "Program %lu classified as SIMPLE_COLOR (mvp=%ld)",
                  (unsigned long)prog->id, (long)prog->has_mvp);
    }
}

/* --------------------------------------------------------------------------
 * OpenGL Shader / Program API
 * -------------------------------------------------------------------------- */

static GLuint alloc_slot(void **table, GLuint *cursor)
{
    GLuint start = (*cursor > 0 && *cursor < R9200_MAX_OBJECTS) ? *cursor : 1;
    for (GLuint i = 0; i < R9200_MAX_OBJECTS - 1; i++) {
        GLuint id = 1 + ((start - 1 + i) % (R9200_MAX_OBJECTS - 1));
        if (!table[id]) {
            *cursor = (id + 1 < R9200_MAX_OBJECTS) ? (id + 1) : 1;
            return id;
        }
    }
    return 0;
}

GLuint r9200_glCreateShader(GLenum type)
{
    MesaContext ctx = r9200_get_current_ctx();
    GLuint id;
    R9200Shader *s;
    if (!ctx) return 0;
    id = alloc_slot((void **)ctx->shaders, &ctx->next_shader_id);
    if (id == 0) return 0;
    s = (R9200Shader *)r9200_calloc(1, sizeof(*s));
    if (!s) return 0;
    s->id = id;
    s->type = type;
    ctx->shaders[id] = s;
    return id;
}

void r9200_glDeleteShader(GLuint shader)
{
    MesaContext ctx = r9200_get_current_ctx();
    R9200Shader *s = r9200_find_shader(ctx, shader);
    if (!s) return;
    r9200_free(s->source);
    r9200_free(s);
    ctx->shaders[shader] = NULL;
}

void r9200_glShaderSource(GLuint shader, GLsizei count, const GLchar *const *string, const GLint *length)
{
    MesaContext ctx = r9200_get_current_ctx();
    R9200Shader *s = r9200_find_shader(ctx, shader);
    size_t total = 0, pos = 0;
    char *buf;
    if (!s || !string || count <= 0) return;

    for (GLsizei i = 0; i < count; i++) {
        if (!string[i]) continue;
        if (length && length[i] >= 0) total += (size_t)length[i];
        else total += r9200_strlen(string[i]);
    }
    buf = (char *)r9200_alloc(total + 1);
    if (!buf) { r9200_set_error(ctx, GL_OUT_OF_MEMORY); return; }
    for (GLsizei i = 0; i < count; i++) {
        size_t len;
        if (!string[i]) continue;
        len = (length && length[i] >= 0) ? (size_t)length[i] : r9200_strlen(string[i]);
        r9200_memcpy(buf + pos, string[i], len);
        pos += len;
    }
    buf[pos] = '\0';
    r9200_free(s->source);
    s->source = buf;
}

void r9200_glCompileShader(GLuint shader)
{
    MesaContext ctx = r9200_get_current_ctx();
    R9200Shader *s = r9200_find_shader(ctx, shader);
    if (!s) return;
    s->compiled = (s->source != NULL) ? 1 : 0;
    s->info_log[0] = '\0';
}

void r9200_glGetShaderiv(GLuint shader, GLenum pname, GLint *params)
{
    MesaContext ctx = r9200_get_current_ctx();
    R9200Shader *s = r9200_find_shader(ctx, shader);
    if (!params) return;
    if (!s) { *params = 0; return; }
    switch (pname) {
        case GL_SHADER_TYPE:          *params = (GLint)s->type; break;
        case GL_COMPILE_STATUS:       *params = s->compiled ? GL_TRUE : GL_FALSE; break;
        case GL_DELETE_STATUS:        *params = s->deleted ? GL_TRUE : GL_FALSE; break;
        case GL_INFO_LOG_LENGTH:      *params = (GLint)r9200_strlen(s->info_log) + 1; break;
        case GL_SHADER_SOURCE_LENGTH: *params = s->source ? (GLint)r9200_strlen(s->source) + 1 : 0; break;
        default:                      *params = 0; break;
    }
}

void r9200_glGetShaderInfoLog(GLuint shader, GLsizei bufSize, GLsizei *length, GLchar *infoLog)
{
    MesaContext ctx = r9200_get_current_ctx();
    R9200Shader *s = r9200_find_shader(ctx, shader);
    const char *log = s ? s->info_log : "";
    size_t len = r9200_strlen(log);
    if (bufSize > 0 && infoLog) {
        size_t cp = len < (size_t)(bufSize - 1) ? len : (size_t)(bufSize - 1);
        r9200_memcpy(infoLog, log, cp);
        infoLog[cp] = '\0';
        if (length) *length = (GLsizei)cp;
    } else if (length) {
        *length = 0;
    }
}

GLuint r9200_glCreateProgram(void)
{
    MesaContext ctx = r9200_get_current_ctx();
    GLuint id;
    R9200Program *p;
    if (!ctx) return 0;
    id = alloc_slot((void **)ctx->programs, &ctx->next_prog_id);
    if (id == 0) return 0;
    p = (R9200Program *)r9200_calloc(1, sizeof(*p));
    if (!p) return 0;
    p->id = id;
    p->sampler_loc = -1;
    p->ubo_locals_idx = -1;
    p->mvp_loc = -1;
    p->color_uni_loc = -1;
    p->screen_size_uni_loc = -1;
    p->loc_pos = 0; p->loc_uv = -1; p->loc_color = -1;
    ctx->programs[id] = p;
    return id;
}

void r9200_glDeleteProgram(GLuint program)
{
    MesaContext ctx = r9200_get_current_ctx();
    R9200Program *p = r9200_find_program(ctx, program);
    if (!p) return;
    if (ctx->bound_program == program) ctx->bound_program = 0;
    r9200_free(p);
    ctx->programs[program] = NULL;
}

void r9200_glAttachShader(GLuint program, GLuint shader)
{
    MesaContext ctx = r9200_get_current_ctx();
    R9200Program *p = r9200_find_program(ctx, program);
    R9200Shader  *s = r9200_find_shader(ctx, shader);
    if (!p || !s) return;
    if (s->type == GL_VERTEX_SHADER)        p->vs_id = shader;
    else if (s->type == GL_FRAGMENT_SHADER) p->fs_id = shader;
}

void r9200_glDetachShader(GLuint program, GLuint shader)
{
    MesaContext ctx = r9200_get_current_ctx();
    R9200Program *p = r9200_find_program(ctx, program);
    if (!p) return;
    if (p->vs_id == shader) p->vs_id = 0;
    if (p->fs_id == shader) p->fs_id = 0;
}

void r9200_glBindAttribLocation(GLuint program, GLuint index, const GLchar *name)
{
    MesaContext ctx = r9200_get_current_ctx();
    R9200Program *p = r9200_find_program(ctx, program);
    if (!p || !name) return;
    add_attrib(p, name, (GLint)index, GL_FLOAT_VEC4);
}

void r9200_glLinkProgram(GLuint program)
{
    MesaContext ctx = r9200_get_current_ctx();
    R9200Program *p = r9200_find_program(ctx, program);
    R9200Shader *vs, *fs;
    if (!p) return;

    vs = r9200_find_shader(ctx, p->vs_id);
    fs = r9200_find_shader(ctx, p->fs_id);

    p->num_uniforms   = 0;
    p->num_ubo_blocks = 0;
    /* Preserve explicit glBindAttribLocation bindings? Keep existing and merge */
    if (vs && vs->source) parse_glsl_decls(p, vs->source, 1);
    if (fs && fs->source) parse_glsl_decls(p, fs->source, 0);

    classify_program(p, vs ? vs->source : NULL, fs ? fs->source : NULL);
    p->linked = 1;
    p->info_log[0] = '\0';
}

void r9200_glValidateProgram(GLuint program)
{
    (void)program;
}

void r9200_glUseProgram(GLuint program)
{
    MesaContext ctx = r9200_get_current_ctx();
    if (ctx) ctx->bound_program = program;
}

void r9200_glGetProgramiv(GLuint program, GLenum pname, GLint *params)
{
    MesaContext ctx = r9200_get_current_ctx();
    R9200Program *p = r9200_find_program(ctx, program);
    if (!params) return;
    if (!p) { *params = 0; return; }
    switch (pname) {
        case GL_LINK_STATUS:          *params = p->linked ? GL_TRUE : GL_FALSE; break;
        case GL_VALIDATE_STATUS:      *params = p->linked ? GL_TRUE : GL_FALSE; break;
        case GL_DELETE_STATUS:        *params = p->deleted ? GL_TRUE : GL_FALSE; break;
        case GL_INFO_LOG_LENGTH:      *params = (GLint)r9200_strlen(p->info_log) + 1; break;
        case GL_ACTIVE_UNIFORMS:      *params = p->num_uniforms; break;
        case GL_ACTIVE_UNIFORM_MAX_LENGTH: *params = 96; break;
        case GL_ACTIVE_UNIFORM_BLOCKS:*params = p->num_ubo_blocks; break;
        case GL_ACTIVE_UNIFORM_BLOCK_MAX_NAME_LENGTH: *params = 96; break;
        case GL_ACTIVE_ATTRIBUTES:    *params = p->num_attribs; break;
        case GL_ACTIVE_ATTRIBUTE_MAX_LENGTH: *params = 64; break;
        default:                      *params = 0; break;
    }
}

void r9200_glGetProgramInfoLog(GLuint program, GLsizei bufSize, GLsizei *length, GLchar *infoLog)
{
    MesaContext ctx = r9200_get_current_ctx();
    R9200Program *p = r9200_find_program(ctx, program);
    const char *log = p ? p->info_log : "";
    size_t len = r9200_strlen(log);
    if (bufSize > 0 && infoLog) {
        size_t cp = len < (size_t)(bufSize - 1) ? len : (size_t)(bufSize - 1);
        r9200_memcpy(infoLog, log, cp);
        infoLog[cp] = '\0';
        if (length) *length = (GLsizei)cp;
    } else if (length) {
        *length = 0;
    }
}

GLint r9200_glGetAttribLocation(GLuint program, const GLchar *name)
{
    MesaContext ctx = r9200_get_current_ctx();
    R9200Program *p = r9200_find_program(ctx, program);
    if (!p || !name) return -1;
    for (int i = 0; i < p->num_attribs; i++) {
        if (r9200_strcmp(p->attribs[i].name, name) == 0)
            return p->attribs[i].location;
    }
    return -1;
}

void r9200_glGetActiveAttrib(GLuint program, GLuint index, GLsizei bufSize,
                             GLsizei *length, GLint *size, GLenum *type, GLchar *name)
{
    MesaContext ctx = r9200_get_current_ctx();
    R9200Program *p = r9200_find_program(ctx, program);
    if (!p || (int)index >= p->num_attribs) return;
    R9200AttribInfo *a = &p->attribs[index];
    if (size) *size = 1;
    if (type) *type = a->type;
    if (name && bufSize > 0) {
        r9200_strncpy(name, a->name, (size_t)bufSize);
        if (length) *length = (GLsizei)r9200_strlen(name);
    }
}

GLint r9200_glGetUniformLocation(GLuint program, const GLchar *name)
{
    MesaContext ctx = r9200_get_current_ctx();
    R9200Program *p = r9200_find_program(ctx, program);
    if (!p || !name) return -1;
    for (int i = 0; i < p->num_uniforms; i++) {
        if (r9200_strcmp(p->uniforms[i].name, name) == 0)
            return p->uniforms[i].location;
    }
    /* Strip trailing "[0]" if queried with array suffix */
    size_t len = r9200_strlen(name);
    if (len > 3 && name[len - 3] == '[' && name[len - 2] == '0' && name[len - 1] == ']') {
        for (int i = 0; i < p->num_uniforms; i++) {
            if (r9200_strlen(p->uniforms[i].name) == len - 3 &&
                r9200_strncmp(p->uniforms[i].name, name, len - 3) == 0)
                return p->uniforms[i].location;
        }
    }
    return -1;
}

void r9200_glGetActiveUniform(GLuint program, GLuint index, GLsizei bufSize,
                              GLsizei *length, GLint *size, GLenum *type, GLchar *name)
{
    MesaContext ctx = r9200_get_current_ctx();
    R9200Program *p = r9200_find_program(ctx, program);
    if (!p || (int)index >= p->num_uniforms) return;
    R9200UniformInfo *u = &p->uniforms[index];
    if (size) *size = u->size;
    if (type) *type = u->type;
    if (name && bufSize > 0) {
        r9200_strncpy(name, u->name, (size_t)bufSize);
        if (length) *length = (GLsizei)r9200_strlen(name);
    }
}

GLuint r9200_glGetUniformBlockIndex(GLuint program, const GLchar *uniformBlockName)
{
    MesaContext ctx = r9200_get_current_ctx();
    R9200Program *p = r9200_find_program(ctx, program);
    if (!p || !uniformBlockName) return GL_INVALID_INDEX;
    for (int i = 0; i < p->num_ubo_blocks; i++) {
        if (r9200_strcmp(p->ubo_blocks[i].name, uniformBlockName) == 0)
            return (GLuint)i;
    }
    return GL_INVALID_INDEX;
}

void r9200_glUniformBlockBinding(GLuint program, GLuint uniformBlockIndex, GLuint uniformBlockBinding)
{
    MesaContext ctx = r9200_get_current_ctx();
    R9200Program *p = r9200_find_program(ctx, program);
    if (!p || (int)uniformBlockIndex >= p->num_ubo_blocks) return;
    p->ubo_blocks[uniformBlockIndex].binding = uniformBlockBinding;
}

void r9200_glGetActiveUniformBlockiv(GLuint program, GLuint uniformBlockIndex, GLenum pname, GLint *params)
{
    MesaContext ctx = r9200_get_current_ctx();
    R9200Program *p = r9200_find_program(ctx, program);
    if (!p || !params || (int)uniformBlockIndex >= p->num_ubo_blocks) return;
    R9200UBOBlockInfo *b = &p->ubo_blocks[uniformBlockIndex];
    switch (pname) {
        case GL_UNIFORM_BLOCK_BINDING:        *params = (GLint)b->binding; break;
        case GL_UNIFORM_BLOCK_DATA_SIZE:      *params = (GLint)b->data_size; break;
        case GL_UNIFORM_BLOCK_NAME_LENGTH:    *params = (GLint)r9200_strlen(b->name) + 1; break;
        case GL_UNIFORM_BLOCK_ACTIVE_UNIFORMS:*params = 0; break;
        default:                              *params = 0; break;
    }
}

void r9200_glGetActiveUniformBlockName(GLuint program, GLuint uniformBlockIndex,
                                       GLsizei bufSize, GLsizei *length, GLchar *uniformBlockName)
{
    MesaContext ctx = r9200_get_current_ctx();
    R9200Program *p = r9200_find_program(ctx, program);
    if (!p || (int)uniformBlockIndex >= p->num_ubo_blocks) return;
    if (uniformBlockName && bufSize > 0) {
        r9200_strncpy(uniformBlockName, p->ubo_blocks[uniformBlockIndex].name, (size_t)bufSize);
        if (length) *length = (GLsizei)r9200_strlen(uniformBlockName);
    }
}

/* Uniform setters */
static R9200UniformInfo *cur_uniform(GLint loc)
{
    MesaContext ctx = r9200_get_current_ctx();
    R9200Program *p = ctx ? r9200_find_program(ctx, ctx->bound_program) : NULL;
    if (!p || loc < 0 || loc >= p->num_uniforms) return NULL;
    return &p->uniforms[loc];
}

void r9200_glUniform1i(GLint loc, GLint v0)
{
    R9200UniformInfo *u = cur_uniform(loc);
    if (u) { u->val.i[0] = v0; u->val.f[0] = (float)v0; }
}

void r9200_glUniform1iv(GLint loc, GLsizei count, const GLint *v)
{
    if (v && count > 0) r9200_glUniform1i(loc, v[0]);
}

void r9200_glUniform1ui(GLint loc, GLuint v0)
{
    R9200UniformInfo *u = cur_uniform(loc);
    if (u) { u->val.u[0] = v0; u->val.i[0] = (int32_t)v0; }
}

void r9200_glUniform1f(GLint loc, GLfloat v0)
{
    R9200UniformInfo *u = cur_uniform(loc);
    if (u) u->val.f[0] = v0;
}

void r9200_glUniform1fv(GLint loc, GLsizei count, const GLfloat *v)
{
    if (v && count > 0) r9200_glUniform1f(loc, v[0]);
}

void r9200_glUniform2f(GLint loc, GLfloat v0, GLfloat v1)
{
    R9200UniformInfo *u = cur_uniform(loc);
    if (u) { u->val.f[0] = v0; u->val.f[1] = v1; }
}

void r9200_glUniform2fv(GLint loc, GLsizei count, const GLfloat *v)
{
    if (v && count > 0) r9200_glUniform2f(loc, v[0], v[1]);
}

void r9200_glUniform3f(GLint loc, GLfloat v0, GLfloat v1, GLfloat v2)
{
    R9200UniformInfo *u = cur_uniform(loc);
    if (u) { u->val.f[0] = v0; u->val.f[1] = v1; u->val.f[2] = v2; }
}

void r9200_glUniform3fv(GLint loc, GLsizei count, const GLfloat *v)
{
    if (v && count > 0) r9200_glUniform3f(loc, v[0], v[1], v[2]);
}

void r9200_glUniform4f(GLint loc, GLfloat v0, GLfloat v1, GLfloat v2, GLfloat v3)
{
    R9200UniformInfo *u = cur_uniform(loc);
    if (u) { u->val.f[0] = v0; u->val.f[1] = v1; u->val.f[2] = v2; u->val.f[3] = v3; }
}

void r9200_glUniform4fv(GLint loc, GLsizei count, const GLfloat *v)
{
    if (v && count > 0) r9200_glUniform4f(loc, v[0], v[1], v[2], v[3]);
}

void r9200_glUniformMatrix4fv(GLint loc, GLsizei count, GLboolean transpose, const GLfloat *value)
{
    R9200UniformInfo *u = cur_uniform(loc);
    if (!u || !value || count <= 0) return;
    if (!transpose) {
        r9200_memcpy(u->val.f, value, 16 * sizeof(float));
    } else {
        for (int r = 0; r < 4; r++)
            for (int c = 0; c < 4; c++)
                u->val.f[c * 4 + r] = value[r * 4 + c];
    }
}
