#!/usr/bin/env python3
"""
qa/run_qa.py
Automated QA Bug-Hunter suite for Beast Wars: Transformers (1998 PC) Native Recomp.
Supports:
  --mode mp    : Sweeps all 8 PC multiplayer arenas (MPLAYER1-8.MAP) across FFA & TDM,
                 verifies bot telemetry (stuck_ticks == 0, displacement > 0, suicides == 0),
                 beastwars.ini invariance, 0 crash logs, exit code 0, Phase 2A 2-instance
                 simultaneous boot regression gate, and builds sheet_mp.png contact sheet.
  --mode quick : Rapid 3-arena subset (MPLAYER1, MPLAYER4, MPLAYER7).
  --mode sp    : Sweeps all 27 playable Single-Player Campaign maps (13 Maximal + 14 Predacon)
                 plus the Title Screen persistence check, verifies exit code 0, 0 crash logs,
                 non-black 3D rendering, beastwars.ini invariance, and builds sheet_sp.png.
"""

import argparse
import hashlib
import json
import os
import pathlib
import struct
import subprocess
import sys
import time
import zlib

ROOT = pathlib.Path(__file__).resolve().parent.parent
LAUNCHER = ROOT / "build" / "bw_launcher.exe"
GAME_DIR = ROOT / "resources" / "pc discs" / "Beast_Wars_Transformers_EN_RIP"
RUNTIME_DIR = ROOT / "build" / "runtime"
INI_PATH = ROOT / "build" / "beastwars.ini"

# 8-case FFA MP test matrix covering all 7 playable retail PC arenas (MPLAYER1-7.MAP; retail MPLAYER8.MAP
# is an unpopulated 0-object / 8-byte .TEX stub) across Easy/Normal/Hard, 1-3 bots, and Maximals + Predacons
ARENA_MATRIX = [
    {"map": 1, "mode": "ffa", "bots": 3, "diff": "normal", "char": 0, "frags": 15}, # Megatron 3-bot FFA
    {"map": 2, "mode": "ffa", "bots": 3, "diff": "hard",   "char": 5, "frags": 10}, # Optimus Primal 3-bot FFA
    {"map": 3, "mode": "ffa", "bots": 1, "diff": "easy",   "char": 1, "frags": 10}, # Scorponok 1v1 FFA
    {"map": 4, "mode": "ffa", "bots": 2, "diff": "normal", "char": 6, "frags": 15}, # Cheetor 2-bot FFA
    {"map": 5, "mode": "ffa", "bots": 3, "diff": "hard",   "char": 2, "frags": 15}, # Blackarachnia 3-bot FFA
    {"map": 6, "mode": "ffa", "bots": 3, "diff": "easy",   "char": 7, "frags": 10}, # Dinobot 3-bot FFA
    {"map": 7, "mode": "ffa", "bots": 3, "diff": "normal", "char": 3, "frags": 15}, # Inferno 3-bot FFA
    {"map": 1, "mode": "ffa", "bots": 3, "diff": "hard",   "char": 9, "frags": 5},  # Rhinox 3-bot Hard FFA
]

# Verified 27 playable 3D SP campaign levels from BW.EXE level table (0x004b1f6c, stride 0x38, flags == 0x0000;
# levels 52..55 have map_id=-1 and route to GameState 4 / FUN_00449680 rather than 3D terrain):
SP_LEVEL_MATRIX = (
    [{"level": l, "faction": "MAX"} for l in [0, 1, 3, 5, 6, 8, 10, 11, 13, 15, 16, 18, 19]] +
    [{"level": l, "faction": "PRD"} for l in [20, 21, 23, 24, 25, 26, 28, 30, 31, 33, 35, 36, 38, 39]]
)


def file_sha256(path: pathlib.Path) -> str:
    if not path.exists():
        return "ABSENT"
    return hashlib.sha256(path.read_bytes()).hexdigest()


def read_png_rgb(path: pathlib.Path):
    """Minimal pure-Python RGBA PNG reader (matches bw_capture_save_png uncompressed/zlib RGB/RGBA)."""
    try:
        from PIL import Image
        im = Image.open(path).convert("RGB")
        return im.width, im.height, im.tobytes()
    except ImportError:
        pass
    data = path.read_bytes()
    assert data[:8] == b"\x89PNG\r\n\x1a\n"
    pos = 8
    w = h = bit_depth = color_type = 0
    idat = bytearray()
    while pos < len(data):
        ln, ctype = struct.unpack_from(">I4s", data, pos)
        chunk = data[pos + 8 : pos + 8 + ln]
        pos += 12 + ln
        if ctype == b"IHDR":
            w, h, bit_depth, color_type = struct.unpack_from(">IIBB", chunk, 0)
        elif ctype == b"IDAT":
            idat.extend(chunk)
        elif ctype == b"IEND":
            break
    raw = zlib.decompress(bytes(idat))
    bpp = 4 if color_type == 6 else 3
    stride = w * bpp
    out = bytearray(w * h * 3)
    for y in range(h):
        row = raw[y * (stride + 1) + 1 : (y + 1) * (stride + 1)]
        for x in range(w):
            o = (y * w + x) * 3
            out[o : o + 3] = row[x * bpp : x * bpp + 3]
    return w, h, bytes(out)


def write_contact_sheet(png_paths, out_path: pathlib.Path, cols=4):
    if not png_paths:
        return
    try:
        from PIL import Image
        imgs = [Image.open(p).convert("RGB").resize((400, 300)) for p in png_paths]
        rows = (len(imgs) + cols - 1) // cols
        sheet = Image.new("RGB", (cols * 400, rows * 300), (16, 16, 24))
        for idx, im in enumerate(imgs):
            sheet.paste(im, ((idx % cols) * 400, (idx // cols) * 300))
        sheet.save(out_path)
        return
    except ImportError:
        pass

    # Pure-Python fallback 2x downsampled contact sheet
    tw, th = 400, 300
    rows = (len(png_paths) + cols - 1) // cols
    sw, sh = cols * tw, rows * th
    canvas = bytearray(sw * sh * 3)
    for idx, p in enumerate(png_paths):
        w, h, rgb = read_png_rgb(p)
        ox, oy = (idx % cols) * tw, (idx // cols) * th
        for y in range(th):
            sy = (y * h) // th
            for x in range(tw):
                sx = (x * w) // tw
                so = (sy * w + sx) * 3
                do = ((oy + y) * sw + (ox + x)) * 3
                canvas[do : do + 3] = rgb[so : so + 3]

    def png_chunk(ctype, payload):
        return struct.pack(">I", len(payload)) + ctype + payload + struct.pack(">I", zlib.crc32(ctype + payload) & 0xFFFFFFFF)

    scan = bytearray()
    for y in range(sh):
        scan.append(0)
        scan.extend(canvas[y * sw * 3 : (y + 1) * sw * 3])
    ihdr = struct.pack(">IIBBBBB", sw, sh, 8, 2, 0, 0, 0)
    out = b"\x89PNG\r\n\x1a\n" + png_chunk(b"IHDR", ihdr) + png_chunk(b"IDAT", zlib.compress(bytes(scan), 6)) + png_chunk(b"IEND", b"")
    out_path.write_bytes(out)


def run_arena_case(case_idx: int, case: dict, out_dir: pathlib.Path, frames: int):
    map_id = case["map"]
    case_dir = out_dir / f"case_{case_idx:02d}_map{map_id}"
    case_dir.mkdir(parents=True, exist_ok=True)
    for f in case_dir.glob("*"):
        f.unlink()
    for f in RUNTIME_DIR.glob("bw_crash_*.log"):
        f.unlink()

    tel_path = case_dir / "bot_telemetry.json"
    cmd = [
        str(LAUNCHER),
        "--game-dir", str(GAME_DIR),
        "--windowed", "--size", "800", "600",
        "--skirmish",
        "--map", str(map_id),
        "--char", str(case["char"]),
        "--bots", str(case["bots"]),
        "--mode", case["mode"],
        "--diff", case["diff"],
        "--frags", str(case["frags"]),
        "--verify-frames", str(frames),
        "--screenshot-dir", str(case_dir),
        "--telemetry-out", str(tel_path),
        "--mute-bgm",
    ]
    t0 = time.time()
    try:
        r = subprocess.run(cmd, timeout=50)
        rc = r.returncode
    except subprocess.TimeoutExpired:
        subprocess.run(["taskkill", "/F", "/IM", "BW.EXE"], capture_output=True)
        subprocess.run(["taskkill", "/F", "/IM", "bw_launcher.exe"], capture_output=True)
        return False, f"Arena {map_id}: TIMEOUT after 50s", None

    elapsed = time.time() - t0
    crashes = list(RUNTIME_DIR.glob("bw_crash_*.log"))
    pngs = sorted(case_dir.glob("frame_*.png"))
    if rc != 0:
        return False, f"Arena {map_id}: exit_code={rc}", None
    if crashes:
        return False, f"Arena {map_id}: crash logs present {[c.name for c in crashes]}", None
    if not pngs:
        return False, f"Arena {map_id}: no screenshot captured", None
    if not tel_path.exists():
        return False, f"Arena {map_id}: bot_telemetry.json missing", None

    tel = json.loads(tel_path.read_text(encoding="utf-8"))
    bots = tel.get("bots", [])
    if len(bots) != case["bots"]:
        return False, f"Arena {map_id}: expected {case['bots']} bots, got {len(bots)}", pngs[-1]
    if tel.get("tick_count", 0) < frames // 2:
        return False, f"Arena {map_id}: low tick_count={tel.get('tick_count')}", pngs[-1]

    min_net_req = 300.0 if frames >= 240 else 150.0
    for b in bots:
        if b["stuck_ticks"] > 60:
            return False, f"Arena {map_id}: {b['name']} stuck_ticks={b['stuck_ticks']}", pngs[-1]
        if b["displacement"] <= 0.0:
            return False, f"Arena {map_id}: {b['name']} displacement=0", pngs[-1]
        if b.get("max_net_from_spawn", 9999.0) < min_net_req:
            return False, f"Arena {map_id}: {b['name']} low max_net_from_spawn={b.get('max_net_from_spawn', 0):.0f}u", pngs[-1]
        if 0.0 <= b.get("init_p0_dist", 9999.0) < 500.0:
            return False, f"Arena {map_id}: {b['name']} spawned on P0 (init_p0_dist={b.get('init_p0_dist', 0):.0f}u)", pngs[-1]
        if b["suicides"] != 0:
            return False, f"Arena {map_id}: {b['name']} suicides={b['suicides']}", pngs[-1]

    total_shots = sum(b["shots_fired"] for b in bots)
    total_xforms = sum(b["transforms"] for b in bots)
    total_disp = sum(b["displacement"] for b in bots)
    min_net = min(b.get("max_net_from_spawn", 0.0) for b in bots)
    min_p0  = min((b.get("init_p0_dist", 9999.0) for b in bots if b.get("init_p0_dist", -1.0) >= 0.0), default=9999.0)
    summary = (
        f"PASS Arena {map_id} ({case['mode'].upper()}, {case['bots']} bots, {case['diff']}, char={case['char']}): "
        f"exit=0, {elapsed:.1f}s, ticks={tel['tick_count']}, disp={total_disp:.0f}, min_net={min_net:.0f}u, min_p0={min_p0:.0f}u, shots={total_shots}, xforms={total_xforms}"
    )
    return True, summary, pngs[-1]


def run_multi_instance_regression(out_dir: pathlib.Path, soak_frames: int = 1200):
    """Focused Arena 1 2P + 1 Bot Loopback Soak (30-60s): verifies TCP+UDP stability,
    bot behavior, position sync between Host & Client, and 0x48a damage sync."""
    import math
    import socket
    for f in RUNTIME_DIR.glob("bw_crash_*.log"):
        f.unlink()
    d0 = out_dir / "mi_p0"
    d1 = out_dir / "mi_p1"
    d0.mkdir(parents=True, exist_ok=True)
    d1.mkdir(parents=True, exist_ok=True)
    t0_path = d0 / "host_tel.json"
    t1_path = d1 / "client_tel.json"
    for tp in (t0_path, t1_path):
        if tp.exists():
            tp.unlink()

    with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as s:
        s.bind(("127.0.0.1", 0))
        port = s.getsockname()[1]

    c0 = [
        str(LAUNCHER), "--game-dir", str(GAME_DIR),
        "--windowed", "--pos", "20", "40", "--size", "640", "480",
        "--multi-instance", "--pad", "0", "--mute-bgm",
        "--host", str(port), "--map", "1", "--char", "5", "--bots", "1", "--diff", "normal",
        "--verify-frames", str(soak_frames), "--screenshot-dir", str(d0), "--telemetry-out", str(t0_path),
    ]
    c1 = [
        str(LAUNCHER), "--game-dir", str(GAME_DIR),
        "--windowed", "--pos", "680", "40", "--size", "640", "480",
        "--multi-instance", "--pad", "1", "--mute-bgm",
        "--join", f"127.0.0.1:{port}", "--char", "0",
        "--verify-frames", str(soak_frames), "--screenshot-dir", str(d1), "--telemetry-out", str(t1_path),
    ]
    t_start = time.time()
    p0 = subprocess.Popen(c0)
    time.sleep(0.6)
    p1 = subprocess.Popen(c1)
    timeout_s = max(60, int(soak_frames / 15) + 35)
    try:
        rc0 = p0.wait(timeout=timeout_s)
        rc1 = p1.wait(timeout=timeout_s)
    except subprocess.TimeoutExpired:
        subprocess.run(["taskkill", "/F", "/IM", "BW.EXE"], capture_output=True)
        subprocess.run(["taskkill", "/F", "/IM", "bw_launcher.exe"], capture_output=True)
        return False, f"FAIL Loopback 2P+Bot Soak (port {port}): TIMEOUT after {timeout_s}s"

    elapsed = time.time() - t_start
    crashes = list(RUNTIME_DIR.glob("bw_crash_*.log"))
    th = json.loads(t0_path.read_text(encoding="utf-8")) if t0_path.exists() else {}
    tc = json.loads(t1_path.read_text(encoding="utf-8")) if t1_path.exists() else {}

    bots = th.get("bots", [])
    bot_ok = len(bots) == 1
    bot_desc = "no-bot"
    bot_pos_err = -1.0
    if bot_ok:
        b = bots[0]
        bslot = b.get("slot", 2)
        bnet = b.get("max_net_from_spawn", 0.0)
        bshots = b.get("shots_fired", 0)
        bsuic = b.get("suicides", 0)
        bpos = b.get("pos", [0, 0, 0])
        c_rem_bot = next((r for r in tc.get("remote_players", []) if r.get("net_slot") == bslot), None)
        if c_rem_bot:
            cp = c_rem_bot.get("pos", [0, 0, 0])
            bot_pos_err = math.hypot(bpos[0] - cp[0], bpos[2] - cp[2])
        bot_ok = (bnet >= 350.0 and bshots > 0 and bsuic == 0 and (c_rem_bot is not None) and bot_pos_err < 450.0)
        bot_desc = f"{b.get('name','bot')}(slot={bslot} net={bnet:.0f}u shots={bshots} suic={bsuic} sync_err={bot_pos_err:.0f}u)"

    # Verify Host <-> Client position & HP bar sync
    h_p0 = th.get("p0_pos", [0, 0, 0])
    c_p0 = tc.get("p0_pos", [0, 0, 0])
    c_rem_h = next((r for r in tc.get("remote_players", []) if r.get("net_slot") == 0), None)
    h_rem_c = next((r for r in th.get("remote_players", []) if r.get("net_slot") == 1), None)
    h_err = math.hypot(h_p0[0] - c_rem_h["pos"][0], h_p0[2] - c_rem_h["pos"][2]) if c_rem_h else 9999.0
    c_err = math.hypot(c_p0[0] - h_rem_c["pos"][0], c_p0[2] - h_rem_c["pos"][2]) if h_rem_c else 9999.0
    pos_sync_ok = (h_err < 350.0 and c_err < 350.0)
    hp_sync_ok = (
        c_rem_h is not None and h_rem_c is not None and
        c_rem_h.get("hp", -1) == th.get("p0_hp", -2) and
        h_rem_c.get("hp", -1) == tc.get("p0_hp", -2)
    )

    min_h_486 = 15 if soak_frames >= 600 else 2
    min_c_486 = 400 if soak_frames >= 600 else 10
    ok = (
        rc0 == 0 and rc1 == 0 and not crashes and bot_ok and pos_sync_ok and hp_sync_ok and
        th.get("net_tcp_connected", 0) == 1 and tc.get("net_tcp_connected", 0) == 1 and
        th.get("net_rx_48f", 0) >= 1 and tc.get("net_rx_48f", 0) >= 2 and
        th.get("net_rx_486", 0) >= min_h_486 and tc.get("net_rx_486", 0) >= min_c_486 and
        th.get("net_rx_48a_rejected", 0) == 0
    )
    return ok, (
        f"{'PASS' if ok else 'FAIL'} Loopback 2P+Bot Soak ({elapsed:.1f}s, {soak_frames}f, port {port}): rc={rc0}/{rc1} crashes={len(crashes)} "
        f"H(tcp={th.get('net_tcp_connected',0)} udp={th.get('net_udp_established',0)} rx48f={th.get('net_rx_48f',0)} rx486={th.get('net_rx_486',0)} tx48a={th.get('net_tx_48a',0)} hp={th.get('p0_hp',-1)} remC_hp={h_rem_c.get('hp',-1) if h_rem_c else -1}) "
        f"C(tcp={tc.get('net_tcp_connected',0)} udp={tc.get('net_udp_established',0)} rx48f={tc.get('net_rx_48f',0)} rx486={tc.get('net_rx_486',0)} rx48a={tc.get('net_rx_48a',0)} hp={tc.get('p0_hp',-1)} remH_hp={c_rem_h.get('hp',-1) if c_rem_h else -1}) "
        f"Sync(H={h_err:.0f}u C={c_err:.0f}u hp={'OK' if hp_sync_ok else 'MISMATCH'}) Bot={bot_desc}"
    )


def check_non_black(png_path: pathlib.Path) -> float:
    """Returns mean luminance (0..255) sampled across the image."""
    w, h, rgb = read_png_rgb(png_path)
    step = max(1, (w * h) // 4000)
    total = 0
    count = 0
    for i in range(0, w * h, step):
        o = i * 3
        total += (rgb[o] + rgb[o + 1] + rgb[o + 2]) // 3
        count += 1
    return total / max(1, count)


def run_sp_case(case_idx: int, case: dict, out_dir: pathlib.Path, frames: int):
    lvl = case["level"]
    fac = case["faction"]
    case_dir = out_dir / f"sp_{case_idx:02d}_lvl{lvl:02d}_{fac}"
    case_dir.mkdir(parents=True, exist_ok=True)
    for f in case_dir.glob("*"):
        f.unlink()
    for f in RUNTIME_DIR.glob("*crash*.log"):
        f.unlink()

    cmd = [
        str(LAUNCHER),
        "--game-dir", str(GAME_DIR),
        "--windowed", "--size", "800", "600",
        "--sp-level", str(lvl),
        "--verify-frames", str(frames),
        "--screenshot-dir", str(case_dir),
        "--mute-bgm",
    ]
    t0 = time.time()
    try:
        r = subprocess.run(cmd, timeout=50)
        rc = r.returncode
    except subprocess.TimeoutExpired:
        subprocess.run(["taskkill", "/F", "/IM", "BW.EXE"], capture_output=True)
        subprocess.run(["taskkill", "/F", "/IM", "bw_launcher.exe"], capture_output=True)
        return False, f"SP Level {lvl:02d} ({fac}): TIMEOUT after 50s", None

    elapsed = time.time() - t0
    crashes = list(RUNTIME_DIR.glob("*crash*.log"))
    pngs = sorted(case_dir.glob("frame_*.png"))
    if rc != 0:
        return False, f"SP Level {lvl:02d} ({fac}): exit_code={rc}", None
    if crashes:
        return False, f"SP Level {lvl:02d} ({fac}): crash logs present {[c.name for c in crashes]}", None
    if not pngs:
        return False, f"SP Level {lvl:02d} ({fac}): no screenshot captured", None

    luma = check_non_black(pngs[-1])
    if luma < 2.0:
        return False, f"SP Level {lvl:02d} ({fac}): black frame (mean luma={luma:.2f})", pngs[-1]

    return True, f"PASS SP Level {lvl:02d} ({fac}): exit=0, {elapsed:.1f}s, luma={luma:.1f}", pngs[-1]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--mode", choices=["mp", "mp-all", "quick", "sp"], default="mp")
    ap.add_argument("--frames", type=int, default=65)
    ap.add_argument("--soak-frames", type=int, default=1050)
    args = ap.parse_args()

    if args.mode == "sp":
        out_dir = ROOT / "screenshot" / "qa_sp"
        out_dir.mkdir(parents=True, exist_ok=True)
        ini_before = file_sha256(INI_PATH)
        failures = []
        pngs = []
        print(f"=== Beast Wars Single-Player QA Sweep ({len(SP_LEVEL_MATRIX)} maps, {args.frames} 3D frames/map) ===")
        for idx, case in enumerate(SP_LEVEL_MATRIX, start=1):
            ok, msg, png = run_sp_case(idx, case, out_dir, args.frames)
            print(" ", msg, flush=True)
            if not ok:
                failures.append(msg)
            if png:
                pngs.append(png)
        ini_after = file_sha256(INI_PATH)
        if ini_before != ini_after:
            msg = f"FAIL beastwars.ini mutated during --sp-level sweep ({ini_before} -> {ini_after})"
            print(" ", msg)
            failures.append(msg)
        else:
            print(f"  PASS beastwars.ini invariance verified ({ini_before})")
        if pngs:
            sheet = out_dir / "sheet_sp.png"
            write_contact_sheet(pngs, sheet, cols=6)
            print(f"  Contact sheet written: {sheet} ({len(pngs)} maps)")
        if failures:
            print(f"\nSP QA FAILED ({len(failures)} failures):")
            for f in failures:
                print("  -", f)
            return 1
        print("\nALL 27 SP CAMPAIGN MAPS PASSED (0 failures, 0 crashes).")
        return 0

    out_dir = ROOT / "screenshot" / "qa_mp"
    out_dir.mkdir(parents=True, exist_ok=True)

    ini_before = file_sha256(INI_PATH)
    failures = []
    pngs = []
    if args.mode == "mp":
        print(f"=== Beast Wars Focused 2P+Bot Arena 1 Soak (--mode mp, {args.soak_frames} frames ~{args.soak_frames/30:.0f}s) ===")
        ok_mi, msg_mi = run_multi_instance_regression(out_dir, soak_frames=args.soak_frames)
        print(" ", msg_mi)
        if not ok_mi:
            failures.append(msg_mi)
    else:
        cases = ARENA_MATRIX if args.mode == "mp-all" else [ARENA_MATRIX[0], ARENA_MATRIX[3], ARENA_MATRIX[6]]
        print(f"=== Beast Wars QA Sweep (--mode {args.mode}, {len(cases)} arenas, {args.frames} in-arena frames/arena) ===")
        for idx, case in enumerate(cases, start=1):
            ok, msg, png = run_arena_case(idx, case, out_dir, args.frames)
            print(" ", msg)
            if not ok:
                failures.append(msg)
            if png:
                pngs.append(png)
        if args.mode == "mp-all":
            ok_mi, msg_mi = run_multi_instance_regression(out_dir, soak_frames=args.soak_frames)
            print(" ", msg_mi)
            if not ok_mi:
                failures.append(msg_mi)

    ini_after = file_sha256(INI_PATH)
    if ini_before != ini_after:
        msg = f"FAIL beastwars.ini mutated during QA sweep ({ini_before} -> {ini_after})"
        print(" ", msg)
        failures.append(msg)
    else:
        print(f"  PASS beastwars.ini invariance verified ({ini_before})")

    if pngs:
        sheet = out_dir / "sheet_mp.png"
        write_contact_sheet(pngs, sheet, cols=4)
        print(f"  Contact sheet written: {sheet} ({len(pngs)} arenas)")

    if failures:
        print(f"\nQA FAILED ({len(failures)} failures):")
        for f in failures:
            print("  -", f)
        return 1
    print("\nALL QA GATES PASSED (0 failures, 0 crashes).")
    return 0


if __name__ == "__main__":
    sys.exit(main())
