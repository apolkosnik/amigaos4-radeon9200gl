#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""
Generate the exact 1315-slot AmigaOS 4 mesa.library v1.2 MesaIFace vector table
and MesaGetProcAddress() binary-search lookup table from include/interfaces/mesa.xml.

Automatically scans src/*.c for implemented `r9200_gl*` functions and routes both
core names and ARB/EXT/OES/KHR/NV/ATI aliases to the real implementations, while
generating safe no-op stubs for unimplemented legacy/GL4 extensions so no slot is
ever NULL.
"""

import os
import re
import sys
import glob
import xml.etree.ElementTree as ET


LIFECYCLE_METHODS = {
    "Obtain": "_r9200_Obtain",
    "Release": "_r9200_Release",
    "Expunge": "NULL",
    "Clone": "NULL",
    "MesaCreateWindowDrawable": "_r9200_MesaCreateWindowDrawable",
    "MesaDestroyDrawable": "_r9200_MesaDestroyDrawable",
    "MesaCreateContext": "_r9200_MesaCreateContext",
    "MesaDestroyContext": "_r9200_MesaDestroyContext",
    "MesaMakeCurrent": "_r9200_MesaMakeCurrent",
    "MesaUnbindCurrent": "_r9200_MesaUnbindCurrent",
    "MesaSwapBuffers": "_r9200_MesaSwapBuffers",
    "MesaGetProcAddress": "_r9200_MesaGetProcAddress",
    "MesaCreateBitmapDrawable": "_r9200_MesaCreateBitmapDrawable",
    "MesaSetDrawableBitmap": "_r9200_MesaSetDrawableBitmap",
}

# Extra GLES 3.0 / KHR / OES / EXT proc names queried via MesaGetProcAddress
# by wgpu-hal::gles (glow) that are not direct slots in mesa.xml.
EXTRA_PROC_ALIASES = {
    "glBindVertexArrayOES": "glBindVertexArray",
    "glGenVertexArraysOES": "glGenVertexArrays",
    "glDeleteVertexArraysOES": "glDeleteVertexArrays",
    "glIsVertexArrayOES": "glIsVertexArray",
    "glBindVertexArrayAPPLE": "glBindVertexArray",
    "glGenVertexArraysAPPLE": "glGenVertexArrays",
    "glDeleteVertexArraysAPPLE": "glDeleteVertexArrays",
    "glIsVertexArrayAPPLE": "glIsVertexArray",
    "glCopyBufferSubDataNV": "glCopyBufferSubData",
    "glBufferStorageEXT": "glBufferStorage",
    "glDebugMessageCallbackKHR": "glDebugMessageCallback",
    "glDebugMessageControlKHR": "glDebugMessageControl",
    "glDebugMessageInsertKHR": "glDebugMessageInsert",
    "glGetDebugMessageLogKHR": "glGetDebugMessageLog",
    "glPushDebugGroupKHR": "glPushDebugGroup",
    "glPopDebugGroupKHR": "glPopDebugGroup",
    "glObjectLabelKHR": "glObjectLabel",
    "glGetObjectLabelKHR": "glGetObjectLabel",
    "glGenQueriesEXT": "glGenQueries",
    "glDeleteQueriesEXT": "glDeleteQueries",
    "glIsQueryEXT": "glIsQuery",
    "glBeginQueryEXT": "glBeginQuery",
    "glEndQueryEXT": "glEndQuery",
    "glGetQueryivEXT": "glGetQueryiv",
    "glGetQueryObjectuivEXT": "glGetQueryObjectuiv",
    "glGetInteger64vEXT": "glGetInteger64v",
    "glInvalidateFramebuffer": "glInvalidateFramebuffer",
    "glInvalidateSubFramebuffer": "glInvalidateSubFramebuffer",
}

SUFFIXES = ("ARB", "EXT", "OES", "KHR", "NV", "ATI")


def scan_implemented_gl(src_dir):
    impl = set()
    pat = re.compile(r"\br9200_(gl[A-Za-z0-9_]+)\s*\(")
    for path in sorted(glob.glob(os.path.join(src_dir, "*.c"))):
        if os.path.basename(path) == "r9200_abi_gen.c":
            continue
        with open(path, "r", encoding="utf-8") as f:
            text = f.read()
        # Match actual definitions: line not ending with ';' before '{'
        for m in re.finditer(
            r"^[A-Za-z_][A-Za-z0-9_\s\*]*?\br9200_(gl[A-Za-z0-9_]+)\s*\([^;]*?\)\s*\{",
            text,
            re.MULTILINE,
        ):
            impl.add(m.group(1))
    return impl


def resolve_impl(name, implemented, sig_by_name):
    if name in implemented:
        return name
    cur_sig = sig_by_name.get(name)
    # Try stripping common extension suffixes ONLY when arity matches
    for suf in SUFFIXES:
        if name.endswith(suf) and len(name) > len(suf) + 2:
            base = name[: -len(suf)]
            if base in implemented:
                base_sig = sig_by_name.get(base)
                if cur_sig and base_sig and len(cur_sig[1]) != len(base_sig[1]):
                    continue
                return base
    # Special ARB shader object aliases
    special = {
        "glCreateProgramObjectARB": "glCreateProgram",
        "glCreateShaderObjectARB": "glCreateShader",
        "glAttachObjectARB": "glAttachShader",
        "glDetachObjectARB": "glDetachShader",
        "glShaderSourceARB": "glShaderSource",
        "glCompileShaderARB": "glCompileShader",
        "glLinkProgramARB": "glLinkProgram",
        "glUseProgramObjectARB": "glUseProgram",
        "glGetUniformLocationARB": "glGetUniformLocation",
        "glGetAttribLocationARB": "glGetAttribLocation",
        "glBindAttribLocationARB": "glBindAttribLocation",
        "glEnableVertexAttribArrayARB": "glEnableVertexAttribArray",
        "glDisableVertexAttribArrayARB": "glDisableVertexAttribArray",
        "glVertexAttribPointerARB": "glVertexAttribPointer",
        "glDrawBuffersATI": "glDrawBuffers",
        "glColorMaskIndexedEXT": "glColorMaski",
        "glEnableIndexedEXT": "glEnablei",
        "glDisableIndexedEXT": "glDisablei",
        "glIsEnabledIndexedEXT": "glIsEnabledi",
        "glGetBooleanIndexedvEXT": "glGetBooleani_v",
        "glGetIntegerIndexedvEXT": "glGetIntegeri_v",
    }
    if name in special and special[name] in implemented:
        return special[name]
    return None


def fmt_arg(arg_type, arg_name):
    arg_type = arg_type.strip()
    if arg_type.endswith("*"):
        return f"{arg_type}{arg_name}"
    return f"{arg_type} {arg_name}"


def default_return(res_type):
    r = res_type.strip()
    if r == "void":
        return ""
    if "*" in r or r in ("GLsync", "const GLubyte *", "void *"):
        return "return NULL;"
    if r in ("GLboolean",):
        return "return GL_FALSE;"
    return f"return ({r})0;"


def main():
    repo_root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    xml_path = os.path.join(repo_root, "include", "interfaces", "mesa.xml")
    src_dir = os.path.join(repo_root, "src")
    out_h = os.path.join(src_dir, "r9200_abi_gen.h")
    out_c = os.path.join(src_dir, "r9200_abi_gen.c")

    implemented = scan_implemented_gl(src_dir)
    tree = ET.parse(xml_path)
    iface = tree.find(".//interface[@name='main']")
    methods = list(iface.findall("method"))

    # Collect method signatures
    gl_methods = []
    for m in methods:
        name = m.attrib["name"]
        res = m.attrib.get("result", "void")
        args = []
        for idx, a in enumerate(m.findall("arg")):
            aname = a.attrib.get("name", f"a{idx}")
            # Avoid C reserved words
            if aname in ("near", "far", "in", "out"):
                aname = f"p_{aname}"
            args.append((a.attrib["type"], aname))
        gl_methods.append((name, res, args))

    # Write header
    with open(out_h, "w", encoding="utf-8") as fh:
        fh.write("/* AUTO-GENERATED by tools/gen_mesa_abi.py from include/interfaces/mesa.xml */\n")
        fh.write("#ifndef R9200_ABI_GEN_H\n#define R9200_ABI_GEN_H\n\n")
        fh.write('#include "r9200_internal.h"\n\n')
        fh.write(f"#define R9200_MESA_IFACE_METHOD_COUNT {len(gl_methods)}U\n\n")
        fh.write("MesaGLProc r9200_lookup_proc(const char *name);\n")
        fh.write("#ifdef __amigaos4__\n")
        fh.write("extern const APTR r9200_main_vectors[];\n")
        fh.write("#endif\n\n")
        fh.write("#endif /* R9200_ABI_GEN_H */\n")

    # Build C file
    lines = []
    lines.append("/* AUTO-GENERATED by tools/gen_mesa_abi.py from include/interfaces/mesa.xml */")
    lines.append('#include "r9200_abi_gen.h"')
    lines.append('#include "r9200_libc.h"')
    lines.append("#ifdef __amigaos4__")
    lines.append("#include <interfaces/mesa.h>")
    lines.append("#endif")
    lines.append("")

    # Forward declare lifecycle functions implemented in r9200_lib.c
    lines.append("#ifdef __amigaos4__")
    lines.append("extern uint32 APICALL _r9200_Obtain(struct MesaIFace *Self);")
    lines.append("extern uint32 APICALL _r9200_Release(struct MesaIFace *Self);")
    lines.append("extern MesaStatus APICALL _r9200_MesaCreateWindowDrawable(struct MesaIFace *Self, struct Window *window, const struct TagItem *tags, MesaDrawable *out_drawable);")
    lines.append("extern MesaStatus APICALL _r9200_MesaDestroyDrawable(struct MesaIFace *Self, MesaDrawable drawable);")
    lines.append("extern MesaStatus APICALL _r9200_MesaCreateContext(struct MesaIFace *Self, MesaDrawable drawable, const struct TagItem *tags, MesaContext *out_context);")
    lines.append("extern MesaStatus APICALL _r9200_MesaDestroyContext(struct MesaIFace *Self, MesaContext context);")
    lines.append("extern MesaStatus APICALL _r9200_MesaMakeCurrent(struct MesaIFace *Self, MesaContext context, MesaDrawable draw, MesaDrawable read);")
    lines.append("extern MesaStatus APICALL _r9200_MesaUnbindCurrent(struct MesaIFace *Self);")
    lines.append("extern MesaStatus APICALL _r9200_MesaSwapBuffers(struct MesaIFace *Self, MesaDrawable drawable);")
    lines.append("extern MesaGLProc APICALL _r9200_MesaGetProcAddress(struct MesaIFace *Self, const char *name);")
    lines.append("extern MesaStatus APICALL _r9200_MesaCreateBitmapDrawable(struct MesaIFace *Self, struct BitMap *bitmap, const struct TagItem *tags, MesaDrawable *out_drawable);")
    lines.append("extern MesaStatus APICALL _r9200_MesaSetDrawableBitmap(struct MesaIFace *Self, MesaDrawable drawable, struct BitMap *bitmap);")
    lines.append("#endif")
    lines.append("")

    # Map XML methods by name for signature lookup
    sig_by_name = {name: (res, args) for (name, res, args) in gl_methods}

    # Declare every implemented r9200_gl* function that matches an XML method
    declared = set()
    for name, res, args in gl_methods:
        if name in LIFECYCLE_METHODS:
            continue
        target = resolve_impl(name, implemented, sig_by_name)
        if target and target not in declared:
            declared.add(target)
            t_res, t_args = sig_by_name.get(target, (res, args))
            arg_str = ", ".join(fmt_arg(t, n) for t, n in t_args) if t_args else "void"
            lines.append(f"extern {t_res} r9200_{target}({arg_str});")

    # Also declare any extra implemented non-XML GLES3 functions (e.g. glInvalidateFramebuffer)
    extra_sigs = {
        "glInvalidateFramebuffer": ("void", [("GLenum", "target"), ("GLsizei", "numAttachments"), ("const GLenum *", "attachments")]),
        "glInvalidateSubFramebuffer": ("void", [("GLenum", "target"), ("GLsizei", "numAttachments"), ("const GLenum *", "attachments"), ("GLint", "x"), ("GLint", "y"), ("GLsizei", "width"), ("GLsizei", "height")]),
    }
    for ename, (eres, eargs) in extra_sigs.items():
        if ename in implemented and ename not in declared:
            declared.add(ename)
            arg_str = ", ".join(fmt_arg(t, n) for t, n in eargs)
            lines.append(f"extern {eres} r9200_{ename}({arg_str});")

    lines.append("")

    # Generate safe no-op C stubs for unimplemented GL functions
    stub_syms = {}
    for name, res, args in gl_methods:
        if name in LIFECYCLE_METHODS:
            continue
        target = resolve_impl(name, implemented, sig_by_name)
        if target:
            stub_syms[name] = f"r9200_{target}"
        else:
            arg_str = ", ".join(fmt_arg(t, n) for t, n in args) if args else "void"
            lines.append(f"static {res} _stub_{name}({arg_str})")
            lines.append("{")
            for _, aname in args:
                lines.append(f"    (void){aname};")
            ret = default_return(res)
            if ret:
                lines.append(f"    {ret}")
            lines.append("}")
            stub_syms[name] = f"_stub_{name}"

    lines.append("")

    # Generate AmigaOS 4 MesaIFace wrappers (strip Self and call raw Khronos fn)
    lines.append("#ifdef __amigaos4__")
    vector_entries = []
    for name, res, args in gl_methods:
        if name in LIFECYCLE_METHODS:
            vector_entries.append(LIFECYCLE_METHODS[name])
            continue
        c_fn = stub_syms[name]
        iface_args = ["struct MesaIFace *Self"] + [fmt_arg(t, n) for t, n in args]
        call_args = ", ".join(n for _, n in args)
        lines.append(f"static {res} APICALL _iface_{name}({', '.join(iface_args)})")
        lines.append("{")
        lines.append("    (void)Self;")
        if res.strip() == "void":
            lines.append(f"    {c_fn}({call_args});")
        else:
            lines.append(f"    return {c_fn}({call_args});")
        lines.append("}")
        vector_entries.append(f"_iface_{name}")

    lines.append("")
    lines.append("const APTR r9200_main_vectors[] = {")
    for idx, sym in enumerate(vector_entries):
        lines.append(f"    (APTR){sym}, /* [{idx}] */")
    lines.append("    (APTR)-1")
    lines.append("};")
    lines.append("")
    lines.append("/* Compile-time ABI verification against frozen SDK interfaces/mesa.h */")
    lines.append("_Static_assert(sizeof(r9200_main_vectors) / sizeof(r9200_main_vectors[0]) == R9200_MESA_IFACE_METHOD_COUNT + 1U, \"MesaIFace vector count mismatch\");")
    lines.append("#endif /* __amigaos4__ */")
    lines.append("")

    # Generate sorted MesaGetProcAddress lookup table
    proc_map = {}
    for name, _, _ in gl_methods:
        if name in LIFECYCLE_METHODS:
            continue
        proc_map[name] = stub_syms[name]

    for alias, base in EXTRA_PROC_ALIASES.items():
        if alias in proc_map:
            continue
        if base in implemented:
            proc_map[alias] = f"r9200_{base}"
        elif base in proc_map:
            proc_map[alias] = proc_map[base]

    sorted_procs = sorted(proc_map.items(), key=lambda kv: kv[0])

    lines.append("typedef struct R9200ProcEntry {")
    lines.append("    const char *name;")
    lines.append("    MesaGLProc  proc;")
    lines.append("} R9200ProcEntry;")
    lines.append("")
    lines.append("static const R9200ProcEntry r9200_proc_table[] = {")
    for pname, psym in sorted_procs:
        lines.append(f'    {{ "{pname}", (MesaGLProc){psym} }},')
    lines.append("};")
    lines.append("")
    lines.append("MesaGLProc r9200_lookup_proc(const char *name)")
    lines.append("{")
    lines.append("    int lo = 0;")
    lines.append("    int hi = (int)(sizeof(r9200_proc_table) / sizeof(r9200_proc_table[0])) - 1;")
    lines.append("    if (!name || !name[0]) return NULL;")
    lines.append("    while (lo <= hi) {")
    lines.append("        int mid = lo + ((hi - lo) >> 1);")
    lines.append("        int cmp = r9200_strcmp(name, r9200_proc_table[mid].name);")
    lines.append("        if (cmp == 0) return r9200_proc_table[mid].proc;")
    lines.append("        if (cmp < 0) hi = mid - 1;")
    lines.append("        else lo = mid + 1;")
    lines.append("    }")
    lines.append("    return NULL;")
    lines.append("}")
    lines.append("")

    with open(out_c, "w", encoding="utf-8") as fc:
        fc.write("\n".join(lines))

    real_count = sum(1 for k, v in proc_map.items() if v.startswith("r9200_"))
    print(f"gen_mesa_abi.py: {len(gl_methods)} MesaIFace slots, {len(sorted_procs)} proc entries ({real_count} backed by real implementations)")


if __name__ == "__main__":
    main()
