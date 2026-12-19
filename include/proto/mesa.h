/*
 * Copyright 2026
 * SPDX-License-Identifier: MIT
 * Generated from the frozen clean mesa.library ABI.  Do not edit.
 */

#ifndef PROTO_MESA_H
#define PROTO_MESA_H

#include <exec/libraries.h>
#include <mesa/mesa_defs.h>

#ifndef __NOLIBBASE__
#if defined(__cplusplus) && defined(__USE_AMIGAOS_NAMESPACE__)
extern struct AmigaOS::Library *MesaBase;
#else
extern struct Library *MesaBase;
#endif
#endif

#ifdef __amigaos4__
#include <interfaces/mesa.h>
#ifdef __USE_INLINE__
#include <inline4/mesa.h>
#endif
#ifndef __NOGLOBALIFACE__
#if defined(__cplusplus) && defined(__USE_AMIGAOS_NAMESPACE__)
extern struct AmigaOS::MesaIFace *IMesa;
#else
extern struct MesaIFace *IMesa;
#endif
#endif
#endif

#endif /* PROTO_MESA_H */
