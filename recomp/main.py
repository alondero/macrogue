"""Static recompiler driver: resource fork -> generated C sources."""
import argparse
import os

import layout
import traps
from analyze import Analysis
from emit import emit_function, fname
from program import Program

PRELUDE = '#include "cpu.h"\n#include "gen.h"\n\n'


def chunked_bytes(data, per=24):
    out = []
    for i in range(0, len(data), per):
        out.append("    " + ",".join(str(b) for b in data[i:i + per]) + ",")
    return "\n".join(out)


def generate(rsrc_path, out_dir):
    with open(rsrc_path, "rb") as f:
        fork = f.read()
    prog = Program(fork)
    an = Analysis(prog)
    funcs = an.run()
    os.makedirs(out_dir, exist_ok=True)

    def write(name, text):
        path = os.path.join(out_dir, name)
        if os.path.exists(path):
            with open(path, encoding="utf-8") as f:
                if f.read() == text:
                    return
        with open(path, "w", encoding="utf-8", newline="\n") as f:
            f.write(text)

    write("layout.h", layout.c_header())
    write("trapnames.c", traps.c_table())

    protos = ["#pragma once", "#include <stdint.h>"]
    protos += [f"void {fname(a)}(void);" for a in sorted(funcs)]
    write("gen.h", "\n".join(protos) + "\n")

    by_seg = {}
    for a, f in funcs.items():
        by_seg.setdefault(prog.segment_at(a).num, []).append(f)
    for seg, fl in by_seg.items():
        body = [PRELUDE]
        for f in sorted(fl, key=lambda f: f.entry):
            body.append(emit_function(an, f, funcs))
            body.append("")
        write(f"seg_{seg:02d}.c", "\n".join(body))

    img = ['#include "cpu.h"', '#include "gen.h"', '#include "runtime.h"', ""]
    for num, s in sorted(prog.segments.items()):
        img.append(f"static const uint8_t seg{num}[{len(s.data)}] = {{")
        img.append(chunked_bytes(s.data))
        img.append("};")
    img.append("const CodeSegment rt_segments[] = {")
    for num, s in sorted(prog.segments.items()):
        img.append(f"    {{ {num}, 0x{s.base:X}u, {len(s.data)}u, seg{num} }},")
    img.append("};")
    img.append(f"const int rt_segment_count = {len(prog.segments)};")
    jt = prog.jt_table_bytes()
    img.append(f"const uint8_t rt_jump_table[{len(jt)}] = {{")
    img.append(chunked_bytes(jt))
    img.append("};")
    img.append(f"const uint32_t rt_jump_table_offset = 0x{prog.jt_off:X}u;")
    img.append(f"const uint32_t rt_jump_table_size = {len(jt)}u;")
    img.append(f"const uint32_t rt_below_a5 = 0x{prog.below_a5:X}u;")
    img.append(f"const uint32_t rt_above_a5 = 0x{prog.above_a5:X}u;")
    img.append(f"const uint32_t rt_entry_point = 0x{prog.jt[0][2]:X}u;")
    img.append("const FuncEntry rt_functions[] = {")
    for a in sorted(funcs):
        img.append(f"    {{ 0x{a:X}u, {fname(a)} }},")
    img.append("};")
    img.append(f"const int rt_function_count = {len(funcs)};")
    write("image.c", "\n".join(img) + "\n")

    rsrc_abs = os.path.abspath(rsrc_path).replace("\\", "/")
    write("rsrcfork.S", f""".section .rdata,"dr"
.global rt_rsrc_fork
.global rt_rsrc_fork_end
.balign 16
rt_rsrc_fork:
.incbin "{rsrc_abs}"
rt_rsrc_fork_end:
""")
    return prog, an, funcs


if __name__ == "__main__":
    ap = argparse.ArgumentParser()
    ap.add_argument("rsrc")
    ap.add_argument("out")
    a = ap.parse_args()
    prog, an, funcs = generate(a.rsrc, a.out)
    n = sum(len(f.insns) for f in funcs.values())
    print(f"{len(funcs)} functions, {n} instructions -> {a.out}")
