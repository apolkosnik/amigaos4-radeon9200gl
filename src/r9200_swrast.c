/* SPDX-License-Identifier: MIT */
/*
 * Fast CPU software rasterizer fallback for amigaos4-radeon9200gl.
 * Handles offscreen FBO rendering, sRGB conversion passes, oversized (>2048px)
 * textures, unsupported blend equations, and pure-SW mode (MESA_R9200_SW=1).
 */
#include "r9200_internal.h"
#include "r9200_libc.h"

/* --------------------------------------------------------------------------
 * Scissor clip rectangle in render-target pixel coordinates
 * -------------------------------------------------------------------------- */

static void compute_clip_rect(MesaContext ctx, const R9200RenderTarget *rt,
                              int *x0, int *y0, int *x1, int *y1)
{
    int cx0 = 0, cy0 = 0, cx1 = rt->width, cy1 = rt->height;
    if (ctx->scissor_enabled) {
        int sx0 = ctx->scissor_x;
        int sx1 = ctx->scissor_x + ctx->scissor_w;
        int sy0, sy1;
        if (rt->is_default_fbo) {
            sy0 = rt->height - (ctx->scissor_y + ctx->scissor_h);
            sy1 = rt->height - ctx->scissor_y;
        } else {
            sy0 = ctx->scissor_y;
            sy1 = ctx->scissor_y + ctx->scissor_h;
        }
        if (sx0 > cx0) cx0 = sx0;
        if (sy0 > cy0) cy0 = sy0;
        if (sx1 < cx1) cx1 = sx1;
        if (sy1 < cy1) cy1 = sy1;
    }
    if (cx0 < 0) cx0 = 0;
    if (cy0 < 0) cy0 = 0;
    if (cx1 > rt->width)  cx1 = rt->width;
    if (cy1 > rt->height) cy1 = rt->height;
    *x0 = cx0; *y0 = cy0; *x1 = cx1; *y1 = cy1;
}

/* --------------------------------------------------------------------------
 * Clear
 * -------------------------------------------------------------------------- */

void r9200_sw_clear(MesaContext ctx, R9200RenderTarget *rt, GLbitfield mask)
{
    int x0, y0, x1, y1;
    if (!ctx || !rt || !rt->rgba) return;
    compute_clip_rect(ctx, rt, &x0, &y0, &x1, &y1);
    if (x0 >= x1 || y0 >= y1) return;

    if (mask & GL_COLOR_BUFFER_BIT) {
        uint8_t cr = (uint8_t)(r9200_clampf(ctx->clear_r, 0.0f, 1.0f) * 255.0f + 0.5f);
        uint8_t cg = (uint8_t)(r9200_clampf(ctx->clear_g, 0.0f, 1.0f) * 255.0f + 0.5f);
        uint8_t cb = (uint8_t)(r9200_clampf(ctx->clear_b, 0.0f, 1.0f) * 255.0f + 0.5f);
        uint8_t ca = (uint8_t)(r9200_clampf(ctx->clear_a, 0.0f, 1.0f) * 255.0f + 0.5f);
        uint8_t rgba[4] = { cr, cg, cb, ca };
        int all_mask = (ctx->color_mask[0] && ctx->color_mask[1] &&
                        ctx->color_mask[2] && ctx->color_mask[3]);
        for (int y = y0; y < y1; y++) {
            uint8_t *row = rt->rgba + ((size_t)y * (size_t)rt->width + (size_t)x0) * 4;
            if (all_mask) {
                uint32_t px;
                r9200_memcpy(&px, rgba, 4);
                uint32_t *wp = (uint32_t *)row;
                for (int x = x0; x < x1; x++) *wp++ = px;
            } else {
                for (int x = x0; x < x1; x++, row += 4) {
                    if (ctx->color_mask[0]) row[0] = cr;
                    if (ctx->color_mask[1]) row[1] = cg;
                    if (ctx->color_mask[2]) row[2] = cb;
                    if (ctx->color_mask[3]) row[3] = ca;
                }
            }
        }
    }
    if ((mask & GL_DEPTH_BUFFER_BIT) && rt->depth && ctx->depth_mask) {
        float d = ctx->clear_depth;
        for (int y = y0; y < y1; y++) {
            float *drow = rt->depth + (size_t)y * (size_t)rt->width + (size_t)x0;
            for (int x = x0; x < x1; x++) *drow++ = d;
        }
    }
    if (rt->tex) rt->tex->w3d_dirty = 1;
    if (rt->is_default_fbo && rt->drawable) {
        rt->drawable->cpu_dirty = 1;
        rt->drawable->hw_dirty  = 0;
    }
}

/* --------------------------------------------------------------------------
 * Texture sampling (nearest + bilinear, wrap modes)
 * -------------------------------------------------------------------------- */

static int wrap_coord(int i, int size, GLenum wrap)
{
    if (wrap == GL_REPEAT) {
        int m = i % size;
        return (m < 0) ? (m + size) : m;
    }
    if (wrap == GL_MIRRORED_REPEAT) {
        int period = size * 2;
        int m = i % period;
        if (m < 0) m += period;
        return (m >= size) ? (period - 1 - m) : m;
    }
    /* GL_CLAMP_TO_EDGE */
    if (i < 0) return 0;
    if (i >= size) return size - 1;
    return i;
}

static void sample_tex_rgba(const R9200Texture *tex, const R9200Sampler *samp,
                            float u, float v, float out[4])
{
    GLenum ws = samp ? samp->wrap_s : tex->wrap_s;
    GLenum wt = samp ? samp->wrap_t : tex->wrap_t;
    GLenum mag = samp ? samp->mag_filter : tex->mag_filter;
    int w = tex->width, h = tex->height;

    if (mag == GL_NEAREST) {
        int tx = wrap_coord((int)r9200_floorf(u * (float)w), w, ws);
        int ty = wrap_coord((int)r9200_floorf(v * (float)h), h, wt);
        const uint8_t *p = tex->rgba + ((size_t)ty * (size_t)w + (size_t)tx) * 4;
        out[0] = p[0] * (1.0f / 255.0f);
        out[1] = p[1] * (1.0f / 255.0f);
        out[2] = p[2] * (1.0f / 255.0f);
        out[3] = p[3] * (1.0f / 255.0f);
        return;
    }

    /* Bilinear */
    float fx = u * (float)w - 0.5f;
    float fy = v * (float)h - 0.5f;
    int x0 = (int)r9200_floorf(fx);
    int y0 = (int)r9200_floorf(fy);
    float ax = fx - (float)x0;
    float ay = fy - (float)y0;

    int wx0 = wrap_coord(x0,     w, ws);
    int wx1 = wrap_coord(x0 + 1, w, ws);
    int wy0 = wrap_coord(y0,     h, wt);
    int wy1 = wrap_coord(y0 + 1, h, wt);

    const uint8_t *p00 = tex->rgba + ((size_t)wy0 * (size_t)w + (size_t)wx0) * 4;
    const uint8_t *p10 = tex->rgba + ((size_t)wy0 * (size_t)w + (size_t)wx1) * 4;
    const uint8_t *p01 = tex->rgba + ((size_t)wy1 * (size_t)w + (size_t)wx0) * 4;
    const uint8_t *p11 = tex->rgba + ((size_t)wy1 * (size_t)w + (size_t)wx1) * 4;

    float w00 = (1.0f - ax) * (1.0f - ay);
    float w10 = ax * (1.0f - ay);
    float w01 = (1.0f - ax) * ay;
    float w11 = ax * ay;

    for (int c = 0; c < 4; c++) {
        out[c] = (p00[c] * w00 + p10[c] * w10 + p01[c] * w01 + p11[c] * w11) * (1.0f / 255.0f);
    }
}

/* --------------------------------------------------------------------------
 * Blend & Depth helpers
 * -------------------------------------------------------------------------- */

static int depth_pass(GLenum func, float z_new, float z_old)
{
    switch (func) {
        case GL_NEVER:    return 0;
        case GL_LESS:     return z_new <  z_old;
        case GL_EQUAL:    return z_new == z_old;
        case GL_LEQUAL:   return z_new <= z_old;
        case GL_GREATER:  return z_new >  z_old;
        case GL_NOTEQUAL: return z_new != z_old;
        case GL_GEQUAL:   return z_new >= z_old;
        case GL_ALWAYS:   return 1;
        default:          return z_new <  z_old;
    }
}

static float blend_factor_comp(GLenum f, float sc, float sa, float dc, float da, float cc, float ca)
{
    switch (f) {
        case GL_ZERO:                     return 0.0f;
        case GL_ONE:                      return 1.0f;
        case GL_SRC_COLOR:                return sc;
        case GL_ONE_MINUS_SRC_COLOR:      return 1.0f - sc;
        case GL_DST_COLOR:                return dc;
        case GL_ONE_MINUS_DST_COLOR:      return 1.0f - dc;
        case GL_SRC_ALPHA:                return sa;
        case GL_ONE_MINUS_SRC_ALPHA:      return 1.0f - sa;
        case GL_DST_ALPHA:                return da;
        case GL_ONE_MINUS_DST_ALPHA:      return 1.0f - da;
        case GL_CONSTANT_COLOR:           return cc;
        case GL_ONE_MINUS_CONSTANT_COLOR: return 1.0f - cc;
        case GL_CONSTANT_ALPHA:           return ca;
        case GL_ONE_MINUS_CONSTANT_ALPHA: return 1.0f - ca;
        default:                          return 1.0f;
    }
}

static float blend_apply_eq(GLenum eq, float s, float d)
{
    switch (eq) {
        case GL_FUNC_SUBTRACT:         return s - d;
        case GL_FUNC_REVERSE_SUBTRACT: return d - s;
        case GL_MIN:                   return (s < d) ? s : d;
        case GL_MAX:                   return (s > d) ? s : d;
        default:                       return s + d;
    }
}

static void write_pixel(MesaContext ctx, uint8_t dst[4], float sr, float sg, float sb, float sa)
{
    float rr = sr, rg = sg, rb = sb, ra = sa;
    if (ctx->blend_enabled) {
        float dr = dst[0] * (1.0f / 255.0f);
        float dg = dst[1] * (1.0f / 255.0f);
        float db = dst[2] * (1.0f / 255.0f);
        float da = dst[3] * (1.0f / 255.0f);

        /* Fast path for standard premultiplied/alpha blending (egui) */
        if (ctx->blend_eq_rgb == GL_FUNC_ADD && ctx->blend_eq_alpha == GL_FUNC_ADD &&
            ctx->blend_src_rgb == GL_ONE && ctx->blend_dst_rgb == GL_ONE_MINUS_SRC_ALPHA) {
            float inv_a = 1.0f - sa;
            rr = sr + dr * inv_a;
            rg = sg + dg * inv_a;
            rb = sb + db * inv_a;
            ra = sa + da * inv_a;
        } else if (ctx->blend_eq_rgb == GL_FUNC_ADD && ctx->blend_eq_alpha == GL_FUNC_ADD &&
                   ctx->blend_src_rgb == GL_SRC_ALPHA && ctx->blend_dst_rgb == GL_ONE_MINUS_SRC_ALPHA) {
            float inv_a = 1.0f - sa;
            rr = sr * sa + dr * inv_a;
            rg = sg * sa + dg * inv_a;
            rb = sb * sa + db * inv_a;
            ra = sa + da * inv_a;
        } else {
            float sfr = blend_factor_comp(ctx->blend_src_rgb, sr, sa, dr, da, ctx->blend_color[0], ctx->blend_color[3]);
            float sfg = blend_factor_comp(ctx->blend_src_rgb, sg, sa, dg, da, ctx->blend_color[1], ctx->blend_color[3]);
            float sfb = blend_factor_comp(ctx->blend_src_rgb, sb, sa, db, da, ctx->blend_color[2], ctx->blend_color[3]);
            float sfa = blend_factor_comp(ctx->blend_src_alpha, sa, sa, da, da, ctx->blend_color[3], ctx->blend_color[3]);
            float dfr = blend_factor_comp(ctx->blend_dst_rgb, sr, sa, dr, da, ctx->blend_color[0], ctx->blend_color[3]);
            float dfg = blend_factor_comp(ctx->blend_dst_rgb, sg, sa, dg, da, ctx->blend_color[1], ctx->blend_color[3]);
            float dfb = blend_factor_comp(ctx->blend_dst_rgb, sb, sa, db, da, ctx->blend_color[2], ctx->blend_color[3]);
            float dfa = blend_factor_comp(ctx->blend_dst_alpha, sa, sa, da, da, ctx->blend_color[3], ctx->blend_color[3]);
            rr = blend_apply_eq(ctx->blend_eq_rgb,   sr * sfr, dr * dfr);
            rg = blend_apply_eq(ctx->blend_eq_rgb,   sg * sfg, dg * dfg);
            rb = blend_apply_eq(ctx->blend_eq_rgb,   sb * sfb, db * dfb);
            ra = blend_apply_eq(ctx->blend_eq_alpha, sa * sfa, da * dfa);
        }
    }

    if (ctx->color_mask[0]) dst[0] = (uint8_t)(r9200_clampf(rr, 0.0f, 1.0f) * 255.0f + 0.5f);
    if (ctx->color_mask[1]) dst[1] = (uint8_t)(r9200_clampf(rg, 0.0f, 1.0f) * 255.0f + 0.5f);
    if (ctx->color_mask[2]) dst[2] = (uint8_t)(r9200_clampf(rb, 0.0f, 1.0f) * 255.0f + 0.5f);
    if (ctx->color_mask[3]) dst[3] = (uint8_t)(r9200_clampf(ra, 0.0f, 1.0f) * 255.0f + 0.5f);
}

/* --------------------------------------------------------------------------
 * Triangle rasterizer
 * -------------------------------------------------------------------------- */

static inline float edge_fn(float ax, float ay, float bx, float by, float px, float py)
{
    return (px - ax) * (by - ay) - (py - ay) * (bx - ax);
}

void r9200_sw_draw_tris(MesaContext ctx, R9200RenderTarget *rt,
                        R9200Texture *tex, R9200Sampler *samp,
                        const R9200DrawVert *verts, int num_verts,
                        const uint32_t *indices, int num_indices,
                        int is_indexed, int use_tex,
                        int conv_gamma_to_linear, int conv_linear_to_srgb)
{
    int cx0, cy0, cx1, cy1;
    int tri_count;

    if (!ctx || !rt || !rt->rgba || !verts || num_verts <= 0) return;
    compute_clip_rect(ctx, rt, &cx0, &cy0, &cx1, &cy1);
    if (cx0 >= cx1 || cy0 >= cy1) return;

    tri_count = is_indexed ? (num_indices / 3) : (num_verts / 3);

    for (int t = 0; t < tri_count; t++) {
        uint32_t i0 = is_indexed ? indices[t * 3 + 0] : (uint32_t)(t * 3 + 0);
        uint32_t i1 = is_indexed ? indices[t * 3 + 1] : (uint32_t)(t * 3 + 1);
        uint32_t i2 = is_indexed ? indices[t * 3 + 2] : (uint32_t)(t * 3 + 2);
        if ((int)i0 >= num_verts || (int)i1 >= num_verts || (int)i2 >= num_verts) continue;

        const R9200DrawVert *v0 = &verts[i0];
        const R9200DrawVert *v1 = &verts[i1];
        const R9200DrawVert *v2 = &verts[i2];

        float area = edge_fn(v0->x, v0->y, v1->x, v1->y, v2->x, v2->y);
        if (r9200_fabsf(area) < 1e-5f) continue;

        if (ctx->cull_face) {
            int is_front;
            /* Screen space Y-down flips sign vs GL Y-up */
            int ccw_sign = rt->is_default_fbo ? (area < 0.0f) : (area > 0.0f);
            is_front = (ctx->front_face == GL_CCW) ? ccw_sign : !ccw_sign;
            if (ctx->cull_mode == GL_FRONT_AND_BACK) continue;
            if (ctx->cull_mode == GL_BACK  && !is_front) continue;
            if (ctx->cull_mode == GL_FRONT &&  is_front) continue;
        }

        if (area < 0.0f) {
            const R9200DrawVert *tmp = v1; v1 = v2; v2 = tmp;
            area = -area;
        }
        float inv_area = 1.0f / area;

        /* Bounding box clamped to clip rect */
        float fminx = v0->x; if (v1->x < fminx) fminx = v1->x; if (v2->x < fminx) fminx = v2->x;
        float fminy = v0->y; if (v1->y < fminy) fminy = v1->y; if (v2->y < fminy) fminy = v2->y;
        float fmaxx = v0->x; if (v1->x > fmaxx) fmaxx = v1->x; if (v2->x > fmaxx) fmaxx = v2->x;
        float fmaxy = v0->y; if (v1->y > fmaxy) fmaxy = v1->y; if (v2->y > fmaxy) fmaxy = v2->y;

        int minx = (int)r9200_floorf(fminx);
        int miny = (int)r9200_floorf(fminy);
        int maxx = (int)r9200_ceilf(fmaxx);
        int maxy = (int)r9200_ceilf(fmaxy);

        if (minx < cx0) minx = cx0;
        if (miny < cy0) miny = cy0;
        if (maxx > cx1) maxx = cx1;
        if (maxy > cy1) maxy = cy1;
        if (minx >= maxx || miny >= maxy) continue;

        /* Edge function increments */
        float e0_dx = v2->y - v1->y, e0_dy = v1->x - v2->x;
        float e1_dx = v0->y - v2->y, e1_dy = v2->x - v0->x;
        float e2_dx = v1->y - v0->y, e2_dy = v0->x - v1->x;

        float px0 = (float)minx + 0.5f;
        float py0 = (float)miny + 0.5f;
        float w0_row = edge_fn(v1->x, v1->y, v2->x, v2->y, px0, py0);
        float w1_row = edge_fn(v2->x, v2->y, v0->x, v0->y, px0, py0);
        float w2_row = edge_fn(v0->x, v0->y, v1->x, v1->y, px0, py0);

        int persp = (r9200_fabsf(v0->inv_w - 1.0f) > 1e-4f ||
                     r9200_fabsf(v1->inv_w - 1.0f) > 1e-4f ||
                     r9200_fabsf(v2->inv_w - 1.0f) > 1e-4f);

        for (int y = miny; y < maxy; y++) {
            float w0 = w0_row, w1 = w1_row, w2 = w2_row;
            uint8_t *row_rgba = rt->rgba + ((size_t)y * (size_t)rt->width + (size_t)minx) * 4;
            float   *row_z    = rt->depth ? (rt->depth + (size_t)y * (size_t)rt->width + (size_t)minx) : NULL;

            for (int x = minx; x < maxx; x++, row_rgba += 4) {
                if (w0 >= 0.0f && w1 >= 0.0f && w2 >= 0.0f) {
                    float b0 = w0 * inv_area;
                    float b1 = w1 * inv_area;
                    float b2 = w2 * inv_area;
                    float z  = b0 * v0->z + b1 * v1->z + b2 * v2->z;

                    if (ctx->depth_test && row_z) {
                        if (!depth_pass(ctx->depth_func, z, row_z[x - minx]))
                            goto next_px;
                    }

                    float ib0 = b0, ib1 = b1, ib2 = b2;
                    if (persp) {
                        float pw0 = b0 * v0->inv_w;
                        float pw1 = b1 * v1->inv_w;
                        float pw2 = b2 * v2->inv_w;
                        float inv_sum = 1.0f / (pw0 + pw1 + pw2 + 1e-12f);
                        ib0 = pw0 * inv_sum;
                        ib1 = pw1 * inv_sum;
                        ib2 = pw2 * inv_sum;
                    }

                    float r = ib0 * v0->r + ib1 * v1->r + ib2 * v2->r;
                    float g = ib0 * v0->g + ib1 * v1->g + ib2 * v2->g;
                    float b = ib0 * v0->b + ib1 * v1->b + ib2 * v2->b;
                    float a = ib0 * v0->a + ib1 * v1->a + ib2 * v2->a;

                    if (use_tex && tex && tex->rgba) {
                        float u = ib0 * v0->u + ib1 * v1->u + ib2 * v2->u;
                        float v = ib0 * v0->v + ib1 * v1->v + ib2 * v2->v;
                        float tc[4];
                        sample_tex_rgba(tex, samp, u, v, tc);
                        r *= tc[0]; g *= tc[1]; b *= tc[2]; a *= tc[3];
                    }

                    if (conv_gamma_to_linear) {
                        r = r9200_srgb_u8_to_linear_f((uint8_t)(r9200_clampf(r, 0.0f, 1.0f) * 255.0f + 0.5f));
                        g = r9200_srgb_u8_to_linear_f((uint8_t)(r9200_clampf(g, 0.0f, 1.0f) * 255.0f + 0.5f));
                        b = r9200_srgb_u8_to_linear_f((uint8_t)(r9200_clampf(b, 0.0f, 1.0f) * 255.0f + 0.5f));
                    } else if (conv_linear_to_srgb) {
                        r = r9200_linear_to_srgb_u8(r) * (1.0f / 255.0f);
                        g = r9200_linear_to_srgb_u8(g) * (1.0f / 255.0f);
                        b = r9200_linear_to_srgb_u8(b) * (1.0f / 255.0f);
                    }

                    if (ctx->depth_test && ctx->depth_mask && row_z)
                        row_z[x - minx] = z;

                    write_pixel(ctx, row_rgba, r, g, b, a);
                }
            next_px:
                w0 += e0_dx; w1 += e1_dx; w2 += e2_dx;
            }
            w0_row += e0_dy; w1_row += e1_dy; w2_row += e2_dy;
        }
    }
}

/* --------------------------------------------------------------------------
 * Fast present blit (wgpu fullscreen present_texture + optional linear->sRGB)
 * -------------------------------------------------------------------------- */

void r9200_sw_present_blit(MesaContext ctx, R9200RenderTarget *rt,
                           R9200Texture *src_tex, int linear_to_srgb, int flip_y)
{
    int x0, y0, x1, y1;
    int sw, sh, dw, dh;
    if (!ctx || !rt || !rt->rgba || !src_tex || !src_tex->rgba) return;

    compute_clip_rect(ctx, rt, &x0, &y0, &x1, &y1);
    sw = src_tex->width; sh = src_tex->height;
    dw = rt->width;      dh = rt->height;

    /* Fast 1:1 size path (typical for wgpu window presentation!) */
    if (sw == dw && sh == dh && x0 == 0 && y0 == 0 && x1 == dw && y1 == dh) {
        for (int y = 0; y < dh; y++) {
            int sy = flip_y ? y : (sh - 1 - y);
            const uint8_t *srow = src_tex->rgba + (size_t)sy * (size_t)sw * 4;
            uint8_t *drow       = rt->rgba      + (size_t)y  * (size_t)dw * 4;
            if (!linear_to_srgb) {
                r9200_memcpy(drow, srow, (size_t)dw * 4);
            } else {
                for (int x = 0; x < dw; x++) {
                    drow[x * 4 + 0] = r9200_linear_to_srgb_u8(srow[x * 4 + 0] * (1.0f / 255.0f));
                    drow[x * 4 + 1] = r9200_linear_to_srgb_u8(srow[x * 4 + 1] * (1.0f / 255.0f));
                    drow[x * 4 + 2] = r9200_linear_to_srgb_u8(srow[x * 4 + 2] * (1.0f / 255.0f));
                    drow[x * 4 + 3] = srow[x * 4 + 3];
                }
            }
        }
        return;
    }

    /* Scaled path */
    for (int y = y0; y < y1; y++) {
        int sy = (int)((int64_t)(flip_y ? y : (dh - 1 - y)) * sh / dh);
        if (sy < 0) sy = 0;
        if (sy >= sh) sy = sh - 1;
        const uint8_t *srow = src_tex->rgba + (size_t)sy * (size_t)sw * 4;
        uint8_t *drow       = rt->rgba      + ((size_t)y * (size_t)dw + (size_t)x0) * 4;
        for (int x = x0; x < x1; x++, drow += 4) {
            int sx = (int)((int64_t)x * sw / dw);
            if (sx < 0) sx = 0;
            if (sx >= sw) sx = sw - 1;
            const uint8_t *sp = srow + sx * 4;
            if (!linear_to_srgb) {
                r9200_memcpy(drow, sp, 4);
            } else {
                drow[0] = r9200_linear_to_srgb_u8(sp[0] * (1.0f / 255.0f));
                drow[1] = r9200_linear_to_srgb_u8(sp[1] * (1.0f / 255.0f));
                drow[2] = r9200_linear_to_srgb_u8(sp[2] * (1.0f / 255.0f));
                drow[3] = sp[3];
            }
        }
    }
}

/* --------------------------------------------------------------------------
 * glBlitFramebuffer
 * -------------------------------------------------------------------------- */

void r9200_sw_blit_fbo(R9200RenderTarget *src, R9200RenderTarget *dst,
                       int sx0, int sy0, int sx1, int sy1,
                       int dx0, int dy0, int dx1, int dy1, GLenum filter)
{
    int dw = dx1 - dx0;
    int dh = dy1 - dy0;
    int sw = sx1 - sx0;
    int sh = sy1 - sy0;
    (void)filter;
    if (!src || !dst || !src->rgba || !dst->rgba || dw == 0 || dh == 0 || sw == 0 || sh == 0)
        return;

    int xstep = (dw > 0) ? 1 : -1;
    int ystep = (dh > 0) ? 1 : -1;
    int adw = (dw > 0) ? dw : -dw;
    int adh = (dh > 0) ? dh : -dh;

    for (int iy = 0; iy < adh; iy++) {
        int dy_gl = dy0 + iy * ystep;
        int dy = dst->is_default_fbo ? (dst->height - 1 - dy_gl) : dy_gl;
        if (dy < 0 || dy >= dst->height) continue;

        int sy_gl = sy0 + (int)((int64_t)iy * sh / adh);
        int sy = src->is_default_fbo ? (src->height - 1 - sy_gl) : sy_gl;
        if (sy < 0 || sy >= src->height) continue;

        for (int ix = 0; ix < adw; ix++) {
            int dx = dx0 + ix * xstep;
            if (dx < 0 || dx >= dst->width) continue;
            int sx = sx0 + (int)((int64_t)ix * sw / adw);
            if (sx < 0 || sx >= src->width) continue;

            r9200_memcpy(dst->rgba + ((size_t)dy * dst->width + dx) * 4,
                         src->rgba + ((size_t)sy * src->width + sx) * 4, 4);
        }
    }
}
