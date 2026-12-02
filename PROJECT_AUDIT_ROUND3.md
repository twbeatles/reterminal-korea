# Project Audit (Round 3) — 잔여 범위: 보안·데이터 정합성·빌드/도구

- 대상: K-Dash E1001 펌웨어 전체 (1·2차 수정분 포함)
- 관점: 1차(기능·런타임)·2차(성능·동작)에서 다루지 않은 영역 — 설정 포털 보안, 비밀 취급,
  데이터 정합성(날짜·달력), 공급망/빌드 도구(CA 핀·CI)
- 감사일: 2026-12-02, 코드 수정 포함. 반증된 항목은 제외한다.
- 검증: 네이티브 C++ 166/166 PASS, 호스트 208 passed·3 skipped, 펌웨어 빌드 SUCCESS.

## 1. Executive Summary

새로 발견된 보안 결함은 없다. 포털 인증(CSRF·Host/Origin·세션·잠금), 비밀 로그 차단,
백업 비밀 제외, NVS 원자 저장 등 기존 설계가 코드와 일치함을 확인했다.
확정된 문제는 2건으로, 모두 수정했다.

1. [SEC-001] 관심종목 중복 정책이 입력 경로마다 다름 — 텍스트 경로는 중복을 전혀 검사하지 않아
   중복 종목의 API 호출이 매 패스 반복됨 (Low/Confirmed). 단일 검사 지점으로 통일.
2. [SUP-001] 핀된 TLS 루트 CA의 만료·제거를 감시하는 테스트가 없음 (Low/Confirmed).
   `host/tests/test_ca_bundle.py` 신설 + CI에 `cryptography` 의존성 추가.

반증되어 제외한 후보: UART/로그 비밀 노출(전부 redacted 라벨), 쿠키 플래그(Secure는 평문 HTTP라
의도적 제외), 세션 고정(로그인 시 CSRF 재발급), DNS 리바인딩(POST는 Origin 검사, GET은 읽기 전용),
공장초기화 후 RTC 토큰 잔류(위협 모델 밖: 플래시 덤프에 RTC RAM 미포함, 키 없이는 토큰 단독 사용 불가),
HTTP keep-alive(2차에서 제외済), AP 비밀번호 엔트로피(31^12 ≈ 2^59, 주석 정확).

## 2. Coverage

- 확인: `PortalHandler::Handle` 전체 라우트(CSRF 일괄 검사·세션·잠금·백업/가져오기/초기화),
  `SetupPortal`(토큰·이스케이프·검증), `RequestGuard`, `SettingsBackup`(수출입 검증),
  `SettingsStore::ParseWatchlist`, `SettingsLoader`(redacted 로그), `ResetOwned`,
  `Freshness`(Howard Hinnant 날짜 수학), `EximParser`, CA 번들·생성 스크립트·CI 파이프라인.
- CodeGraph `explore` 2회 + 원문 정독. 로그 60여 건의 비밀 포함 여부를 전수 대조.

## 3. 확정 이슈 및 수정

### [SEC-001] 관심종목 중복 검사가 입력 경로마다 다름

- **위치:** `src/storage/SettingsStore.cpp`(`ParseWatchlist`),
  `src/provision/PortalHandler.cpp`(행 편집기), `src/provision/SettingsBackup.cpp`(가져오기)
- **우선순위:** Low / **신뢰도:** Confirmed
- **문제:** 행 편집기는 같은 종목 거부, 가져오기는 앞 6자리 기준 거부, 레거시 텍스트 필드는
  검사 없음. 텍스트 경로로 "005930,005930"을 저장하면 매 패스 같은 종목을 2번 조회하고
  화면에도 중복 행이 표시된다(요청·전력 낭비).
- **수정:** 정책을 "(종목, 시장) 쌍 중복 거부"로 통일하고, 검사를 `ParseWatchlist` 단일 지점으로
  모았다. 다른 시장의 같은 종목(KRX/NXT)은 시세가 다르므로 허용한다 — 기존 행 편집기가 이미
  허용하던 동작과 일치한다. 가져오기의 별도 사전 검사는 삭제했다.
- **호환성 판단:** 기존 테스트 1건이 구 정책(가져오기에서 KRX+NXT 거부)을 고정하고 있어,
  의도된 정책 변경으로 판단하고 테스트를 새 정책에 맞게 갱신했다(정확 쌍 중복 2건은 여전히 거부,
  교차 시장은 허용 성공 케이스 추가).
- **회귀 테스트:** `test_watchlist_pair_duplicates`(파서+가져오기),
  `test_watchlist_row_editor_allows_cross_market`(행 편집기 완화 고정),
  기존 `test_backup_export_import_roundtrip_and_rejects`·`test_lan_watchlist_row_editor` 갱신.

### [SUP-001] 핀된 TLS 루트 CA 만료·제거 감시 없음

- **위치:** `src/net/CaBundle.h`(2026-11-02 생성), `tools/gen_ca_bundle.py`, `bitbucket-pipelines.yml`
- **우선순위:** Low / **신뢰도:** Confirmed
- **문제:** 서버가 루트를 교체하거나 Mozilla가 루트를 제거하면 TLS가 닫힘 실패한다.
  `--verify` 재생성 절차는 있으나, 만료 임박·제거를 자동으로 알리는 장치가 없었다.
- **수정:** `host/tests/test_ca_bundle.py` 신설 — (1) 핀된 인증서가 자체서명 CA이며 만료 365일
  이상 남았는지, (2) DER 지문이 현행 certifi 번들에 존재하는지. CI `pip install`에
  `cryptography`를 추가해 게이트가 실제로 동작하게 했다.
- **확인값:** 3개 루트 모두 유효 CA이며 만료 여유 충족, 모두 현행 Mozilla 번들에 존재.
- **회귀 테스트:** 위 2개 테스트(208 passed에 포함).

## 4. 반증 기록(수정하지 않음)

- 로그 비밀 노출: `KDASH_LOG` 60여 건 전수 대조 — URL·토큰·키 로그 없음. 설정 로그는 라벨만 출력.
- 쿠키: `HttpOnly; SameSite=Strict; Path=/; Max-Age` — 평문 HTTP라 `Secure` 제외는 정확.
- NVS/플래시: 설정 단일 암호화 없이 저장되나 위협 모델 문서가 명시적으로 범위를 한정함.
- 공장초기화: 설정 슬롯 덮어쓰기 + 런타임/달력 키 삭제 확인. RTC RAM 토큰은 전원 차단 시 소멸,
  live-RAM 공격은 위협 모델 밖.
- 날짜 수학: civil 알고리즘 + 경계 테스트 존재. `KstToUtc(·,24,0)` 자정 처리는 산술적으로 정확.
- CI 게이트(pytest·mutation·soak·preview·sanitizer·native·firmware)는 전부 문서대로 존재하고 동작.

## 5. Test Recommendations (잔여)

- 실기: 포털 침투 시도(잠금·만료·위조 Origin), 장기간 NVS 쓰기 카운터 추이, 서버 루트 교체 시
  `--verify` 재생성 절차 동작. 코드 변경 없이 검증 계획으로 처리한다.

## 6. Final Assessment

- **Security Posture:** Good — 인증·검증·비밀 취급이 위협 모델과 일치하고, 잔여 경로(중복 종목)가 정리됐다.
- **Data Correctness:** Good — 날짜·시장·유효기간 판정이 테스트로 고정되어 있다.
- **Supply Chain:** Acceptable — CA 감시가 신설됐고, 루트 교체 시 재생성 절차가 문서화되어 있다.
- **Test Confidence:** Good — 네이티브 166·호스트 208 통과, 펌웨어 빌드 성공.
