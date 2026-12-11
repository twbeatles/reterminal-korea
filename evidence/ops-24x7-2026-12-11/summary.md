# Phase Progress Report — 24/7 운영 하드닝 (OPS-01~12)

- 날짜·시간(KST): 2026-12-11
- 작업 계기/티켓: docs/22_24X7_OPERATIONS_HARDENING.md (사용자 지시로 전 티켓 구현 착수)
- 커밋 SHA / 공식 기반 commit: 작업 전 `0f3a288` (ADR 0035 반영) / Seeed `8d97d891` (고정)
- 작업 환경(OS/PlatformIO/보드 패키지 버전): Windows, PlatformIO (esp32 Arduino), certifi 2026.11.20
- 기기 연결 여부 및 모델 확인: 미연결 (빌드·호스트 검증만 수행, 실기 검증 BLOCKED_HW)
- API 키 접근(어떤 키를 어디에 넣었는지): 키 입력 없음. 기존 개인 설정 헤더 사용 안 함.

## 구현 내용

- 변경 파일: src/net(CaBundle, HttpTransport, NetHealth 신설), src/power(CyclePlanner, RtcPersistence), src/app(Coordinator, Fetcher, CycleRunner, CalendarRefresh), src/drivers(CrashReport·CrashSummary 신설, EspClockSync), src/ui(RefreshPolicy, FramePresenter, ViewModel), src/util(DailyStats 신설), src/provision(OpsStatus 신설, PortalRunner), src/storage(RuntimeStore), src/main, tools(gen_ca_bundle, soak_report), host/tests 3종, test_native 13종 추가, ADR 0036~0040, docs/12 한 줄.
- 변경 목적: P0 두 건(루트 교체·안전 모드 고착) 해소 + P1/P2 관측·만료·복구 항목 구현. OTA(OPS-12)·자가 재시작(OPS-11)은 결정 사항으로만 기록.
- 기존 기능 영향: 상태 코덱·NVS 스키마·파티션 불변. `tls_consec`·`auth_expired`·`net_health`는 휘발성(RTC/NVS 미기록). 결합 CA 번들 유지(호환).

## 재현 가능한 증거

| 구분 | 명령/방법 | 결과 (PASS/FAIL/NOT_RUN) | 검증 단계 (Host/Build/Hardware/LiveAPI) | 증거 경로 |
|---|---|---|---|---|
| Native tests | python tools/run_native_tests.py | PASS (178 Tests 0 Failures) | Host | 세션 로그 |
| Host pytest | python -m pytest host/tests -q | PASS (214 passed, 3 skipped) | Host | 세션 로그 |
| Mutation | python tools/mutation_check.py | PASS | Host | 세션 로그 |
| Stack | python tools/check_stack_usage.py | PASS (failures: []) | Host | 세션 로그 |
| E1001 build | pio run -e reterminal_e1001 | PASS (RAM 24.0%, Flash 60.3%, firmware.bin 생성) | Build | 세션 로그 |
| Soak S0~S4 | P0 이미지로 24h→72h→7일 수집 | NOT_RUN (BLOCKED_HW) | Hardware | - |
| Live verify | python tools/gen_ca_bundle.py --verify | NOT_RUN (네트워크 수동 실행 항목) | LiveAPI | docs/22 §7 달력 |

## 독립 검증·보안

- 범위/포맷/비율 기준 Oracle: test_ca_bundle(호스트별 2+ 루트·신뢰제거 1년 경보), test_expiry_watch(절기표 13개월 선행·fixture 신선도), test_soak_trend(합성 로그 표기).
- Mutation 테스트 결과: GATE PASSED (2/2 KILLED).
- 자격증명 노출 검사 범위/결과: 신규 UART 줄(tls:/crash:/safe_mode:/net:/stats:/auth:)은 호스트·PC·원인코드만 기록, URL 쿼리·키·토큰 미포함. detector 기존 테스트 4종 PASS.
- 상용 API 출처와 기대값 검증: certifi 2026.11.20에서 9개 루트 실재 확인. 실체인 검사는 수동 `--verify`로 분리.

## 미완성·블로커

- BLOCKED_HW: 실기 soak 전 단계, WAN 차단 시험, 코어덤프 실생성·삭제, 충전 전류, 배터리 72h, 잔상 100회.
- BLOCKED_CREDENTIALS: 없음.
- BLOCKED_NETWORK: `--verify` 실체인 확인 미실행(2027-01-15/03-01/04-01 달력으로 예약).
- 기존 이슈 (재현/회피): 펌웨어 빌드 1차 실패(`size_t` 미선언, ResultCodes.h에 `<stddef.h>` 추가 후 재빌드 중).

## 게이트 판정

- 이번 단계 목표 PASS/FAIL/PARTIAL: PARTIAL (코드·호스트·게이트·Build 완료, Hardware 미확정).
- 다음 단계에서 해야 할 일: pio 빌드 성공 확인 → S0 30분 스모크 → S1 24h 수집(`--trend` 포함) → 달력대로 체인 재확인.
- 장기 데이터 제공자라면 표시되는 예상 신호: largest 하루 기울기·연속 TLS·no_internet·ntp_stale이 stats/trend에 먼저 나타난다.
