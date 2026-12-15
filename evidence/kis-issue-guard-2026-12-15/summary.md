# Phase Progress Report — KIS 발급 가드 NVS 영속 (실기 검증 포함)

- 날짜·시간(KST): 2026-12-15
- 작업 단계/티켓: KIS tokenP 403(EGW00133) 재발·수정·실기 검증
- 커밋 SHA / 공식 기반 commit: `9750b68` (origin/main 푸시됨) / Seeed `8d97d891` (고정)
- 작업 환경(OS/PlatformIO/보드 패키지 버전): Windows, PlatformIO, espressif32@8.0.0
- 기기 연결 여부 및 모델 확인: 연결됨, COM15 (USB-SERIAL CH340), ESP32-S3, `board=e1001`
- API 실키 접근(키 자체 절대 쓰지 말 것): 기존 외부 개인 헤더 사용, 값 미출력

## 구현 내용

- 변경 파일: src/app/Fetcher.h·Fetcher.cpp (가드 상수·Seed/Note), src/app/CycleRunner.cpp (시도 시 NVS 기록), src/main.cpp (부팅 시 시드), test_native/test_kis_issue_guard.inc + test_core.cpp (회귀 2건), docs/adr/0041, docs/12
- 변경 목적: POWERON 리셋이 RAM/RTC 세션을 지워 65초 발급 가드가 무력화되던 결함 수정. 발급 *시도 시각*만 NVS 키 `kis.issue`에 보관한다. 토큰 자체는 영속화하지 않는다
- 기존 기능 영향: 가드 임계값·분류·백오프 불변. RTC v2/NVS 런타임 스키마 불변. 오래된 스탬프의 최악 영향은 65초 이내 발급 연기 1회

## 재현 가능한 증거

| 구분 | 명령/방법 | 결과 (PASS/FAIL/NOT_RUN) | 검증 단계 (Host/Build/Hardware/LiveAPI) | 증거 경로 |
|---|---|---|---|---|
| 결함 재현 | python tools/run_native_tests.py (수정 전) | FAIL 1건 (`Expected 0 Was 1`, 두 번째 tokenP 발송) | Host | 세션 로그 |
| Native tests | python tools/run_native_tests.py (수정 후) | PASS (182 Tests 0 Failures) | Host | 세션 로그 |
| Host pytest | python -m pytest host/tests -q | PASS (214 passed, 3 skipped) | Host | 세션 로그 |
| Mutation | python tools/mutation_check.py | PASSED (2/2 KILLED) | Host | 세션 로그 |
| Soak/sanitizer/preview | 각 스크립트 | PASS / redacts OK / 재생성됨 | Host | 세션 로그 |
| E1001 build | pio run -e reterminal_e1001 / fast_dev | PASS 2건 (RAM 24.0%, Flash 60.3%) | Build | 세션 로그 |
| 공개 저장소 검사 | python tools/check_public_repo.py | source_scan_pass true | Host | 세션 로그 |
| E1001 flash | pio run -e reterminal_e1001_fast_dev -t upload --upload-port COM15 | SUCCESS (전 구간 Hash verified) | Hardware | 세션 로그 |
| E1001 smoke | UART 115200 부팅 로그 | PASS (아래) | Hardware | 아래 요약 |
| Live API | 실키 probe | NOT_RUN (필요 없음, 기존 골든·실기 로그로 판정) | - | - |
| Sleep/wake | 장시간 관찰 | NOT_RUN (다음 단계) | - | - |

부팅 로그 요약: `kdash boot fw=1.0.0 board=e1001`, `reset_guard: boots=1 crashes=0`, `KDASH_PRIVATE_BUILD|END`, `kis: issue guard seeded from nvs` (신규 시드 동작), `config: source=dev`, `wifi: connected rssi=-43`, RTC+NTP verified, `fetch: provider=3 OK`, `fetch: provider=6 outcome=RATE_LIMITED http=0 requests=0` (가드가 요청 0건으로 억제, 구 코드면 tokenP 발송되던 자리), 스냅샷 전 항목 VALID, `display: page=0 ok=1`, `health ... wifi=1`.

## 독립 검증 및 보안

- 단위/포맷/환율 기준일 Oracle: 기존 골든(kis_token_one_per_minute 등) 그대로 PASS, 신규 경계(손상 레코드·max 병합) 추가
- Mutation 테스트 결과: GATE PASSED
- 자격증명 유출 검사 범위/결과: test_sec01 전체 스캔 + check_public_repo PASS. 신규 로그 줄은 정적 문구이며 값 미포함. NVS 키 `kis.issue`는 epoch 초 8바이트로 비밀 아님
- 사용한 API 출처와 기준일 검증: KIS 403 EGW00133 분류는 ADR 0003 D3·골든과 일치. 실응답 추가 probe 없음

## 미완료/블로커

- BLOCKED_HW: 없음 (이번 단계). 장시간 자연 재부팅·배터리 절전 관찰은 기존 장기 과제 그대로
- BLOCKED_CREDENTIALS: 없음
- BLOCKED_NETWORK: 없음
- 기타 이슈 (재현/회피책): 재현은 네이티브 테스트가 고정. 실기에서 65초 내 연속 재부팅을 일부러 일으키는 주입 시험은 하지 않았다

## 게이트 판정

- 이번 단계 목표 PASS/FAIL/PARTIAL: PASS (코드·테스트·게이트·Build·실기 부팅 검증 완료)
- 다음 단계에서 해야 할 일: 장중(09:00~15:30) 자연 갱신에서 `provider=6 outcome=OK` 확인, 다음 재부팅 때 시드 로그 1줄 유지 확인
- 실기 없이 성공이라고 표시하지 않은 항목: 장시간 안정성·절전 (NOT_RUN으로 둠)
