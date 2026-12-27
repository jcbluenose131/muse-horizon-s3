#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT"

mkdir -p /tmp/s3_host_tests
for t in booktest test_tuantuan_rle test_space_and_rle test_ww_dtw test_bridge_security; do
  echo "=== [ASan+UBSan] $t ==="
  gcc -Wall -Werror -O1 -fsanitize=address,undefined -Ifirmware/src "tests/${t}.c" -o "/tmp/s3_host_tests/${t}" -lm
  "/tmp/s3_host_tests/${t}"
done

echo "=== [Python] html2rle.py verification ==="
python3 tools/muse_vm/html2rle.py \
  --png assets/previews/s3_target_preview.png \
  --id test_preview --title "測試HTML" --top "重整" --bot "下頁" \
  --out /tmp/s3_host_tests/rle_pkts.json
python3 - <<'PY'
import json
pkts = json.load(open("/tmp/s3_host_tests/rle_pkts.json", encoding="utf-8"))
print(f"PASS html2rle.py: {len(pkts)} packet(s), b64 lens={[len(p['params']['rle']) for p in pkts]}")
assert all(len(p["params"]["rle"]) <= 12000 for p in pkts)
PY

echo "=== [Security] secret_audit.py --strict ==="
python3 tools/secret_audit.py --strict
echo "ALL HOST TESTS & AUDITS PASSED!"
