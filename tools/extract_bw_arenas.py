#!/usr/bin/env python3
"""
tools/extract_bw_arenas.py
Read-only extractor for Beast Wars: Transformers (1998 PC) multiplayer arenas
(MAPS\\MPLAYER1.MAP .. MAPS\\MPLAYER8.MAP inside PACKED\\MP1_MAP.WAD .. MP8_MAP.WAD).

Reads BW.EXE's embedded MWI (Raw 0xC772C) and BEASTRES.MWD, decompresses PP20
WADs using the Millennium MRPPDecrunchBuffer algorithm, parses BMW0 map chunks
(INFO, FDAT, FATT, ZONE, OBJS, COLP), and emits derived geometric navigation
tables into src/bots/bw_arena_data.h (zero copyrighted assets).
"""

import os
import struct
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
BW_EXE = ROOT / "resources" / "pc discs" / "Beast_Wars_Transformers_EN_RIP" / "BW.EXE"
BEASTRES_MWD = ROOT / "resources" / "pc discs" / "Beast_Wars_Transformers_EN_RIP" / "BEASTRES.MWD"
OUT_HEADER = ROOT / "src" / "bots" / "bw_arena_data.h"

MWI_RAW_OFFSET = 0xC772C
SECTOR_SIZE = 2048

# Bit-reversal table for PowerPacker (PP20) MRPP_rev_table
REV_TABLE = [int(f"{b:08b}"[::-1], 2) for b in range(256)]


def pp20_decompress(src: bytes) -> bytes:
    """Exact Python port of Millennium MRPPDecrunchBuffer (MR_C_PAK.C)."""
    if len(src) < 12 or src[:4] != b"PP20":
        return src

    offset_sizes = [src[4], src[5], src[6], src[7]]
    src_pos = len(src) - 4
    unpacked_len = (src[src_pos] << 16) | (src[src_pos + 1] << 8) | src[src_pos + 2]
    skip_bits = src[src_pos + 3]

    dest = bytearray(unpacked_len)
    dest_pos = unpacked_len
    counter = 0
    shift_in = 0

    def get_bits(num: int) -> int:
        nonlocal src_pos, counter, shift_in
        result = 0
        while num > 0:
            if num < counter:
                counter -= num
                result = (result << num) | (shift_in >> (32 - num))
                shift_in = (shift_in << num) & 0xFFFFFFFF
                num = 0
            else:
                if counter > 0:
                    result = (result << counter) | (shift_in >> (32 - counter))
                    num -= counter
                counter = 32
                b0 = REV_TABLE[src[src_pos - 1]]
                b1 = REV_TABLE[src[src_pos - 2]]
                b2 = REV_TABLE[src[src_pos - 3]]
                b3 = REV_TABLE[src[src_pos - 4]]
                src_pos -= 4
                shift_in = (b0 << 24) | (b1 << 16) | (b2 << 8) | b3
        return result

    if skip_bits:
        get_bits(skip_bits)

    while dest_pos > 0:
        if get_bits(1) == 0:
            lit_len = 0
            while True:
                to_add = get_bits(2)
                lit_len += to_add
                if to_add != 3:
                    break
            for _ in range(lit_len + 1):
                dest_pos -= 1
                dest[dest_pos] = get_bits(8)
            if dest_pos <= 0:
                break

        idx = get_bits(2)
        n_bits = offset_sizes[idx]
        copy_len = idx + 1
        if copy_len == 4:
            if get_bits(1) == 0:
                offset = get_bits(7)
            else:
                offset = get_bits(n_bits)
            while True:
                to_add = get_bits(3)
                copy_len += to_add
                if to_add != 7:
                    break
        else:
            offset = get_bits(n_bits)

        for _ in range(copy_len + 1):
            dest[dest_pos - 1] = dest[dest_pos + offset]
            dest_pos -= 1

    return bytes(dest)


def parse_mwi(exe_data: bytes):
    entries = []
    for i in range(1500):
        off = MWI_RAW_OFFSET + i * 32
        name_rel, flags, type_id, sector, pad0, pad1, pack_sz, unp_sz = struct.unpack_from("<8I", exe_data, off)
        if name_rel == 0 or name_rel > 0x20000:
            break
        s_off = MWI_RAW_OFFSET + name_rel
        end = exe_data.find(b"\x00", s_off)
        name = exe_data[s_off:end].decode("ascii", errors="replace")
        entries.append({
            "idx": i,
            "name": name,
            "flags": flags,
            "type_id": type_id,
            "sector": sector,
            "pack_sz": pack_sz,
            "unp_sz": unp_sz,
        })
    return entries


def parse_bmw0(map_bytes: bytes):
    """Parse BMW0 chunked map file per FrogLord BeastWarsMapFile.java."""
    pos = 0
    n = len(map_bytes)
    info = {"grid_x": 64, "grid_z": 64, "height_scale": 4}
    heights = None
    tiles = None
    zones = []
    objects = []
    collprims_count = 0

    while pos + 8 <= n:
        sig = map_bytes[pos : pos + 4]
        size = struct.unpack_from("<I", map_bytes, pos + 4)[0]
        pos += 8
        chunk = map_bytes[pos : pos + size]
        next_pos = (pos + size + 3) & ~3

        if sig == b"INFO" and len(chunk) >= 12:
            gx, gz, hscale, unk1, unk2 = struct.unpack_from("<hhhIh", chunk, 0)
            info = {"grid_x": gx, "grid_z": gz, "height_scale": hscale}
        elif sig == b"FDAT":
            gx, gz = info["grid_x"], info["grid_z"]
            if len(chunk) >= gx * gz:
                heights = [list(chunk[z * gx : (z + 1) * gx]) for z in range(gz)]
        elif sig == b"FATT":
            gx, gz = info["grid_x"], info["grid_z"]
            if len(chunk) >= gx * gz:
                tiles = [list(chunk[z * gx : (z + 1) * gx]) for z in range(gz)]
        elif sig == b"ZONE" and len(chunk) >= 2:
            zcount = struct.unpack_from("<H", chunk, 0)[0]
            for zi in range(zcount):
                if 2 + zi * 2 + 2 > len(chunk):
                    break
                zoff = struct.unpack_from("<H", chunk, 2 + zi * 2)[0]
                if zoff + 14 <= len(chunk):
                    rcount, u1, u2, u3, u4 = struct.unpack_from("<5H", chunk, zoff)
                    minx, minz, maxx, maxz = struct.unpack_from("<4b", chunk, zoff + 10)
                    zones.append({
                        "rcount": rcount,
                        "flags": (u1, u2, u3, u4),
                        "min_x": minx + (info["grid_x"] >> 1),
                        "min_z": minz + (info["grid_z"] >> 1),
                        "max_x": maxx + (info["grid_x"] >> 1),
                        "max_z": maxz + (info["grid_z"] >> 1),
                    })
        elif sig == b"OBJS":
            ocount = len(chunk) // 48
            for oi in range(ocount):
                ooff = oi * 48
                px, py, pz = struct.unpack_from("<iii", chunk, ooff + 0x14)
                form_id, linked_zone = struct.unpack_from("<hh", chunk, ooff + 0x20)
                death_drop, energon_lvl = struct.unpack_from("<BB", chunk, ooff + 0x24)
                f26, type_flags = struct.unpack_from("<HH", chunk, ooff + 0x26)
                f2a, f2b = struct.unpack_from("<BB", chunk, ooff + 0x2A)
                u2c, u2e = struct.unpack_from("<HH", chunk, ooff + 0x2C)
                if ((type_flags >> 8) & 0xC0) != 0x80:
                    px -= (info["grid_x"] << 8) >> 1
                    pz -= (info["grid_z"] << 8) >> 1
                objects.append({
                    "x": px, "y": py, "z": pz,
                    "form_id": form_id,
                    "type_flags": type_flags,
                    "f26": f26,
                    "f2a": f2a,
                    "u2e": u2e,
                })
        elif sig == b"COLP" and len(chunk) >= 4:
            collprims_count = struct.unpack_from("<I", chunk, 0)[0]

        pos = next_pos

    return {
        "info": info,
        "heights": heights,
        "tiles": tiles,
        "zones": zones,
        "objects": objects,
        "collprims_count": collprims_count,
    }


def grid_to_world(gx: int, gz: int, grid_x: int, grid_z: int, h: int, hscale: int):
    """Convert map grid cell to BW.EXE centered world coordinates (verified in FUN_00463520 & GetGroundHeight 0x0047d760)."""
    wx = int((gx - (grid_x >> 1)) * 256)
    wz = int((gz - (grid_z >> 1)) * 256)
    wy = int(-(h << (hscale & 31)))
    return wx, wy, wz


def derive_arena_nav(arena_idx: int, parsed: dict):
    info = parsed["info"]
    gx_len = max(1, min(128, info["grid_x"]))
    gz_len = max(1, min(128, info["grid_z"]))
    hscale = info["height_scale"]
    heights = parsed["heights"] or [[0] * gx_len for _ in range(gz_len)]
    tiles = parsed["tiles"] or [[0] * gx_len for _ in range(gz_len)]
    zones = parsed["zones"]
    objects = parsed["objects"]

    # Determine walkable cells: not untextured void (0xFF), not outer 1-cell border
    walkable = [[False] * gx_len for _ in range(gz_len)]
    hazard = [[False] * gx_len for _ in range(gz_len)]

    all_h = [heights[z][x] for z in range(gz_len) for x in range(gx_len)]
    max_h = max(all_h) if all_h else 0
    min_h = min(all_h) if all_h else 0

    # Extract retail spawn pads FIRST so we know whether h == 0 is playable floor (e.g. MPLAYER5, MPLAYER6)
    spawns = []
    spawn_cells = []
    for obj in objects:
        if (obj["type_flags"] & 0x4000) and obj["f26"] == 1 and obj["f2a"] < 4:
            spawns.append((obj["x"], obj["y"], obj["z"]))
            sgx = max(1, min(gx_len - 2, int(round(obj["x"] / 256.0)) + (gx_len >> 1)))
            sgz = max(1, min(gz_len - 2, int(round(obj["z"] / 256.0)) + (gz_len >> 1)))
            spawn_cells.append((sgx, sgz))

    spawn_uses_h0 = any(heights[sz][sx] == 0 for sx, sz in spawn_cells)
    h0_nonvoid = sum(
        1 for z in range(1, gz_len - 1) for x in range(1, gx_len - 1)
        if tiles[z][x] != 0xFF and heights[z][x] == 0
    )
    # Only treat h==0 as a hazard basin when no retail spawn stands on h==0 and h==0 is a real pit
    treat_h0_as_hazard = (not spawn_uses_h0) and (max_h > 4) and (h0_nonvoid > 0)

    # Max climbable height step per grid cell matching bot_nav.c (420u world climb limit)
    max_climb_dh = max(1, 420 >> (hscale & 31))

    for z in range(1, gz_len - 1):
        for x in range(1, gx_len - 1):
            t = tiles[z][x]
            h = heights[z][x]
            if t == 0xFF:
                hazard[z][x] = True
                continue
            if treat_h0_as_hazard and h == 0:
                hazard[z][x] = True
                continue
            walkable[z][x] = True

    # Exclude sheer outer-wall crests (within 1 cell of map rim and much higher than interior)
    # Compute exact playable connected component via 8-neighbor BFS from retail spawn pads
    # (allow climbing up <= max_climb_dh, dropping down freely, matching bot_nav.c).
    reachable = set()
    if spawn_cells:
        from collections import deque
        q = deque()
        for sx, sz in spawn_cells:
            if walkable[sz][sx] and not hazard[sz][sx]:
                if (sx, sz) not in reachable:
                    reachable.add((sx, sz))
                    q.append((sx, sz))
        while q:
            cx, cz = q.popleft()
            ch = heights[cz][cx]
            for dx, dz in ((1, 0), (-1, 0), (0, 1), (0, -1), (1, 1), (1, -1), (-1, 1), (-1, -1)):
                nx, nz = cx + dx, cz + dz
                if 1 <= nx < gx_len - 1 and 1 <= nz < gz_len - 1:
                    if (nx, nz) not in reachable and walkable[nz][nx] and not hazard[nz][nx]:
                        if (heights[nz][nx] - ch) <= max_climb_dh:
                            reachable.add((nx, nz))
                            q.append((nx, nz))

    # Filter interior walkable cells strictly to the spawn-reachable component (excluding rim walls)
    wall_cap = (max_h - 4) if (max_h > min_h + 16) else (max_h + 1)
    if reachable:
        walk_cells = sorted(
            c for c in reachable
            if (2 <= c[0] < gx_len - 2 and 2 <= c[1] < gz_len - 2 and heights[c[1]][c[0]] < wall_cap)
            or c in spawn_cells
        )
        if len(walk_cells) < 16:
            walk_cells = sorted(reachable)
    else:
        walk_cells = [
            (x, z)
            for z in range(2, gz_len - 2)
            for x in range(2, gx_len - 2)
            if walkable[z][x] and not hazard[z][x] and heights[z][x] < wall_cap
        ]
    if len(walk_cells) < 16:
        walk_cells = [(x, z) for z in range(2, gz_len - 2) for x in range(2, gx_len - 2) if walkable[z][x]]
    if len(walk_cells) < 16:
        walk_cells = [(x, z) for z in range(2, gz_len - 2) for x in range(2, gx_len - 2)]
    walk_set = set(walk_cells) | reachable

    # For Bonus SP Arenas (arena_idx >= 7), SP maps are huge 128x128 worlds divided by locked SP sector gates.
    # Restrict the MP arena to a single open ~3,000u-radius BFS-reachable bowl around spawns[0] so all 4
    # players (1 Human + 3 Bots) fight in the same open area with zero locked gates between them!
    if arena_idx >= 7 and walk_cells:
        if spawns:
            ax = int(round(spawns[0][0] / 256.0)) + (gx_len >> 1)
            az = int(round(spawns[0][2] / 256.0)) + (gz_len >> 1)
        else:
            ax, az = walk_cells[len(walk_cells) // 2]
        anchor = min(walk_cells, key=lambda c: (c[0] - ax) ** 2 + (c[1] - az) ** 2)
        pocket = [c for c in walk_cells if (c[0] - anchor[0]) ** 2 + (c[1] - anchor[1]) ** 2 <= 11 * 11]
        if len(pocket) >= 24:
            walk_cells = sorted(pocket)
            walk_set = set(walk_cells)
            # Pick 4 well-separated spawns inside the same open bowl (~1,100u - 2,200u apart)
            spawns = [grid_to_world(anchor[0], anchor[1], gx_len, gz_len, heights[anchor[1]][anchor[0]], hscale)]
            chosen_grid = [anchor]
            for _ in range(3):
                best = max(
                    walk_cells,
                    key=lambda c: min((c[0] - g[0]) ** 2 + (c[1] - g[1]) ** 2 for g in chosen_grid)
                )
                chosen_grid.append(best)
                spawns.append(grid_to_world(best[0], best[1], gx_len, gz_len, heights[best[1]][best[0]], hscale))

    # Fall back to 4 well-separated walkable quadrant centers if fewer than 4 spawns found
    quad_targets = [
        (gx_len // 4, gz_len // 4),
        (3 * gx_len // 4, gz_len // 4),
        (gx_len // 4, 3 * gz_len // 4),
        (3 * gx_len // 4, 3 * gz_len // 4),
    ]
    for qx, qz in quad_targets:
        if len(spawns) >= 4:
            break
        best = min(walk_cells, key=lambda c: (c[0] - qx) ** 2 + (c[1] - qz) ** 2)
        spawns.append(grid_to_world(best[0], best[1], gx_len, gz_len, heights[best[1]][best[0]], hscale))
    spawns = spawns[:4]

    # Sample up to 16 well-distributed walkable patrol waypoints across the active walk_cells bbox
    w_min_gx = min(c[0] for c in walk_cells)
    w_max_gx = max(c[0] for c in walk_cells)
    w_min_gz = min(c[1] for c in walk_cells)
    w_max_gz = max(c[1] for c in walk_cells)
    waypoints = []
    for rz in range(4):
        for rx in range(4):
            tx = int(w_min_gx + (rx + 0.5) * max(1, (w_max_gx - w_min_gx)) / 4.0)
            tz = int(w_min_gz + (rz + 0.5) * max(1, (w_max_gz - w_min_gz)) / 4.0)
            best = min(walk_cells, key=lambda c: (c[0] - tx) ** 2 + (c[1] - tz) ** 2)
            wx, wy, wz = grid_to_world(best[0], best[1], gx_len, gz_len, heights[best[1]][best[0]], hscale)
            waypoints.append((wx, wy, wz))

    # Derive 6 tactical pickup pad locations (inside pocket for Bonus Arenas)
    pickups = []
    if arena_idx < 7:
        for obj in objects:
            if not ((obj["type_flags"] & 0x4000) and obj["f26"] == 1):
                if abs(obj["x"]) < 32000 and abs(obj["z"]) < 32000:
                    pickups.append((obj["x"], obj["y"], obj["z"]))
            if len(pickups) >= 6:
                break
    pickup_indices = [0, 3, 5, 10, 12, 15]
    for pi in pickup_indices:
        if len(pickups) >= 6:
            break
        pickups.append(waypoints[pi])
    pickups = pickups[:6]

    # Compute safe world bounds from walk_cells, clamped inside BW.EXE's DAT_0050a294..0050a29a
    bw_min_wx = (-(gx_len >> 1) + 1) * 256
    bw_max_wx = (-(gx_len >> 1) + gx_len - 2) * 256
    bw_min_wz = (-(gz_len >> 1) + 1) * 256
    bw_max_wz = (-(gz_len >> 1) + gz_len - 2) * 256
    xs = [grid_to_world(c[0], c[1], gx_len, gz_len, 0, hscale)[0] for c in walk_cells]
    zs = [grid_to_world(c[0], c[1], gx_len, gz_len, 0, hscale)[2] for c in walk_cells]
    min_wx = max(bw_min_wx, min(xs))
    max_wx = min(bw_max_wx, max(xs))
    min_wz = max(bw_min_wz, min(zs))
    max_wz = min(bw_max_wz, max(zs))

    # Hazard floor Y threshold: only flag has_hazard if arena actually has h==0 hazard pits (not void edges)
    hazard_pit_count = sum(
        1 for z in range(2, gz_len - 2) for x in range(2, gx_len - 2)
        if hazard[z][x] and tiles[z][x] != 0xFF
    )
    walk_hs = sorted(heights[c[1]][c[0]] for c in walk_cells)
    min_walk_h = walk_hs[0] if walk_hs else min_h
    median_walk_h = walk_hs[len(walk_hs) // 2] if walk_hs else min_h
    safe_y = int(-(min_walk_h << (hscale & 31)))

    # Build guaranteed single-connected-component tactical nav-graph (up to 48 nodes, 6 edges/node)
    def segment_walkable(ax, az, bx, bz):
        steps = max(abs(bx - ax), abs(bz - az), 1)
        prev_h = heights[az][ax]
        for st in range(1, steps + 1):
            cx = int(round(ax + (bx - ax) * (st / steps)))
            cz = int(round(az + (bz - az) * (st / steps)))
            if cx <= 0 or cx >= gx_len - 1 or cz <= 0 or cz >= gz_len - 1:
                return False
            if hazard[cz][cx] or not walkable[cz][cx]:
                return False
            ch = heights[cz][cx]
            if abs(ch - prev_h) > max_climb_dh:
                return False
            prev_h = ch
        return True

    node_cells = []
    def add_node_cell(cx, cz, min_sep=2):
        if len(node_cells) >= 48:
            return
        for ex, ez in node_cells:
            if abs(ex - cx) < min_sep and abs(ez - cz) < min_sep:
                return
        node_cells.append((cx, cz))

    # 1. Seed with nearest walkable cell for every retail spawn pad FIRST
    for sx, sy, sz in spawns:
        sgx = int(round(sx / 256.0)) + (gx_len >> 1)
        sgz = int(round(sz / 256.0)) + (gz_len >> 1)
        best = min(walk_cells, key=lambda c: (c[0] - sgx) ** 2 + (c[1] - sgz) ** 2)
        add_node_cell(best[0], best[1], min_sep=2)

    # 2. Seed with nearest walkable cell for every pickup pad
    for px, py, pz in pickups:
        pgx = int(round(px / 256.0)) + (gx_len >> 1)
        pgz = int(round(pz / 256.0)) + (gz_len >> 1)
        best = min(walk_cells, key=lambda c: (c[0] - pgx) ** 2 + (c[1] - pgz) ** 2)
        add_node_cell(best[0], best[1], min_sep=2)

    # 3. Seed with 6x6 stratified walkable grid across the playable bounding box (leave room for bridges)
    min_gx = min(c[0] for c in walk_cells)
    max_gx = max(c[0] for c in walk_cells)
    min_gz = min(c[1] for c in walk_cells)
    max_gz = max(c[1] for c in walk_cells)
    for rz in range(6):
        for rx in range(6):
            if len(node_cells) >= 40:
                break
            tx = min_gx + int((rx + 0.5) * max(1, max_gx - min_gx) / 6.0)
            tz = min_gz + int((rz + 0.5) * max(1, max_gz - min_gz) / 6.0)
            best = min(walk_cells, key=lambda c: (c[0] - tx) ** 2 + (c[1] - tz) ** 2)
            add_node_cell(best[0], best[1], min_sep=2)

    def make_nav_node(cx, cz):
        h = heights[cz][cx]
        wx, wy, wz = grid_to_world(cx, cz, gx_len, gz_len, h, hscale)
        flags = 0
        if h >= median_walk_h + 6:
            flags |= 0x01  # BW_NAV_HIGH_GROUND
        has_cover = False
        for dz in range(-2, 3):
            for dx in range(-2, 3):
                nx, nz = cx + dx, cz + dz
                if 0 <= nx < gx_len and 0 <= nz < gz_len:
                    if heights[nz][nx] - h >= 12:
                        has_cover = True
                        break
            if has_cover:
                break
        if has_cover:
            flags |= 0x02  # BW_NAV_COVER
        for px, py, pz in pickups:
            if (px - wx) ** 2 + (pz - wz) ** 2 <= 420 ** 2:
                flags |= 0x04  # BW_NAV_PICKUP
                break
        dh_local = max(
            abs(h - heights[cz][max(0, cx - 1)]),
            abs(h - heights[cz][min(gx_len - 1, cx + 1)]),
            abs(h - heights[max(0, cz - 1)][cx]),
            abs(h - heights[min(gz_len - 1, cz + 1)][cx]),
        )
        if 2 <= dh_local <= 10:
            flags |= 0x08  # BW_NAV_RAMP
        return {"gx": cx, "gz": cz, "x": wx, "y": wy, "z": wz, "flags": flags, "neighbors": []}

    nav_nodes = [make_nav_node(cx, cz) for cx, cz in node_cells]

    def rebuild_edges():
        max_edge = max(14, gx_len // 2)
        for i, ni in enumerate(nav_nodes):
            cands = []
            for j, nj in enumerate(nav_nodes):
                if i == j:
                    continue
                d2 = (ni["gx"] - nj["gx"]) ** 2 + (ni["gz"] - nj["gz"]) ** 2
                if d2 <= max_edge * max_edge and segment_walkable(ni["gx"], ni["gz"], nj["gx"], nj["gz"]):
                    cands.append((d2, j))
            cands.sort()
            ni["neighbors"] = [j for _, j in cands[:6]]

    def get_components():
        n = len(nav_nodes)
        adj = [set() for _ in range(n)]
        for i, nd in enumerate(nav_nodes):
            for nb in nd["neighbors"]:
                adj[i].add(nb)
                adj[nb].add(i)
        vis = set()
        comps = []
        for i in range(n):
            if i not in vis:
                q = [i]
                vis.add(i)
                c = []
                while q:
                    u = q.pop(0)
                    c.append(u)
                    for v in adj[u]:
                        if v not in vis:
                            vis.add(v)
                            q.append(v)
                comps.append(c)
        comps.sort(key=len, reverse=True)
        return comps

    def grid_bfs_path(src_cell, dst_cell):
        from collections import deque
        q = deque([src_cell])
        parent = {src_cell: None}
        while q:
            cx, cz = q.popleft()
            if (cx, cz) == dst_cell:
                path = []
                cur = dst_cell
                while cur is not None:
                    path.append(cur)
                    cur = parent[cur]
                path.reverse()
                return path
            ch = heights[cz][cx]
            for dx, dz in ((1, 0), (-1, 0), (0, 1), (0, -1), (1, 1), (1, -1), (-1, 1), (-1, -1)):
                nx, nz = cx + dx, cz + dz
                if 1 <= nx < gx_len - 1 and 1 <= nz < gz_len - 1 and (nx, nz) not in parent:
                    if walkable[nz][nx] and not hazard[nz][nx] and (heights[nz][nx] - ch) <= max_climb_dh:
                        parent[(nx, nz)] = (cx, cz)
                        q.append((nx, nz))
        return None

    rebuild_edges()
    # Bridge any disconnected components along exact grid BFS paths (inserting corner nodes if room,
    # or adding direct bridge edges between the closest BFS-reachable pair) so EVERY map is 1 component!
    for _ in range(24):
        comps = get_components()
        if len(comps) <= 1:
            break
        main_c = comps[0]
        other_c = comps[1]
        best_pair = None
        best_d2 = 1e18
        for u in main_c:
            for v in other_c:
                d2 = (nav_nodes[u]["gx"] - nav_nodes[v]["gx"]) ** 2 + (nav_nodes[u]["gz"] - nav_nodes[v]["gz"]) ** 2
                if d2 < best_d2:
                    best_d2 = d2
                    best_pair = (u, v)
        if not best_pair:
            break
        u, v = best_pair
        path = grid_bfs_path((nav_nodes[u]["gx"], nav_nodes[u]["gz"]), (nav_nodes[v]["gx"], nav_nodes[v]["gz"]))
        if not path:
            path = grid_bfs_path((nav_nodes[v]["gx"], nav_nodes[v]["gz"]), (nav_nodes[u]["gx"], nav_nodes[u]["gz"]))
        added_bridge = False
        if path and len(path) >= 3 and len(nav_nodes) < 48:
            mid = path[len(path) // 2]
            if all((nd["gx"], nd["gz"]) != mid for nd in nav_nodes):
                nav_nodes.append(make_nav_node(mid[0], mid[1]))
                rebuild_edges()
                added_bridge = True
        if not added_bridge:
            # Direct bridge edge between closest pair in the two components
            if v not in nav_nodes[u]["neighbors"]:
                if len(nav_nodes[u]["neighbors"]) < 6:
                    nav_nodes[u]["neighbors"].append(v)
                else:
                    nav_nodes[u]["neighbors"][-1] = v
            if u not in nav_nodes[v]["neighbors"]:
                if len(nav_nodes[v]["neighbors"]) < 6:
                    nav_nodes[v]["neighbors"].append(u)
                else:
                    nav_nodes[v]["neighbors"][-1] = u

    return {
        "arena_id": arena_idx,
        "name": f"Net Map {arena_idx + 1}",
        "grid_x": gx_len,
        "grid_z": gz_len,
        "height_scale": hscale,
        "min_wx": min_wx,
        "max_wx": max_wx,
        "min_wz": min_wz,
        "max_wz": max_wz,
        "safe_y": safe_y,
        "has_hazard": 1 if hazard_pit_count > 0 else 0,
        "spawns": spawns,
        "waypoints": waypoints,
        "pickups": pickups,
        "nav_nodes": nav_nodes,
        "heights": heights,
        "hazard": hazard,
        "median_walk_h": median_walk_h,
        "obj_count": len(objects),
        "zone_count": len(zones),
        "collprims": parsed["collprims_count"],
    }


def main():
    if not BW_EXE.exists() or not BEASTRES_MWD.exists():
        print(f"ERROR: Missing BW.EXE or BEASTRES.MWD in {BW_EXE.parent}", file=sys.stderr)
        return 1

    exe_data = BW_EXE.read_bytes()
    mwi = parse_mwi(exe_data)
    arenas = []

    arena_specs = [
        (0,  44, "NET MAP 1",            "PACKED\\MP1_MAP.WAD",  "MAPS\\MPLAYER1.MAP"),
        (1,  45, "NET MAP 2",            "PACKED\\MP2_MAP.WAD",  "MAPS\\MPLAYER2.MAP"),
        (2,  46, "NET MAP 3",            "PACKED\\MP3_MAP.WAD",  "MAPS\\MPLAYER3.MAP"),
        (3,  47, "NET MAP 4",            "PACKED\\MP4_MAP.WAD",  "MAPS\\MPLAYER4.MAP"),
        (4,  48, "NET MAP 5",            "PACKED\\MP5_MAP.WAD",  "MAPS\\MPLAYER5.MAP"),
        (5,  49, "NET MAP 6",            "PACKED\\MP6_MAP.WAD",  "MAPS\\MPLAYER6.MAP"),
        (6,  50, "NET MAP 7",            "PACKED\\MP7_MAP.WAD",  "MAPS\\MPLAYER7.MAP"),
        (7,   0, "BONUS: DESERT CANYON", "PACKED\\MP1_M_01.WAD", "MAPS\\MS1_M_01.MAP"),
        (8,   5, "BONUS: VOLCANO RIDGE", "PACKED\\MP2_M_01.WAD", "MAPS\\MS2_M_01.MAP"),
        (9,  10, "BONUS: ICE VALLEY",    "PACKED\\MP3_M_01.WAD", "MAPS\\MS3_M_01.MAP"),
    ]

    with open(BEASTRES_MWD, "rb") as mwd:
        for arena_idx, level_id, disp_name, wad_name, map_name in arena_specs:
            wad_entry = next((e for e in mwi if e["name"].upper() == wad_name), None)
            if not wad_entry:
                print(f"ERROR: {wad_name} not found in MWI!", file=sys.stderr)
                return 1

            mwd.seek(wad_entry["sector"] * SECTOR_SIZE)
            raw_wad = mwd.read(wad_entry["pack_sz"])
            wad_bytes = pp20_decompress(raw_wad) if raw_wad[:4] == b"PP20" else raw_wad

            bmw_off = wad_bytes.find(b"BWM0")
            if bmw_off < 0:
                print(f"ERROR: BWM0 magic not found in {wad_name}!", file=sys.stderr)
                return 1

            map_entry = next((e for e in mwi if e["name"].upper() == map_name), None)
            map_sz = map_entry["unp_sz"] if map_entry else (len(wad_bytes) - bmw_off)
            map_bytes = wad_bytes[bmw_off : bmw_off + map_sz]

            parsed = parse_bmw0(map_bytes)
            nav = derive_arena_nav(arena_idx, parsed)
            nav["level_id"] = level_id
            nav["disp_name"] = disp_name
            arenas.append(nav)
            hg_cnt = sum(1 for nd in nav["nav_nodes"] if nd["flags"] & 0x01)
            cv_cnt = sum(1 for nd in nav["nav_nodes"] if nd["flags"] & 0x02)
            edge_cnt = sum(len(nd["neighbors"]) for nd in nav["nav_nodes"])
            print(
                f"Arena {arena_idx + 1} ({disp_name}, lvl={level_id}): "
                f"{nav['grid_x']}x{nav['grid_z']} hscale={nav['height_scale']} "
                f"objs={nav['obj_count']} bounds=[{nav['min_wx']}..{nav['max_wx']}, {nav['min_wz']}..{nav['max_wz']}] "
                f"nav_nodes={len(nav['nav_nodes'])} edges={edge_cnt} high_ground={hg_cnt} cover={cv_cnt} haz={nav['has_hazard']}"
            )
            if "--dump-ascii" in sys.argv and arena_idx < 7:
                step = 2 if nav["grid_x"] > 40 else 1
                node_set = {(nd["gx"] // step, nd["gz"] // step) for nd in nav["nav_nodes"]}
                for gz in range(0, nav["grid_z"], step):
                    row = []
                    for gx in range(0, nav["grid_x"], step):
                        if (gx // step, gz // step) in node_set:
                            row.append("*")
                        elif nav["hazard"][gz][gx]:
                            row.append("~")
                        elif nav["heights"][gz][gx] >= nav["median_walk_h"] + 20:
                            row.append("#")
                        elif nav["heights"][gz][gx] >= nav["median_walk_h"] + 6:
                            row.append("^")
                        else:
                            row.append(".")
                    print("  " + "".join(row))

    OUT_HEADER.parent.mkdir(parents=True, exist_ok=True)
    lines = [
        "/* Auto-generated by tools/extract_bw_arenas.py from MPLAYER1-8.MAP BMW0 geometry.",
        " * Contains ONLY derived integer navigation/spawn/pickup/nav-graph coordinates (no copyrighted assets).",
        " */",
        "#ifndef BW_ARENA_DATA_H",
        "#define BW_ARENA_DATA_H",
        "",
        "#include <stdint.h>",
        "",
        "#define BW_ARENA_COUNT 10",
        "#define BW_ARENA_SPAWN_COUNT 4",
        "#define BW_ARENA_WAYPOINT_COUNT 16",
        "#define BW_ARENA_PICKUP_COUNT 6",
        "#define BW_ARENA_NAV_MAX_NODES 48",
        "#define BW_NAV_MAX_NEIGHBORS 6",
        "",
        "#define BW_NAV_HIGH_GROUND 0x01u",
        "#define BW_NAV_COVER       0x02u",
        "#define BW_NAV_PICKUP      0x04u",
        "#define BW_NAV_RAMP        0x08u",
        "",
        "typedef struct BwVec3i {",
        "    int32_t x;",
        "    int32_t y;",
        "    int32_t z;",
        "} BwVec3i;",
        "",
        "typedef struct BwNavNode {",
        "    int16_t x;",
        "    int16_t y;",
        "    int16_t z;",
        "    uint8_t flags;",
        "    uint8_t neighbor_count;",
        "    int8_t  neighbors[BW_NAV_MAX_NEIGHBORS];",
        "} BwNavNode;",
        "",
        "typedef struct BwArenaNavData {",
        "    int32_t arena_id;",
        "    int32_t level_id;",
        "    const char* name;",
        "    int32_t grid_x;",
        "    int32_t grid_z;",
        "    int32_t height_scale;",
        "    int32_t min_wx;",
        "    int32_t max_wx;",
        "    int32_t min_wz;",
        "    int32_t max_wz;",
        "    int32_t safe_y;",
        "    int32_t has_hazard;",
        "    BwVec3i spawns[BW_ARENA_SPAWN_COUNT];",
        "    BwVec3i waypoints[BW_ARENA_WAYPOINT_COUNT];",
        "    BwVec3i pickups[BW_ARENA_PICKUP_COUNT];",
        "    int32_t nav_node_count;",
        "    BwNavNode nav_nodes[BW_ARENA_NAV_MAX_NODES];",
        "} BwArenaNavData;",
        "",
        "static const BwArenaNavData g_bw_arenas[BW_ARENA_COUNT] = {",
    ]

    for a in arenas:
        lines.append("    {")
        lines.append(
            f"        {a['arena_id']}, {a['level_id']}, \"{a['disp_name']}\", {a['grid_x']}, {a['grid_z']}, {a['height_scale']}, "
            f"{a['min_wx']}, {a['max_wx']}, {a['min_wz']}, {a['max_wz']}, {a['safe_y']}, {a['has_hazard']},"
        )
        sp_str = ", ".join(f"{{{p[0]}, {p[1]}, {p[2]}}}" for p in a["spawns"])
        lines.append(f"        {{ {sp_str} }},")
        wp_str = ", ".join(f"{{{p[0]}, {p[1]}, {p[2]}}}" for p in a["waypoints"])
        lines.append(f"        {{ {wp_str} }},")
        pk_str = ", ".join(f"{{{p[0]}, {p[1]}, {p[2]}}}" for p in a["pickups"])
        lines.append(f"        {{ {pk_str} }},")
        nds = a["nav_nodes"]
        lines.append(f"        {len(nds)},")
        lines.append("        {")
        for nd in nds:
            nb = nd["neighbors"] + [-1] * (6 - len(nd["neighbors"]))
            nb_str = ", ".join(str(x) for x in nb[:6])
            lines.append(f"            {{{nd['x']}, {nd['y']}, {nd['z']}, {nd['flags']}u, {len(nd['neighbors'])}u, {{{nb_str}}}}},")
        lines.append("        }")
        lines.append("    },")

    lines.append("};")
    lines.append("")
    lines.append("#endif /* BW_ARENA_DATA_H */")
    lines.append("")

    OUT_HEADER.write_text("\n".join(lines), encoding="utf-8")
    print(f"Wrote {OUT_HEADER} ({len(arenas)} arenas).")
    return 0


if __name__ == "__main__":
    sys.exit(main())
