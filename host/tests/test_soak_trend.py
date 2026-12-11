"""OPS-09 --trend: bucket slopes, provider rates, event counts (synthetic logs)."""

import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))

from soak_report import analyze_lines


def _lines(name):
    p = ROOT / "test" / "fixtures" / name
    assert "Synthetic" in p.read_text(encoding="utf-8").splitlines()[0]
    return p.read_text(encoding="utf-8").splitlines()


def test_trend_stable_has_no_signals():
    rep = analyze_lines(_lines("soak_trend_stable.log"), trend=True)
    assert rep["verdict"] == "PASS"
    t = rep["trend"]
    assert t["scope"] == "trend_review_input"
    assert t["signals"] == []
    assert t["buckets"] >= 3
    assert t["tls_samples"] == 3
    assert t["provider_rates"]["1"]["rate"] == 1.0
    assert t["stats_fetch_ok"] == 7


def test_trend_leak_signals_and_events():
    rep = analyze_lines(_lines("soak_trend_leak.log"), trend=True)
    assert rep["verdict"] == "PASS"  # trend never fails the gate
    t = rep["trend"]
    assert t["largest_slope_per_day"] < 0
    assert any("largest" in s for s in t["signals"])
    assert t["no_internet_events"] == 1
    assert t["crash_lines"] == 1
    assert t["provider_rates"]["4"]["max_consec_fail"] >= 3
    assert t["no_internet_events"] >= 1
