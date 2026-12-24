#!/usr/bin/env python3
"""FIX 188 (AI-assisted): make an exefs/main.npdm override that lets an installed forwarder use CPU core 3.

Takes a main.npdm that already allows cores 0-3 for another forwarder and changes only its program id.
Usage: make_core3_npdm.py <template main.npdm> <new program id, 16 hex digits> <output file>
Goes on the card as atmosphere/contents/<PROGRAM ID>/exefs/main.npdm; deleting that folder undoes it.
"""
import struct
import sys


def main():
    src, pid_text, out = sys.argv[1:4]
    pid = int(pid_text, 16)
    d = bytearray(open(src, "rb").read())
    assert d[:4] == b"META" and len(pid_text) == 16
    aci, _, acid, _ = struct.unpack("<IIII", d[0x70:0x80])
    assert d[aci : aci + 4] == b"ACI0" and d[acid + 0x200 : acid + 0x204] == b"ACID"
    old = struct.unpack("<Q", d[aci + 0x10 : aci + 0x18])[0]
    for off in (aci + 0x10, acid + 0x210, acid + 0x218):
        assert struct.unpack("<Q", d[off : off + 8])[0] == old, "unexpected layout"
        d[off : off + 8] = struct.pack("<Q", pid)
    assert struct.pack("<Q", old) not in d, "the old id is still used somewhere"
    open(out, "wb").write(d)
    print(f"{old:016X} -> {pid:016X}, {len(d)} bytes: {out}")


main()
