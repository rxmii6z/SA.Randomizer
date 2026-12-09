"""Stage 1, pass B (fast): classify every global of gta_sa.exe 1.0 US by the subsystem whose code uses it, and
guess its type from the instructions. Reads zonescan.pkl (pass A).

usage: zonemap.py [--inc ..\\src\\zones.inc] [--report ..\\docs\\zones-report.md] [--check]
  --check  only verify the anchors (known functions must be function starts inside their range)
"""
import argparse
import bisect
import collections
import os
import pickle
import re
import sys

sys.path.insert(0, os.environ.get("SA_TOOLS", os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "tools")))
import disasm as D  # noqa: E402

HERE = os.path.dirname(os.path.abspath(__file__))

# Code ranges by subsystem (the linker keeps each source file's functions together). First match wins, so the
# small ranges come before the big ones they sit in. "x-..." subsystems are never touched.
RANGES = [
    (0x438000, 0x43A000, "Misc"),        # CCheat
    (0x5CF000, 0x5D6000, "x-Save"),      # CGenericGameStorage
    (0x619000, 0x61A000, "x-Save"),      # C_PcSave
    (0x406000, 0x40F000, "x-Streaming"),
    (0x40F000, 0x41A000, "Collision"),   # CColModel, CCollision
    (0x41A000, 0x438000, "Traffic"),     # CCarAI, CAutoPilot, CCarCtrl
    (0x43A000, 0x44D000, "Misc"),        # garages, entry-exits...
    (0x44D000, 0x453000, "Traffic"),     # CPathFind
    (0x463000, 0x48C000, "Missions"),    # CTheScripts, CRunningScript, opcode handlers
    (0x4C0000, 0x4D6000, "Peds"),        # animation
    (0x4D6000, 0x508000, "Audio"),
    (0x508000, 0x52C000, "Camera"),      # CCam, CCamera
    (0x52C000, 0x52E000, "Weather"),     # CClock
    (0x53A000, 0x53B000, "Misc"),        # CFire
    (0x53B000, 0x53F000, "x-Core"),      # CGame, main loop
    (0x53F000, 0x542000, "x-Input"),     # CPad
    (0x542000, 0x553000, "Physics"),     # CPhysical
    (0x553000, 0x557000, "Lod"),         # CRenderer, visibility
    (0x55F000, 0x562000, "Weather"),     # CTimeCycle
    (0x562000, 0x572000, "Misc"),        # CWorld, CPlayerInfo
    (0x572000, 0x582000, "x-Menu"),      # CMenuManager
    (0x582000, 0x591000, "Hud"),         # CRadar, CHud
    (0x5D6000, 0x6A0000, "Peds"),        # CPed, tasks, CPlayerPed, CPopulation
    (0x6A0000, 0x6FA000, "Vehicles"),    # CAutomobile, CBike, planes, boats, handling, trains
    (0x6FA000, 0x6FD000, "Visual"),      # CCoronas
    (0x700000, 0x70A000, "Visual"),      # CShadows
    (0x718000, 0x71B000, "x-Font"),      # CFont: the meter must stay readable
    (0x72A000, 0x72D000, "Weather"),     # CWeather
    (0x734000, 0x73A000, "Misc"),        # explosions
    (0x73A000, 0x745000, "Weapons"),     # CWeapon, CWeaponInfo
    (0x400000, 0x406000, "Misc"),
    (0x453000, 0x45C000, "Misc"),        # CPickups and counters
    (0x45C000, 0x463000, "x-Replay"),    # CReplay buffers
    (0x48C000, 0x498000, "Missions"),    # script task commands
    (0x498000, 0x49E000, "Misc"),        # shops, unique jumps, tags
    (0x49E000, 0x4AC000, "Visual"),      # particles, Fx systems
    (0x4AC000, 0x4C0000, "Peds"),        # ped events and responses
    (0x52E000, 0x532000, "x-Menu"),      # frontend sprites
    (0x532000, 0x53A000, "x-Core"),      # CGame init
    (0x557000, 0x55C000, "x-Save"),      # CStats (saved)
    (0x55C000, 0x55F000, "Collision"),   # CSurfaceInfos (surface.dat)
    (0x591000, 0x5A0000, "Misc"),        # interiors, objects
    (0x5A0000, 0x5AA000, "x-Loading"),   # script / procobj / player clothes loading
    (0x5AA000, 0x5B0000, "Hud"),         # credits
    (0x5B0000, 0x5C4000, "x-Loading"),   # cutscenes, CFileLoader, data files
    (0x5C4000, 0x5CF000, "Misc"),
    (0x6FC000, 0x700000, "Visual"),      # plates, special fx
    (0x70A000, 0x712000, "Visual"),
    (0x712000, 0x718000, "Weather"),     # clouds, sky, moon
    (0x71B000, 0x72A000, "Visual"),      # skids, checkpoints, markers
    (0x72D000, 0x734000, "x-Engine"),    # memory, txd, visibility plugins
    (0x745000, 0x857000, "x-Engine"),    # PC layer, RenderWare
]

# Known functions: each must be a function start inside a range of its subsystem.
ANCHORS = [
    (0x4087E0, "x-Streaming", "CStreaming::RequestModel"),
    (0x40E670, "x-Streaming", "CStreaming::Update"),
    (0x4185C0, "Collision", "CCollision::ProcessColModels"),
    (0x430050, "Traffic", "CCarCtrl::GenerateOneRandomCar"),
    (0x4341C0, "Traffic", "CCarCtrl::GenerateRandomCars"),
    (0x41DA30, "Traffic", "CCarAI::UpdateCarAI"),
    (0x46A000, "Missions", "CTheScripts::Process"),
    (0x4D34F0, "Peds", "RpAnimBlendClumpUpdateAnimations"),
    (0x507750, "Audio", "CAudioEngine::Service"),
    (0x52B730, "Camera", "CCamera::Process"),
    (0x526FC0, "Camera", "CCam::Process"),
    (0x52CF10, "Weather", "CClock::Update"),
    (0x53BEE0, "x-Core", "CGame::Process"),
    (0x541C40, "x-Input", "CPad::Update"),
    (0x54DFB0, "Physics", "CPhysical::ProcessCollision"),
    (0x542DD0, "Physics", "CPhysical::ApplyMoveSpeed"),
    (0x554230, "Lod", "CRenderer::SetupEntityVisibility"),
    (0x5556E0, "Lod", "CRenderer::ConstructRenderList"),
    (0x561760, "Weather", "CTimeCycle::Update"),
    (0x5684A0, "Misc", "CWorld::Process"),
    (0x57B440, "x-Menu", "CMenuManager::Process"),
    (0x58FAE0, "Hud", "CHud::Draw"),
    (0x5D13E0, "x-Save", "GenericSave"),
    (0x60EA90, "Peds", "CPlayerPed::ProcessControl"),
    (0x616650, "Peds", "CPopulation::Update"),
    (0x6B1880, "Vehicles", "CAutomobile::ProcessControl"),
    (0x6D05E0, "Vehicles", "cTransmission::CalculateDriveAcceleration"),
    (0x6D0460, "Vehicles", "cTransmission::InitGearRatios"),
    (0x6FADF0, "Visual", "CCoronas::Update"),
    (0x6FAEC0, "Visual", "CCoronas::Render"),
    (0x71A700, "x-Font", "CFont::PrintString"),
    (0x72B850, "Weather", "CWeather::Update"),
    (0x742300, "Weapons", "CWeapon::Fire"),
]

FLOAT_SSE = re.compile(r"ss$")
OPER = re.compile(r"(byte|word|dword|qword|tbyte|xmmword) ptr \[([^\]]+)\]")


def sub_of(a):
    for lo, hi, s in RANGES:
        if lo <= a < hi:
            return s
    return "Unknown"


def operands(op_str):
    parts, depth, cur = [], 0, ""
    for ch in op_str:
        if ch == "[":
            depth += 1
        elif ch == "]":
            depth -= 1
        if ch == "," and depth == 0:
            parts.append(cur.strip())
            cur = ""
        else:
            cur += ch
    if cur.strip():
        parts.append(cur.strip())
    return parts


def classify(entry):
    """-> list of (addr, kind, size, write) for the data addresses this instruction names"""
    addr, mn, op, nxt = entry
    out = []
    ops = operands(op)
    for k, o in enumerate(ops):
        m = OPER.search(o)
        if m:
            size, inner = m.group(1), m.group(2).replace(" ", "")
            hx = re.findall(r"0x([0-9a-f]+)", inner)
            if not hx:
                continue
            a = int(hx[-1], 16)
            if not (0x858000 <= a < 0xC9E000):
                continue
            direct = inner == f"0x{a:x}"
            write = k == 0 and mn in ("mov", "add", "sub", "inc", "dec", "or", "and", "xor", "fstp", "fst", "fistp",
                                      "fist", "movss", "movsd", "setne", "sete", "neg", "not", "shl", "shr")
            if mn.startswith("f") and mn not in ("fnstsw",):
                kind = "f32" if size == "dword" else "f64" if size == "qword" else "i16" if size == "word" else "x"
                if mn.startswith("fi"):
                    kind = "i32" if size == "dword" else "i16"
            elif FLOAT_SSE.search(mn) and size == "dword":
                kind = "f32"
            elif mn in ("call", "jmp"):
                kind = "ptr"
            elif size == "byte":
                kind = "u8"
            elif size == "word":
                kind = "u16"
            elif size == "dword":
                kind = "i32"
                if mn == "mov" and k == 1:      # mov reg, [addr]: a pointer if the register is then dereferenced
                    reg = ops[0]
                    for _, nm, no in nxt:
                        if re.search(r"\[" + reg + r"\b", no) or (nm in ("call", "jmp") and no == reg):
                            kind = "ptr"
                            break
                        if operands(no) and operands(no)[0] == reg:
                            break
            else:
                kind = "x"
            out.append((a, kind if direct else "idx-" + kind, write))
        else:
            for hxv in re.findall(r"^0x([0-9a-f]{6,8})$", o):
                a = int(hxv, 16)
                if 0x858000 <= a < 0xC9E000:
                    out.append((a, "addr", False))   # address taken: struct / array / string
                    if k == 1 and mn == "mov" and "ptr" in ops[0]:
                        pass
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--inc")
    ap.add_argument("--report")
    ap.add_argument("--check", action="store_true")
    args = ap.parse_args()
    with open(os.path.join(HERE, "zonescan.pkl"), "rb") as f:
        scan = pickle.load(f)
    starts = scan["starts"]
    startset = set(starts)

    bad = 0
    for a, s, name in ANCHORS:
        ok_start, ok_sub = a in startset, sub_of(a) == s
        if not (ok_start and ok_sub):
            bad += 1
            print(f"ANCHOR {name} {a:08X}: {'start' if ok_start else 'NOT a call target'}, range says {sub_of(a)}")
    print(f"anchors: {len(ANCHORS) - bad}/{len(ANCHORS)} ok")
    if args.check:
        return

    def func_of(a):
        i = bisect.bisect_right(starts, a) - 1
        return starts[i] if i >= 0 else 0

    # per address: subsystems that use it (counted per function) and the kinds seen
    users = collections.defaultdict(lambda: collections.defaultdict(set))
    kinds = collections.defaultdict(collections.Counter)
    writes = collections.Counter()
    for e in scan["insns"]:
        f = func_of(e[0])
        s = sub_of(e[0])
        for a, kind, w in classify(e):
            users[a][s].add(f)
            kinds[a][kind] += 1
            writes[a] += int(w)

    rows = []
    for a, subs in users.items():
        k = kinds[a]
        if k["ptr"] or k["idx-ptr"]:
            t = "ptr"
        elif k["f32"]:
            t = "f32"
        elif k["f64"]:
            t = "f64"
        elif k["i32"]:
            t = "i32"
        elif k["u16"] or k["i16"]:
            t = "u16"
        elif k["u8"]:
            t = "u8"
        elif any(x.startswith("idx-") for x in k):
            t = "array"
        else:
            t = "addr"
        # loading and replay code only runs at load / replay time: its uses do not decide anything
        # and a constant (read-only) that the main loop also reads (gravity...) is still fair game
        ignore = ("x-Loading", "x-Replay", "x-Core") if a < 0x8A4000 else ("x-Loading", "x-Replay")
        nfun = {s: len(fs) for s, fs in subs.items() if s not in ignore}
        if not nfun:
            nfun = {"x-Loading": 1}
        total = sum(nfun.values())
        excluded = sorted(s for s in nfun if s.startswith("x-"))
        best, n = max(nfun.items(), key=lambda kv: kv[1])
        if excluded:
            zone = excluded[0]
        elif best == "Unknown" or n < 0.6 * total:
            zone = "Misc"
        else:
            zone = best
        rows.append((a, zone, t, a < 0x8A4000, writes[a] == 0, total, nfun))
    rows.sort()

    # report
    by = collections.defaultdict(collections.Counter)
    for a, zone, t, ro, never_written, total, nfun in rows:
        by[zone][t] += 1
    types = ["f32", "f64", "i32", "u16", "u8", "ptr", "array", "addr"]
    lines = ["# Zones de mémoire (étape 1)", "",
             "Généré par `tools/zonemap.py` depuis le gta_sa.exe 1.0 US propre. Une variable appartient au "
             "sous-système dont le code l'utilise (60 % des fonctions qui la touchent au moins), sinon à Misc. "
             "Une variable touchée par du code exclu (`x-...`) est exclue ; le code de chargement et de replay ne "
             "compte pas (il ne tourne pas en jeu).", "",
             "Types : f32 / f64 = float, i32 / u16 / u8 = entiers, ptr = pointeur (jamais modifié), array = base "
             "de tableau, addr = adresse prise (structure, chaîne). Seuls f32, i32, u16 et u8 sont modifiables "
             "à l'étape 2 ; (ro) = constante en lecture seule.", "",
             "| Zone | " + " | ".join(types) + " | modifiables |", "|---|" + "---|" * (len(types) + 1)]
    mut = ("f32", "i32", "u16", "u8")
    for zone in sorted(by):
        c = by[zone]
        lines.append(f"| {zone} | " + " | ".join(str(c[t]) for t in types) + f" | {sum(c[t] for t in mut) if not zone.startswith('x-') else 0} |")
    cov = collections.Counter(sub_of(e[0]) for e in scan["insns"])
    lines += ["", "Références par sous-système de code : " + ", ".join(f"{s} {n}" for s, n in cov.most_common()), ""]
    lines += ["Exemples (les 8 floats les plus utilisés par zone) :", ""]
    for zone in sorted(by):
        if zone.startswith("x-"):
            continue
        top = sorted((r for r in rows if r[1] == zone and r[2] == "f32"), key=lambda r: -r[5])[:8]
        lines.append(f"- {zone} : " + ", ".join(f"{r[0]:06X}{' (ro)' if r[3] else ''}" for r in top))
    text = "\n".join(lines) + "\n"
    print(text)
    if args.report:
        with open(args.report, "w", encoding="utf-8") as f:
            f.write(text)

    if args.inc:
        zones = sorted({r[1] for r in rows if not r[1].startswith("x-")})
        with open(args.inc, "w", encoding="utf-8") as f:
            f.write("// Generated by tools/zonemap.py: globals of gta_sa.exe 1.0 US by zone and type. Do not edit.\n")
            f.write("// {address, zone, type, flags (1 = read-only section, 2 = never written by the game), functions using it}\n")
            for a, zone, t, ro, nw, total, nfun in rows:
                if zone.startswith("x-") or t not in mut:
                    continue
                f.write(f"{{0x{a:06X}, Z_{zone}, T_{t}, {int(ro) | (2 * int(nw))}, {min(total, 255)}}},\n")
        print("zones:", ", ".join(zones))


if __name__ == "__main__":
    main()
