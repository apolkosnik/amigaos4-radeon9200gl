/*
 * Copyright 2026
 * SPDX-License-Identifier: MIT
 * Generated from the frozen clean mesa.library ABI.  Do not edit.
 *
 * Only native lifecycle and resolver calls are inlined here.  Standard gl*
 * calls are ordinary symbols supplied by libGL.a or libGLESv2.a.
 */

#ifndef INLINE4_MESA_H
#define INLINE4_MESA_H

#include <interfaces/mesa.h>

#define MesaCreateWindowDrawable(window, tags, out_drawable) IMesa->MesaCreateWindowDrawable((window), (tags), (out_drawable))
#define MesaDestroyDrawable(drawable) IMesa->MesaDestroyDrawable((drawable))
#define MesaCreateContext(drawable, tags, out_context) IMesa->MesaCreateContext((drawable), (tags), (out_context))
#define MesaDestroyContext(context) IMesa->MesaDestroyContext((context))
#define MesaMakeCurrent(context, draw, read) IMesa->MesaMakeCurrent((context), (draw), (read))
#define MesaUnbindCurrent() IMesa->MesaUnbindCurrent()
#define MesaSwapBuffers(drawable) IMesa->MesaSwapBuffers((drawable))
#define MesaCreateBitmapDrawable(bitmap, tags, out_drawable) IMesa->MesaCreateBitmapDrawable((bitmap), (tags), (out_drawable))
#define MesaSetDrawableBitmap(drawable, bitmap) IMesa->MesaSetDrawableBitmap((drawable), (bitmap))
#define MesaGetProcAddress(name) IMesa->MesaGetProcAddress((name))

#endif /* INLINE4_MESA_H */
