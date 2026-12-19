/* SPDX-License-Identifier: MIT */
#ifndef R9200_LIBC_H
#define R9200_LIBC_H

#include <stddef.h>
#include <stdint.h>

/*
 * Self-contained runtime helpers so mesa.library has ZERO C-runtime
 * dependencies (compatible with both clib4 and newlib clients on AmigaOS 4)
 * and compiles cleanly on POSIX hosts for unit testing.
 */

void *r9200_alloc(size_t size);
void *r9200_calloc(size_t nmemb, size_t size);
void *r9200_realloc(void *ptr, size_t old_size, size_t new_size);
void  r9200_free(void *ptr);

void *r9200_memcpy(void *dst, const void *src, size_t n);
void *r9200_memmove(void *dst, const void *src, size_t n);
void *r9200_memset(void *dst, int c, size_t n);
int   r9200_memcmp(const void *a, const void *b, size_t n);

size_t r9200_strlen(const char *s);
int    r9200_strcmp(const char *a, const char *b);
int    r9200_strncmp(const char *a, const char *b, size_t n);
char  *r9200_strstr(const char *haystack, const char *needle);
char  *r9200_strncpy(char *dst, const char *src, size_t n);
char  *r9200_strdup(const char *s);

/* Compact float math (IEEE-754 single precision, no libm dependency) */
float r9200_fabsf(float x);
float r9200_floorf(float x);
float r9200_ceilf(float x);
float r9200_sqrtf(float x);
float r9200_sinf(float x);
float r9200_cosf(float x);
float r9200_tanf(float x);
float r9200_powf(float base, float exp);
float r9200_exp2f(float x);
float r9200_log2f(float x);
float r9200_clampf(float x, float lo, float hi);

/* Fast sRGB <-> linear 8-bit/float LUTs (initialized once at libInit) */
void  r9200_srgb_init(void);
uint8_t r9200_linear_to_srgb_u8(float linear);
uint8_t r9200_srgb_to_linear_u8(uint8_t srgb);
float   r9200_srgb_u8_to_linear_f(uint8_t srgb);

/* Logging & environment variables */
extern int r9200_debug_level;
extern int r9200_force_sw;
extern int r9200_no_srgb;

void r9200_log(const char *fmt, ...);
void r9200_env_init(void);

#define R9200_LOG(lvl, ...) do { if (r9200_debug_level >= (lvl)) r9200_log(__VA_ARGS__); } while (0)

#endif /* R9200_LIBC_H */
