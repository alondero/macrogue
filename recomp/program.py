"""Load an Aztec C Macintosh application into a static memory image.

Mirrors what CODE 1's startup does at run time (CREL relocation of each code
segment, jump-table patching) so addresses are known at compile time.
"""
import struct

import layout
import rsrc
from m68k import s16

SKIP_INTRO_SOUND_WAIT = 0x285CC
INTRO_SOUND_WAIT_JSR = bytes.fromhex("4eb900f007b2")
BEHAVIOR_PATCHES = {SKIP_INTRO_SOUND_WAIT: (INTRO_SOUND_WAIT_JSR, b"\x4e\x71" * 3)}


class Segment:
    def __init__(self, num, base, data):
        self.num, self.base, self.data = num, base, data

    @property
    def end(self):
        return self.base + len(self.data)


class Program:
    def __init__(self, fork: bytes):
        self.resources = rsrc.parse(fork)
        code = rsrc.by_type(self.resources, b"CODE")
        crel = rsrc.by_type(self.resources, b"CREL")
        strs = rsrc.by_type(self.resources, b"STRS")
        self.a5 = layout.A5
        self.strs_base = layout.STRS_BASE
        self.strs = strs[0].data if 0 in strs else b""

        jt0 = code[0].data
        self.above_a5, self.below_a5, self.jt_len, self.jt_off = struct.unpack(">IIII", jt0[:16])

        self.segments = {}
        base = layout.CODE_BASE
        for num in sorted(k for k in code if k != 0):
            data = bytearray(code[num].data)
            if num in crel:
                self._apply_crel(data, crel[num].data)
            self.segments[num] = Segment(num, base, data)
            base = (base + len(data) + 0xFF) & ~0xFF
        patched = set()
        for seg in self.segments.values():
            for addr, (original, replacement) in BEHAVIOR_PATCHES.items():
                if seg.base <= addr < seg.end:
                    off = addr - seg.base
                    if len(original) != len(replacement) or off + len(original) > len(seg.data):
                        raise ValueError(f"bad behavior patch at {addr:06X}")
                    if bytes(seg.data[off:off + len(original)]) != original:
                        raise ValueError(f"behavior patch target mismatch at {addr:06X}")
                    seg.data[off:off + len(replacement)] = replacement
                    patched.add(addr)
        if patched != set(BEHAVIOR_PATCHES):
            raise ValueError("behavior patch target outside the code segments")
        if base > layout.SYS_BASE:
            raise ValueError("code does not fit below SYS_BASE")

        self.jt = []  # list of (entry_index, call_address, target_address, segnum)
        body = jt0[16:16 + self.jt_len]
        for i in range(len(body) // 8):
            off, _, seg, _ = struct.unpack(">HHHH", body[i * 8:i * 8 + 8])
            call = self.a5 + self.jt_off + i * 8 + 2
            target = self.segments[seg].base + 4 + off
            self.jt.append((i, call, target, seg))
        self.jt_by_call = {c: t for _, c, t, _ in self.jt}

    def _apply_crel(self, data, rel):
        for i in range(0, len(rel) - 1, 2):
            w = struct.unpack(">H", rel[i:i + 2])[0]
            add = self.strs_base if w & 1 else self.a5
            off = s16(w & 0xFFFE)
            old = struct.unpack(">I", data[off:off + 4])[0]
            data[off:off + 4] = struct.pack(">I", (old + add) & 0xFFFFFFFF)

    def segment_at(self, addr):
        for s in self.segments.values():
            if s.base <= addr < s.end:
                return s
        return None

    def read16(self, addr):
        s = self.segment_at(addr)
        if s is None or addr + 2 > s.end:
            return None
        o = addr - s.base
        return (s.data[o] << 8) | s.data[o + 1]

    def jt_table_bytes(self):
        """Jump table in Aztec's 'loaded' form: seg.w ; jmp abs.l"""
        out = bytearray()
        for _, _, target, seg in self.jt:
            out += struct.pack(">HHI", seg, 0x4EF9, target)
        return bytes(out)

    def resolve_jt(self, addr):
        """A5-relative jump-table call address -> code target."""
        return self.jt_by_call.get(addr)

    def is_jt_region(self, addr):
        return self.a5 + self.jt_off <= addr < self.a5 + self.jt_off + self.jt_len
