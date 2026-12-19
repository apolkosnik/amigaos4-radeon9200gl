/*
 * Copyright 2026
 * SPDX-License-Identifier: MIT
 *
 * Public AmigaOS4 lifecycle ABI for mesa.library.
 *
 * This header deliberately contains only native library/context/drawable
 * definitions.  OpenGL and OpenGL ES types, enums and entry points remain in
 * Mesa's unmodified Khronos headers under GL/, GLES2/, GLES3/ and KHR/.
 */

#ifndef MESA_MESA_DEFS_H
#define MESA_MESA_DEFS_H

#ifdef __amigaos4__

#include <exec/types.h>
#include <utility/tagitem.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MESA_LIBRARY_NAME "mesa.library"
#define MESA_LIBRARY_VERSION 1U
#define MESA_LIBRARY_REVISION 0U

#define MESA_MAIN_INTERFACE_NAME "main"
#define MESA_MAIN_INTERFACE_VERSION 1U

struct MesaContextImpl;
struct MesaDrawableImpl;

typedef struct MesaContextImpl *MesaContext;
typedef struct MesaDrawableImpl *MesaDrawable;

/* Raw Khronos entry point returned by MesaGetProcAddress(). */
typedef void (*MesaGLProc)(void);

typedef enum MesaStatus {
   MESA_STATUS_OK = 0,
   MESA_STATUS_BAD_ARGUMENT,
   MESA_STATUS_NO_MEMORY,
   MESA_STATUS_INVALID_STATE,
   MESA_STATUS_BUSY,
   MESA_STATUS_UNSUPPORTED,
   MESA_STATUS_NATIVE_QUERY_FAILED,
   MESA_STATUS_SCREEN_UNAVAILABLE,
   MESA_STATUS_SCREEN_MISMATCH,
   MESA_STATUS_CONTEXT_FAILED,
   MESA_STATUS_MAKE_CURRENT_FAILED,
   MESA_STATUS_DRAWABLE_CHANGED,
   MESA_STATUS_RESOURCE_FAILED,
   MESA_STATUS_GPU_FAILED,
   MESA_STATUS_PRESENT_FAILED
} MesaStatus;

/*
 * GLES 2.0-3.2 and desktop OpenGL reuse the same
 * context/drawable/current lifecycle.  The requested profile distinguishes
 * desktop core and compatibility contexts.
 */
typedef enum MesaAPI {
   MESA_API_GLES2 = 1,
   MESA_API_OPENGL = 2
} MesaAPI;

typedef enum MesaProfile {
   MESA_PROFILE_ES = 1,
   MESA_PROFILE_CORE,
   MESA_PROFILE_COMPATIBILITY
} MesaProfile;

/*
 * Tag values are scoped to mesa.library calls.  Unknown or unsupported tags
 * must be rejected truthfully; they must never be silently ignored.
 */
#define MESA_TAG_BASE (TAG_USER + 0x004d5300U)

#define MESA_CONTEXT_API \
   (MESA_TAG_BASE + 1U)  /* MesaAPI; default MESA_API_GLES2 */
#define MESA_CONTEXT_PROFILE \
   (MESA_TAG_BASE + 2U)  /* MesaProfile; default MESA_PROFILE_ES */
#define MESA_CONTEXT_MAJOR_VERSION \
   (MESA_TAG_BASE + 3U)  /* uint32; default 2 */
#define MESA_CONTEXT_MINOR_VERSION \
   (MESA_TAG_BASE + 4U)  /* uint32; default 0 */
#define MESA_CONTEXT_FLAGS \
   (MESA_TAG_BASE + 5U)  /* uint32; version 1 accepts zero */
#define MESA_CONTEXT_SHARE_WITH \
   (MESA_TAG_BASE + 6U)  /* MesaContext; optional */

/*
 * Drawable visual requests.  Zero means "choose the normal GLES2 default"
 * for component/depth/stencil sizes; samples defaults to zero and
 * double-buffering defaults to TRUE.  A request that cannot be represented
 * by the selected RadeonSI screen is rejected rather than approximated.
 */
#define MESA_DRAWABLE_RED_BITS \
   (MESA_TAG_BASE + 0x101U) /* uint32 */
#define MESA_DRAWABLE_GREEN_BITS \
   (MESA_TAG_BASE + 0x102U) /* uint32 */
#define MESA_DRAWABLE_BLUE_BITS \
   (MESA_TAG_BASE + 0x103U) /* uint32 */
#define MESA_DRAWABLE_ALPHA_BITS \
   (MESA_TAG_BASE + 0x104U) /* uint32 */
#define MESA_DRAWABLE_DEPTH_BITS \
   (MESA_TAG_BASE + 0x105U) /* uint32 */
#define MESA_DRAWABLE_STENCIL_BITS \
   (MESA_TAG_BASE + 0x106U) /* uint32 */
#define MESA_DRAWABLE_SAMPLES \
   (MESA_TAG_BASE + 0x107U) /* uint32 */
#define MESA_DRAWABLE_DOUBLE_BUFFERED \
   (MESA_TAG_BASE + 0x108U) /* BOOL */

#ifdef __cplusplus
}
#endif

#endif /* __amigaos4__ */

#endif /* MESA_MESA_DEFS_H */
