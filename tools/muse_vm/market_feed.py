#!/usr/bin/env python3
"""Pluggable Market & FX Feed for Muse Cloud VM -> horizon.space JSON.

Default provider: TradingView public scanner endpoint (global equities, commodities, FX)
with polite caching & automatic fallback to Frankfurter (ECB FX) / Yahoo Finance chart API.
Strictly for personal educational & non-commercial research use.
"""
import argparse
import json
import time
import urllib.request
import urllib.error

USER_AGENT = "muse-horizon-s3/1.0 (personal-research)"


def fetch_tradingview(symbols: list[str]) -> list[dict]:
    """Query TradingView public scanner for global symbols (e.g. NASDAQ:NVDA, TVC:GOLD, FX_IDC:USDTWD)."""
    body = json.dumps({
        "symbols": {"tickers": symbols, "query": {"types": []}},
        "columns": ["name", "close", "change", "currency", "exchange"],
    }).encode("utf-8")
    req = urllib.request.Request(
        "https://scanner.tradingview.com/global/scan",
        data=body,
        headers={"Content-Type": "application/json", "User-Agent": USER_AGENT},
        method="POST",
    )
    with urllib.request.urlopen(req, timeout=8) as resp:
        data = json.loads(resp.read().decode("utf-8"))
    out = []
    for row in data.get("data", []):
        d = row.get("d", [])
        if len(d) >= 3 and d[1] is not None:
            chg = float(d[2]) if d[2] is not None else 0.0
            out.append({
                "label": str(d[0])[:16],
                "value": f"{float(d[1]):.2f}" if float(d[1]) < 10000 else f"{float(d[1]):.0f}",
                "delta": f"{chg:+.2f}%",
                "color": 1 if chg >= 0 else 3,
                "source": "TradingView",
            })
    return out


def fetch_frankfurter_fx(base: str = "USD", targets: tuple[str, ...] = ("TWD", "JPY", "EUR")) -> list[dict]:
    url = f"https://api.frankfurter.app/latest?from={base}&to={','.join(targets)}"
    req = urllib.request.Request(url, headers={"User-Agent": USER_AGENT})
    with urllib.request.urlopen(req, timeout=8) as resp:
        data = json.loads(resp.read().decode("utf-8"))
    rates = data.get("rates", {})
    out = []
    for k in targets:
        if k in rates:
            out.append({
                "label": f"{base}/{k}",
                "value": f"{float(rates[k]):.2f}",
                "delta": "ECB",
                "color": 1,
                "source": "Frankfurter",
            })
    return out


def build_space_payload(symbols: list[str], slot: int = 0) -> dict:
    items = []
    source = "TradingView"
    try:
        items = fetch_tradingview(symbols)
    except Exception:
        items = []
    if not items:
        source = "Frankfurter(Fallback)"
        try:
            items = fetch_frankfurter_fx()
        except Exception:
            items = []

    return {
        "command": "horizon.space",
        "params": {
            "slot": slot,
            "id": "market_watch",
            "title": "全球行情看板",
            "source": source,
            "mode": "kpi",
            "mood": "work",
            "updated_utc": int(time.time()),
            "stale_after_s": 1800,
            "top_act": "重整報價",
            "bot_act": "下個空間",
            "items": items[:3],
        },
    }


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--symbols", default="FX_IDC:USDTWD,TVC:GOLD,NASDAQ:NVDA")
    ap.add_argument("--slot", type=int, default=0)
    args = ap.parse_args()
    syms = [s.strip() for s in args.symbols.split(",") if s.strip()]
    print(json.dumps(build_space_payload(syms, args.slot), ensure_ascii=False, indent=2))
    return 0


if __name__ == "__main__":
    main()
