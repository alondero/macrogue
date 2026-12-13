"""Report which A-line traps (and dispatch selectors) the recompiled code can reach."""
import sys

from analyze import Analysis
from program import Program
from traps import trap_name

# traps whose routine selector is pushed as the last word argument
STACK_SELECTOR = {0xA9E7, 0xA9EA, 0xA9EB, 0xA9EE, 0xA9ED, 0xA82E}
# traps whose selector is in D0
D0_SELECTOR = {0xAB1D, 0xAA52, 0xA060, 0xA8B5, 0xA0DD}


def _selector(f, addrs, i, trap):
    for back in range(1, 6):
        if i - back < 0:
            break
        p = f.insns[addrs[i - back]]
        if trap in STACK_SELECTOR and p.op == "move" and p.sz == 2 and p.src.mode == "imm" \
                and p.dst.mode == "pd" and p.dst.reg == 7:
            return p.src.imm
        if trap in D0_SELECTOR and p.op in ("moveq", "move") and p.dst.mode == "dn" and p.dst.reg == 0 \
                and p.src.mode == "imm":
            return p.src.imm & 0xFFFFFFFF
    return None


def trap_uses(an, funcs):
    """Returns {trap: set(selectors)}; None in the set marks an unresolved selector."""
    uses = {}
    for f in funcs.values():
        addrs = sorted(f.insns)
        for i, a in enumerate(addrs):
            ins = f.insns[a]
            if ins.op != "aline":
                continue
            sels = uses.setdefault(ins.extra, set())
            if ins.extra in STACK_SELECTOR or ins.extra in D0_SELECTOR:
                sels.add(_selector(f, addrs, i, ins.extra))
    return uses


def main():
    with open(sys.argv[1], "rb") as f:
        prog = Program(f.read())
    an = Analysis(prog)
    funcs = an.run()
    for trap, sels in sorted(trap_uses(an, funcs).items()):
        s = " ".join("?" if x is None else hex(x) for x in sorted(sels, key=lambda v: -1 if v is None else v))
        print(f"{trap:04X} {trap_name(trap):24s} {s}")


if __name__ == "__main__":
    main()
