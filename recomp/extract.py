"""Unpack the game's resource fork from the StuffIt'd DiskCopy floppy image.

mac_rogue.image_.sit -> (unar) Mac Rogue.image (DiskCopy 4.2)
                     -> (machfs) HFS volume -> "Mac Rogue 3.0:Mac Rogue" resource fork
"""
import os
import struct
import subprocess
import sys
import tempfile

import machfs

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "tools"))
from fetch_unar import ensure_unar  # noqa: E402

APP_PATH = ("Mac Rogue 3.0", "Mac Rogue")


def diskcopy_payload(image: bytes) -> bytes:
    data_size = struct.unpack(">I", image[64:68])[0]
    if image[82:84] != b"\x01\x00":
        raise ValueError("not a DiskCopy 4.2 image")
    return image[84:84 + data_size]


def extract_app_rsrc(sit_path: str) -> bytes:
    unar = ensure_unar()
    with tempfile.TemporaryDirectory() as tmp:
        subprocess.run([unar, "-q", "-k", "visible", "-o", tmp, sit_path], check=True,
                       stdout=subprocess.DEVNULL)
        with open(os.path.join(tmp, "Mac Rogue.image"), "rb") as f:
            image = f.read()
    vol = machfs.Volume()
    vol.read(diskcopy_payload(image))
    node = vol
    for part in APP_PATH:
        node = node[part]
    if node.type != b"APPL" or node.creator != b"RoGu":
        raise ValueError("unexpected application file")
    return bytes(node.rsrc)


if __name__ == "__main__":
    rsrc = extract_app_rsrc(sys.argv[1])
    with open(sys.argv[2], "wb") as f:
        f.write(rsrc)
    print(f"wrote {len(rsrc)} bytes")
