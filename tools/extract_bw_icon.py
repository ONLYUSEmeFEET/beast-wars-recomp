#!/usr/bin/env python3
"""Extracts the primary application icon (.ico) from a user-supplied retail BW.EXE
into build/bw_retail.ico at local build time (never committed to git)."""
import pathlib
import struct
import sys


def parse_rsrc_icons(pe_bytes: bytes):
    pe_off = struct.unpack_from("<I", pe_bytes, 0x3C)[0]
    nsec = struct.unpack_from("<H", pe_bytes, pe_off + 6)[0]
    opt_sz = struct.unpack_from("<H", pe_bytes, pe_off + 20)[0]
    sec_off = pe_off + 24 + opt_sz

    rsrc_va = rsrc_raw = rsrc_sz = 0
    for i in range(nsec):
        s = sec_off + i * 40
        name = pe_bytes[s : s + 8].rstrip(b"\x00")
        if name == b".rsrc":
            rsrc_va = struct.unpack_from("<I", pe_bytes, s + 12)[0]
            rsrc_sz = struct.unpack_from("<I", pe_bytes, s + 16)[0]
            rsrc_raw = struct.unpack_from("<I", pe_bytes, s + 20)[0]
            break
    if not rsrc_raw:
        return None

    rsrc = pe_bytes[rsrc_raw : rsrc_raw + rsrc_sz]

    def read_dir(off):
        n_named, n_id = struct.unpack_from("<HH", rsrc, off + 12)
        entries = []
        p = off + 16
        for _ in range(n_named + n_id):
            eid, eoff = struct.unpack_from("<II", rsrc, p)
            p += 8
            entries.append((eid, eoff))
        return entries

    def read_data(entry_off):
        data_rva, data_sz = struct.unpack_from("<II", rsrc, entry_off)
        raw = data_rva - rsrc_va + rsrc_raw
        return pe_bytes[raw : raw + data_sz]

    icons = {}
    group_data = None
    for tid, toff in read_dir(0):
        if not (toff & 0x80000000):
            continue
        if tid == 3:  # RT_ICON
            for iid, ioff in read_dir(toff & 0x7FFFFFFF):
                if ioff & 0x80000000:
                    langs = read_dir(ioff & 0x7FFFFFFF)
                    if langs:
                        icons[iid] = read_data(langs[0][1])
        elif tid == 14 and group_data is None:  # RT_GROUP_ICON
            for gid, goff in read_dir(toff & 0x7FFFFFFF):
                if goff & 0x80000000:
                    langs = read_dir(goff & 0x7FFFFFFF)
                    if langs:
                        group_data = read_data(langs[0][1])
                        break

    if not group_data or not icons:
        return None

    reserved, rtype, count = struct.unpack_from("<HHH", group_data, 0)
    if rtype != 1 or count == 0:
        return None

    ico_entries = []
    payloads = []
    for i in range(count):
        e = group_data[6 + i * 14 : 6 + (i + 1) * 14]
        w, h, cc, res, planes, bpp, sz, nid = struct.unpack("<BBBBHHIH", e)
        if nid in icons:
            blob = icons[nid]
            ico_entries.append((w, h, cc, res, planes, bpp, len(blob)))
            payloads.append(blob)

    if not ico_entries:
        return None

    out = bytearray()
    out += struct.pack("<HHH", 0, 1, len(ico_entries))
    offset = 6 + len(ico_entries) * 16
    for w, h, cc, res, planes, bpp, sz in ico_entries:
        out += struct.pack("<BBBBHHII", w, h, cc, res, planes, bpp, sz, offset)
        offset += sz
    for blob in payloads:
        out += blob
    return bytes(out)


def main():
    root = pathlib.Path(__file__).resolve().parent.parent
    src = pathlib.Path(sys.argv[1]) if len(sys.argv) > 1 else (
        root / "resources" / "pc discs" / "Beast_Wars_Transformers_EN_RIP" / "BW.EXE"
    )
    dst = pathlib.Path(sys.argv[2]) if len(sys.argv) > 2 else (root / "build" / "bw_retail.ico")
    if not src.exists():
        print(f"[Icon] Retail BW.EXE not found at {src}; skipping icon extraction.")
        return 0
    ico = parse_rsrc_icons(src.read_bytes())
    if not ico:
        print("[Icon] No RT_GROUP_ICON found in BW.EXE.")
        return 1
    dst.parent.mkdir(parents=True, exist_ok=True)
    dst.write_bytes(ico)
    print(f"[Icon] Extracted retail BW.EXE icon -> {dst} ({len(ico)} bytes)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
