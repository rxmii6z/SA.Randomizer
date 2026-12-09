"""Stage 1, pass A (slow, run once): disassemble the main .text of the clean gta_sa.exe 1.0 US and record
every instruction that names an absolute address in .rdata / .data, plus every function start (call targets).

usage: zonescan.py            -> writes zonescan.pkl next to this script
"""
import os
import pickle
import re
import struct
import sys

import capstone

sys.path.insert(0, os.environ.get("SA_TOOLS", os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "tools")))
import disasm as D  # noqa: E402

TEXT_LO, TEXT_HI = 0x401000, 0x857000
DATA_LO, DATA_HI = 0x858000, 0xC9E000          # .rdata + .data of the original image
HEX = re.compile(r"0x([0-9a-f]{6,8})")

# function starts: destinations of E8 calls that land in the main .text
starts = set()
for name, vs, sva, rs, ro in D.sections:
    if not name.startswith(b".text"):
        continue
    seg = D.data[ro:ro + rs]
    for i in range(len(seg) - 5):
        if seg[i] != 0xE8:
            continue
        a = D.base + sva + i
        dst = (a + 5 + struct.unpack_from("<i", seg, i + 1)[0]) & 0xFFFFFFFF
        if TEXT_LO <= dst < TEXT_HI:
            starts.add(dst)
# function pointers stored in data (vtables, callback tables)
for name, vs, sva, rs, ro in D.sections:
    if name.rstrip(b"\0") not in (b".rdata", b".data"):
        continue
    seg = D.data[ro:ro + rs]
    for i in range(0, len(seg) - 4, 4):
        v = struct.unpack_from("<I", seg, i)[0]
        if TEXT_LO < v < TEXT_HI and D.read(v - 1, 1)[0] in (0x90, 0xCC, 0xC3, 0xC2):
            starts.add(v)
print("function starts", len(starts))

md = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_32)
md.detail = False
md.skipdata = True
code = D.read(TEXT_LO, TEXT_HI - TEXT_LO)
insns = []          # (addr, mnemonic, op_str, next3) for data references
window = []         # last instructions, to attach the 3 that follow a reference
pending = []
for i in md.disasm(code, TEXT_LO):
    if i.mnemonic == ".byte":
        continue
    rec = (i.address, i.mnemonic, i.op_str)
    for p in pending:
        p[3].append(rec)
    pending = [p for p in pending if len(p[3]) < 3]
    refs = [int(v, 16) for v in HEX.findall(i.op_str)]
    refs = [a for a in refs if DATA_LO <= a < DATA_HI]
    if refs:
        entry = [i.address, i.mnemonic, i.op_str, []]
        insns.append(entry)
        pending.append(entry)
print("data references", len(insns))
out = os.path.join(os.path.dirname(os.path.abspath(__file__)), "zonescan.pkl")
with open(out, "wb") as f:
    pickle.dump({"starts": sorted(starts), "insns": insns}, f)
print("written", out)
