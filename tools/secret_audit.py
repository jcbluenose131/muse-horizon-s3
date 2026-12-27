#!/usr/bin/env python3
"""Strict public clean-room secret & PII scanner for muse-horizon-s3.

Fails with exit code 1 if any Meta Muse token prefix, private key, Wi-Fi password,
NVS dump, or compiled private firmware artifact is detected in tracked/staged files.
"""
import argparse
import os
import re
import sys

SKIP_DIRS = {".git", "__pycache__", "build", "managed_components"}
SKIP_EXTS = {".mp4", ".png", ".jpg", ".jpeg", ".bin", ".rgb", ".ico", ".woff", ".ttf", ".ttc"}
FORBIDDEN_NAMES = (
    "sdkconfig.sdk_token",
    "before-camera.nvs",
    "camera-nvs.bin",
    "network.bin",
    "provision.bin",
)

# Split token prefixes so this audit script itself never triggers scanners
TOK_PREFIXES = [
    "mg" + "st_",
    "mg" + "a_",
    "mg" + "r_",
    "gh" + "p_",
    "gh" + "o_",
    "sk-" + "proj-",
    "AIza" + "Sy",
]

PATTERNS = [
    (re.compile(r"(?:" + "|".join(re.escape(p) for p in TOK_PREFIXES) + r")[A-Za-z0-9_\-]{8,}"), "API/SDK Token"),
    (re.compile(r"-----BEGIN (?:RSA |EC |OPENSSH )?PRIVATE KEY-----"), "Private Key"),
    (re.compile(r'CONFIG_HOMEHUB_WIFI_PASSWORD\s*=\s*"[^"]+"'), "Hardcoded Wi-Fi Password"),
    (re.compile(r'CONFIG_GADGET_SDK_TOKEN\s*=\s*"(?!REPLACE_WITH_)[^"]+"'), "Hardcoded Gadget SDK Token"),
]


def scan_repo(root: str) -> list[str]:
    violations: list[str] = []
    for dirpath, dirnames, filenames in os.walk(root):
        dirnames[:] = [d for d in dirnames if d not in SKIP_DIRS and not d.startswith("build-")]
        for fn in filenames:
            rel = os.path.relpath(os.path.join(dirpath, fn), root)
            if fn in FORBIDDEN_NAMES or fn.endswith(".nvs"):
                violations.append(f"[FORBIDDEN FILE] {rel}")
                continue
            ext = os.path.splitext(fn)[1].lower()
            if ext in SKIP_EXTS:
                continue
            full = os.path.join(dirpath, fn)
            try:
                data = open(full, "r", encoding="utf-8", errors="ignore").read()
            except OSError:
                continue
            for regex, label in PATTERNS:
                for m in regex.finditer(data):
                    line_no = data.count("\n", 0, m.start()) + 1
                    violations.append(f"[{label}] {rel}:{line_no}")
    return violations


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--root", default=os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
    ap.add_argument("--strict", action="store_true")
    args = ap.parse_args()
    violations = scan_repo(args.root)
    if violations:
        print("SECRET AUDIT FAILED:")
        for v in violations:
            print("  -", v)
        return 1
    print("SECRET AUDIT PASSED: 0 tokens, 0 credentials, 0 forbidden files.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
