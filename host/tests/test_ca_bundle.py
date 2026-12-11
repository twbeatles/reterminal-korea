"""Pinned TLS roots(src/net/CaBundle.h)는 유효한 자체서명 CA여야 하고, 만료가 임박하지
않아야 하며, Mozilla 번들(certifi)에 여전히 존재해야 한다. 서버가 루트를 바꾸면
TLS가 닫힘 실패하므로, 만료·제거를 조기 경보한다."""

import datetime
import hashlib
import re
import warnings
from pathlib import Path

import certifi
from cryptography import x509
from cryptography.hazmat.primitives import serialization
from cryptography.utils import CryptographyDeprecationWarning

ROOT = Path(__file__).resolve().parents[2]
HEADER = ROOT / "src" / "net" / "CaBundle.h"
FIXTURE = ROOT / "test" / "fixtures" / "root_distrust.json"
MARGIN_DAYS = 365
DISTUST_WARN_DAYS = 365


def load_pinned():
    src = HEADER.read_text(encoding="utf-8")
    chunks = re.findall(r'"([A-Za-z0-9+/=\\n \-]+)"', src)
    blob = "".join(chunks).replace("\\n", "\n")
    pems = re.findall(
        r"-----BEGIN CERTIFICATE-----.*?-----END CERTIFICATE-----", blob, re.S
    )
    assert pems, "no PEM blocks found in CaBundle.h"
    return [x509.load_pem_x509_certificate(p.encode()) for p in pems]


def test_pinned_roots_are_valid_cas_with_margin():
    now = datetime.datetime.now(datetime.timezone.utc)
    certs = load_pinned()
    assert len(certs) >= 3, "hosts need at least 3 pinned roots"
    for cert in certs:
        name = cert.subject.rfc4514_string()
        bc = cert.extensions.get_extension_for_class(x509.BasicConstraints).value
        assert bc.ca, name
        assert cert.subject == cert.issuer, name  # self-signed root
        assert cert.not_valid_after_utc > now + datetime.timedelta(days=MARGIN_DAYS), (
            name,
            cert.not_valid_after_utc,
        )


def _bundle_const_names():
    src = HEADER.read_text(encoding="utf-8")
    consts = {}
    cur = None
    for line in src.splitlines():
        m = re.match(r"inline constexpr const char (\w+)\[\] =", line)
        if m:
            cur = m.group(1)
            consts[cur] = 0
            continue
        if cur and "-----BEGIN CERTIFICATE-----" in line:
            consts[cur] += 1
    return consts


def test_each_host_has_backup_roots():
    consts = _bundle_const_names()
    for name in ("kCaDataGoKr", "kCaExim", "kCaKis"):
        assert name in consts, name
        assert consts[name] >= 2, (name, consts[name])
    assert len(load_pinned()) >= 9


def test_host_without_single_distrust_root():
    import json

    data = json.loads(FIXTURE.read_text(encoding="utf-8"))
    distrust = {}
    for r in data.get("roots", []):
        dt = datetime.datetime.fromisoformat(r["distrust_utc"].replace("Z", "+00:00"))
        distrust[r["name"]] = dt
    now = datetime.datetime.now(datetime.timezone.utc)
    src = HEADER.read_text(encoding="utf-8")
    host_blocks = {
        "apis.data.go.kr": ("kCaDataGoKr", ["GlobalSign Root CA - R3", "GlobalSign Root R46", "GlobalSign Root E46"]),
        "oapi.koreaexim.go.kr": ("kCaExim", ["DigiCert Global Root G2", "DigiCert Global Root G3", "DigiCert TLS RSA4096 Root G5"]),
        "openapi.koreainvestment.com": (
            "kCaKis",
            ["USERTrust RSA Certification Authority", "Sectigo Public Server Authentication Root R46", "USERTrust ECC Certification Authority"],
        ),
    }
    for host, (const, names) in host_blocks.items():
        assert const in src, const
        for n in names:
            assert n in src, (host, n)
        ok = [
            n
            for n in names
            if n not in distrust or distrust[n] - now > datetime.timedelta(days=DISTUST_WARN_DAYS)
        ]
        assert ok, (host, "every pinned root distrusts within a year")


def test_pinned_roots_still_trusted_by_mozilla():
    bundle = Path(certifi.where()).read_bytes().decode("utf-8")
    trusted = set()
    # Mozilla 번들의 일부 인증서는 구(舊) 일련번호 형식을 가져 cryptography가
    # 경고를 낸다. 지문 대조에만 쓰므로 해당 경고는 무시한다.
    with warnings.catch_warnings():
        warnings.simplefilter("ignore", CryptographyDeprecationWarning)
        for p in re.findall(
            r"-----BEGIN CERTIFICATE-----.*?-----END CERTIFICATE-----", bundle, re.S
        ):
            trusted.add(
                hashlib.sha256(
                    x509.load_pem_x509_certificate(p.encode()).public_bytes(
                        serialization.Encoding.DER
                    )
                ).hexdigest()
            )
    for cert in load_pinned():
        fp = hashlib.sha256(
            cert.public_bytes(serialization.Encoding.DER)
        ).hexdigest()
        assert fp in trusted, cert.subject.rfc4514_string()
