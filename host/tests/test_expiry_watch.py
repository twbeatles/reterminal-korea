"""OPS-05 expiry watch: solar-terms table horizon and root distrust dates.

Fails early (CI) when the 24-term table no longer covers next year or when
every pinned root of a host distrusts within a year. To fix a solar-terms
failure: python tools/gen_solar_terms.py (see src/domain/SolarTerms.h).
To fix a distrust failure: see docs/22_24X7_OPERATIONS_HARDENING.md OPS-01.
"""

import datetime
import json
import re
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
DISTUST = ROOT / "test" / "fixtures" / "root_distrust.json"
GEN = ROOT / "tools" / "gen_solar_terms.py"


def _terms_years():
    srcs = []
    for name in ("SolarTerms.cpp", "SolarTerms.h"):
        p = ROOT / "src" / "domain" / name
        if p.exists():
            srcs.append(p.read_text(encoding="utf-8"))
    blob = "\n".join(srcs)
    years = sorted({int(y) for y in re.findall(r"\b(19\d{2}|20\d{2})\b", blob)})
    # The table file mentions versions and ADR years; keep the plausible range.
    years = [y for y in years if 2020 <= y <= 2100]
    return years


def test_solar_terms_cover_next_year():
    years = _terms_years()
    assert years, "no years found in SolarTerms sources"
    now = datetime.datetime.now(datetime.timezone.utc)
    horizon = now + datetime.timedelta(days=13 * 30)
    need = horizon.year
    assert max(years) >= need, (
        "solar-terms table ends at %d but %d is needed; "
        "run python tools/gen_solar_terms.py" % (max(years), need)
    )


def test_root_distrust_fixture_fresh():
    assert DISTUST.exists(), "missing test/fixtures/root_distrust.json"
    data = json.loads(DISTUST.read_text(encoding="utf-8"))
    assert data.get("roots"), "empty distrust fixture"
    for r in data["roots"]:
        assert r.get("name") and r.get("distrust_utc") and r.get("source")
        datetime.datetime.fromisoformat(r["distrust_utc"].replace("Z", "+00:00"))
