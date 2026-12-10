#!/usr/bin/env python3
"""
VirusTotal v3 Automated Pre-Release Scanner (tools/vt_scan.py)
Reads API key from VT_API_KEY env var or ~/.config/virustotal/api_key (never hardcoded).
Checks existing SHA-256 report first (saves quota), uploads if new or --force-upload,
polls until analysis completes, and exits non-zero if malicious or suspicious > 0.
"""
import argparse
import hashlib
import json
import os
import sys
import time
import urllib.error
import urllib.request
import uuid


def load_api_key() -> str:
    key = os.environ.get("VT_API_KEY", "").strip()
    if key:
        return key
    key_file = os.path.join(os.path.expanduser("~"), ".config", "virustotal", "api_key")
    if os.path.isfile(key_file):
        with open(key_file, "r", encoding="ascii") as f:
            key = f.read().strip()
            if key:
                return key
    return ""


def sha256_file(path: str) -> str:
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1024 * 1024), b""):
            h.update(chunk)
    return h.hexdigest()


def vt_request(url: str, api_key: str, data: bytes = None, content_type: str = None):
    headers = {"x-apikey": api_key, "Accept": "application/json"}
    if content_type:
        headers["Content-Type"] = content_type
    req = urllib.request.Request(url, data=data, headers=headers)
    with urllib.request.urlopen(req, timeout=60) as resp:
        return json.loads(resp.read().decode("utf-8"))


def upload_file(path: str, api_key: str) -> str:
    size = os.path.getsize(path)
    if size > 32 * 1024 * 1024:
        res = vt_request("https://www.virustotal.com/api/v3/files/upload_url", api_key)
        upload_url = res["data"]
    else:
        upload_url = "https://www.virustotal.com/api/v3/files"

    boundary = f"----VTBoundary{uuid.uuid4().hex}"
    filename = os.path.basename(path)
    with open(path, "rb") as f:
        payload = f.read()

    body = (
        f"--{boundary}\r\n"
        f'Content-Disposition: form-data; name="file"; filename="{filename}"\r\n'
        f"Content-Type: application/octet-stream\r\n\r\n"
    ).encode("utf-8") + payload + f"\r\n--{boundary}--\r\n".encode("utf-8")

    res = vt_request(upload_url, api_key, data=body, content_type=f"multipart/form-data; boundary={boundary}")
    return res["data"]["id"]


def poll_analysis(analysis_id: str, api_key: str, timeout_s: int = 240) -> dict:
    url = f"https://www.virustotal.com/api/v3/analyses/{analysis_id}"
    deadline = time.time() + timeout_s
    while time.time() < deadline:
        res = vt_request(url, api_key)
        attrs = res.get("data", {}).get("attributes", {})
        status = attrs.get("status", "")
        if status == "completed":
            return attrs
        time.sleep(8)
    raise TimeoutError(f"VirusTotal analysis {analysis_id} timed out after {timeout_s}s")


def print_report(path: str, sha: str, stats: dict, results: dict) -> int:
    mal = int(stats.get("malicious", 0))
    susp = int(stats.get("suspicious", 0))
    undet = int(stats.get("undetected", 0))
    total = mal + susp + undet + int(stats.get("harmless", 0))
    print(f"[VT] {os.path.basename(path)} (SHA-256: {sha})")
    print(f"[VT] Report: https://www.virustotal.com/gui/file/{sha}")
    print(f"[VT] Summary: malicious={mal}, suspicious={susp}, undetected={undet}, total={total}")
    hits = []
    for eng, info in sorted(results.items()):
        cat = info.get("category", "")
        if cat in ("malicious", "suspicious"):
            hits.append((eng, cat, info.get("result", "")))
    if hits:
        print("[VT] FLAGGED ENGINES:")
        for eng, cat, res in hits:
            print(f"     - {eng}: [{cat}] {res}")
        return 1
    print("[VT] CLEAN (0 malicious, 0 suspicious)!")
    return 0


def scan_path(path: str, api_key: str, force_upload: bool = False) -> int:
    sha = sha256_file(path)
    if not force_upload:
        try:
            res = vt_request(f"https://www.virustotal.com/api/v3/files/{sha}", api_key)
            attrs = res.get("data", {}).get("attributes", {})
            stats = attrs.get("last_analysis_stats", {})
            results = attrs.get("last_analysis_results", {})
            total = sum(int(stats.get(k, 0)) for k in ("malicious", "suspicious", "undetected", "harmless"))
            if stats and total > 0:
                return print_report(path, sha, stats, results)
        except urllib.error.HTTPError as e:
            if e.code != 404:
                raise

    print(f"[VT] Uploading {os.path.basename(path)} ({os.path.getsize(path):,} bytes)...", flush=True)
    aid = upload_file(path, api_key)
    print(f"[VT] Analysis ID: {aid} – polling until complete...", flush=True)
    attrs = poll_analysis(aid, api_key)
    return print_report(path, sha, attrs.get("stats", {}), attrs.get("results", {}))


def main() -> int:
    ap = argparse.ArgumentParser(description="Scan release zip or binaries via VirusTotal API v3")
    ap.add_argument("files", nargs="+", help="File(s) to scan")
    ap.add_argument("--force-upload", action="store_true", help="Always upload even if hash exists")
    args = ap.parse_args()

    api_key = load_api_key()
    if not api_key:
        print("[VT] ERROR: No VT_API_KEY env var or ~/.config/virustotal/api_key found.", file=sys.stderr)
        return 2

    rc = 0
    for i, path in enumerate(args.files):
        if i > 0:
            time.sleep(16)  # Respect VT free tier 4 req/min rate limit
        r = scan_path(path, api_key, force_upload=args.force_upload)
        if r != 0:
            rc = r
    return rc


if __name__ == "__main__":
    sys.exit(main())
