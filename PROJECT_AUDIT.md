# Project Audit — K-Dash E1001

- 대상: Seeed reTerminal E1001 전용 펌웨어 (ESP32-S3, 800×480 ePaper, Arduino/PlatformIO)
- 감사일: 2026-12-02 (런타임 검증은 Host 빌드 기준, 실기 검증 불가)
- 원칙: 코드 수정 없음. 반증된 문제는 제외하고, 근거 있는 문제만 기록한다.
- 참고: 저장소에 2026-11-16자 감사 파일이 이미 있었으나, 본 문서는 이번 세션의 독립 감사 결과로 새로 작성한다.

## 1. Executive Summary

전체 상태: 펌웨어 핵심 경로(설정 저장, NVS 이중 슬롯, 인증서 고정 HTTPS, 인증 차단/재시도 정책, 와치독/안전모드)는 방어적으로 설계되어 있다.
Host 테스트 206개가 통과한다(`PYTEST_DISABLE_PLUGIN_AUTOLOAD=1 python -m pytest host/tests -q` → `206 passed, 3 skipped`).
데이터 손상/유실로 직결되는 결함은 발견되지 않았다. 단, 단일 스레드 `loop()`에서 전체 갱신 사이클이 연속 실행되는 구조 때문에
USB 전원 상태에서 버튼·포털 응답이 길게 지연되는 점이 가장 현실적인 사용성 리스크다.

가장 중요한 문제 3개:

1. [ISSUE-001] `loop()` 내 `RunCycle` 연쇄 호출 — 버튼/포털 응답이 최대 수십 초 지연된다 (Medium/Confirmed).
2. [ISSUE-002] Wi-Fi 장애 시 모든 due 공급자에 `ProviderError`를 기록해 재시도 예산을 소모한다 (Medium/Confirmed).
3. [ISSUE-003] LAN 포털의 Wi-Fi 전환 테스트 20초 동안 HTTP 서버가 무응답이다 (Low/Confirmed).

데이터 손상/유실 가능성: 낮다. 설정·런타임·캘린더 저장은 이중 슬롯 + read-back 검증 + 일일 쓰기 상한(48회/30분 스로틀)으로 보호된다.
가장 먼저 수정할 영역: `src/main.cpp`의 `loop()` 스케줄링(연쇄 `RunCycle` 호출 구조)과 `MarkNetworkUnavailable`의 링크-실패/서버-실패 구분이다.

## 2. Project Understanding

### 프로젝트 목적

서버·PC 없이 E1001 단독으로 동작하는 한국어 전자잉크 대시보드. 기상청·에어코리아·수출입은행·금융위원회·한국투자증권 공공 API를
기기에서 직접 호출해 생활/시장/달력/기기 4개 화면을 표시한다. 금융은 읽기 전용 시세만 다루고, 주문·계좌·자동매매는 금지된다(AGENTS.md).

### 주요 entrypoint

- `src/main.cpp` — `setup()`: 로그, 와치독(`wdt::Begin`, 90초), RTC 리셋 추적, NVS 로드, `boot::LoadSettings`,
  `power::RestoreRuntime`, Wi-Fi 선행 연결(USB), `app::RunCycle(FirstBoot)`.
  `loop()`: 와치독 급식 → 충전 상태 확인 → `MaintainWifi` → 버튼 처리 → LAN 포털 틱 → 자동 화면 순환 → 30초 주기 타이머 패스.
- `src/app/CycleRunner.cpp` — `RunCycle(reason, event, ...)`: `PlanCycle` → (필요시) 포털 → 센서 → Wi-Fi/NTP → `RunFetchPass`
  → 달력 갱신 → 렌더 → 체크포인트 → (배터리) Deep Sleep. 전체 패스 예산 `kCycleWorkMs = 60초`.

### 핵심 모듈

- `src/app/`: `Coordinator`(스케줄/백오프/게이트), `Fetcher`(공급자별 HTTP 호출), `CycleRunner`, `CalendarRefresh`,
  `EspCyclePlatform`(보드 어댑터), `PageRotation`, `SymbolBatch`, `RequestBudget`.
- `src/providers/`: KMA/에어코리아/EXIM/금융위/KIS 파서 + `ProviderJson`(ArduinoJson 필터 파싱) + `ResultCodes`(API 내부 코드 판정).
- `src/storage/`: `SettingsCodec`(버전별 스키마 v2~v5 + 의미 검증), `SlotStore`(이중 슬롯 + generation + CRC),
  `RuntimeStore`(체크포인트, 일 48회 상한), `CalendarStore`, `NvsStorage`(Preferences 래퍼).
- `src/provision/`: `PortalHandler`(폼 검증/저장), `PortalAuth`(6자리 페어링 코드 + 세션), `RequestGuard`(Host/Origin 검사),
  `PortalServer_esp32`(요청 크기 제한 + AP/LAN 서버), `SettingsBackup`(비밀 제외 백업).
- `src/power/`: `CyclePlanner`(안전모드/저전력/포털 진입 결정), `RtcPersistence`(RTC NOINIT 복원), `SleepController`,
  `ChargeProtection`, `BatteryPolicy`.
- `src/net/`: `HttpTransport`(CA 고정 TLS, 단일 시도, 15초 타임아웃, 64KB 상한), `BodyReader`(bounded chunked 리더),
  `WifiSupervisor`(재연결 백오프), `NetPolicy`(허용 호스트).
- `include/`: `Config.h`(상수·기본값), `IHttpClient`/`IStorage`/`IClock` 등 포트 인터페이스(Host 테스트 가능 구조).

### 데이터 저장 방식

- 설정: NVS 단일 네임스페이스 `kdash`, 키 `set.a/.b/.meta` 이중 슬롯 + 스키마 버전 + `SaveSettingsVerified` read-back 검증.
- 런타임 스냅샷: `run.a/.b/.meta`, CRC + 지문(데이터 관련 설정 변경 시 무효화) + 30분 스로틀 + 일 48회 상한.
- 달력: `cal.a/.b/.meta`, 연도별 공휴일표, 28일 TTL.
- 휘발 상태(RTC NOINIT RAM): 렌더 CRC, KIS 토큰(플래시 미기록), 재시도 마감. 전원 차단 시 소멸한다.

### 외부 의존성

- 공공 API 6종(data.go.kr 4종 + 수출입은행 + KIS) + NTP. 모두 HTTPS(CA 번들 고정, 리다이렉트 금지, 인증서 검증 우회 없음).
- KIS 토큰: 발급 1분 1회 제한을 65초 가드로 준수, 토큰 무효 시 패스당 1회 재발급.
- 플랫폼: `espressif32@8.0.0` 고정, ArduinoJson 7.4.3, 보드 `seeed_xiao_esp32s3`.

### 핵심 실행 흐름

```text
버튼/타이머/부팅
  → main.loop → app::RunCycle → power::PlanCycle(안전/저전력/포털/주기 판단)
  → (포털) portal::OpenPortal → 설정 검증 → Wi-Fi 시험 → SaveSettingsVerified → 재부팅
  → (갱신) net::ConnectWifi → NTP 동기화 → app::RunFetchPass(공급자별 DueProviders)
  → MarkResult(성공/인증차단24h/쿼터자정/429/백오프) → 달력 갱신 → ui::RenderSnapshot
  → power::CheckpointRuntime(검증된 시계일 때만) → (배터리) esp_deep_sleep_start
```

## 3. Audit Coverage & Limitations

### 실제 확인한 주요 모듈

- 진입/스케줄: `src/main.cpp` 전체, `src/app/CycleRunner.cpp`, `src/power/CyclePlanner.cpp`, `src/app/Coordinator.cpp` 전체.
- 네트워크: `src/net/HttpTransport.cpp`, `src/net/BodyReader.cpp`, `src/net/WifiConnector.cpp`,
  `src/net/WifiSupervisor.h`, `src/app/Fetcher.cpp` 전체(KMA/대기/EXIM/FSC/KIS 경로).
- 저장: `src/storage/SettingsCodec.cpp`, `SlotStore.cpp`, `RuntimeStore.cpp`, `NvsStorage.cpp`, `src/power/RtcPersistence.cpp`.
- 포털/보안: `src/provision/PortalHandler.cpp`(HandleSave 전체), `PortalAuth.cpp`, `SetupPortal.cpp`(CSRF/이스케이프),
  `RequestGuard.cpp`, `PortalServer.cpp`(헤더 검사 + `SaveSettingsVerified`), `PortalServer_esp32.cpp`(AP/LAN 경로 전체),
  `SettingsBackup.cpp`(일부).
- 전원: `src/power/SleepController.cpp`, `ChargeProtection.cpp`, `src/drivers/Watchdog.cpp`.
- 설정 검증: `src/storage/SettingsStore.cpp`(대부분), `include/Config.h`(상수).

### CodeGraph로 분석한 호출 관계

- `main setup/loop → Coordinator/CycleRunner` (entrypoint·호출자 추적).
- `RunCycle → Fetcher → providers` (갱신 패스).
- `CacheEncode/Decode`, `SlotStore::Write/Read` (영속 계층).
- `PortalAuth::TryLogin/SessionValid/Tick`, `SetupPortal::CheckCsrfToken/IssueCsrfToken/EscapeHtml/ValidateField` (포털 보안).
- `WifiSupervisor/MaintainWifi/ConnectWifi`, `HttpTransport/BodyReader`, `PlanCycle/Sleep`, `RtcState/KisSession`,
  `HandleSave/ValidateWatchItem`, `Watchdog`, `CheckPortalHeaders/SettingsBackup`, `MarkResult/auth_blocked` 등
  총 15회 `codegraph explore` 실행. 네이티브 테스트 파일(`test_native/`)은 인덱스에서 호출자 추적이 되어
  기존 회귀 테스트 존재 여부를 호출 범위에서 함께 확인했다.

### 실행한 테스트

- `host/tests` 전체: `206 passed, 3 skipped` (30.82초). 주의: 기본 실행은 환경의 `pytestqt` 플러그인 DLL 오류로
  인터프리터가 중단되므로, `PYTEST_DISABLE_PLUGIN_AUTOLOAD=1`을 설정하고 실행했다. 테스트 자체의 실패가 아니다.
- `test_native/`(C++ Unity/PIO): 빌드에 Arduino 툴체인 다운로드가 필요해 실행하지 않았다. 실행했다고 쓰지 않는다.

### 확인하지 못한 환경/외부 서비스

- 실기(E1001) 동작, Deep Sleep·버튼 깨우기·배터리 곡선·패널 갱신, 실제 공공 API 응답(키 없음), 실제 브라우저 LAN 포털 E2E,
  microSD/장시간 운용. 문서(`docs/12_COVERAGE_AND_GAPS.md`)도 동일 영역을 미검증으로 명시한다.

### CodeGraph 또는 분석상의 한계

- CodeGraph 인덱스에 `test/` 픽스처·일부 심볼(`kBodyMaxBytes` 등 상수)이 잡히지 않아, 해당 값은 `Select-String`으로 직접 확인했다.
- 한글 주석이 포함된 파일은 터미널 인코딩 문제로 일부 깨져 보이나, `muse.read_file`로 원문을 재확인했다.
- 정적 분석이므로 타이밍·전력·패널 물리 특성은 코드 상수와 문서 증거에 의존한다.

## 4. High-Risk Issues

### [ISSUE-001] `loop()` 한 패스에서 전체 `RunCycle`이 최대 4회 연속 실행되어 입력 응답이 지연된다

- **위치:** `src/main.cpp` (`loop()` 198~260행), `src/app/CycleRunner.cpp` (`kCycleWorkMs = 60000`)
- **우선순위:** Medium
- **신뢰도:** Confirmed
- **문제:** 버튼 처리(204행), LAN 포털 틱(213행), 자동 순환(250행), 30초 타이머(255행)가 `if` 연쇄로 배치되어,
  한 `loop()` 패스에서 조건이 겹치면 전체 갱신 사이클이 여러 번 연속 실행된다. 각 `RunCycle`은
  패스 예산 60초 + Wi-Fi 연결 대기 최대 20초(`kWifiAttemptTimeoutMs`)를 소모할 수 있어, 겹침이 발생하면
  다음 버튼·포털 폴링까지 수십 초에서 최대 2분 가까이 지연된다.
- **발생 조건:** USB 전원 상태에서 갱신 패스 실행 중 버튼을 누르거나, 타이머 만료와 버튼이 겹칠 때. 배터리 상태는
  사이클 종료 후 Deep Sleep하므로 해당하지 않는다.
- **영향:** 와치독 리셋은 아니다(`Heartbeat()`가 패스 중간에 급식한다). 그러나 버튼 무응답·포털 무응답으로 체감되며,
  사용자는 기기 멈춤으로 오인할 수 있다. 자동 순환+타이머가 겹치는 USB 상시 운용에서 재현 가능성이 있다.
- **근거:** `src/main.cpp` 198~260행의 순차 `if` 구조, `CycleRunner.cpp:11`의 60초 예산,
  `WifiSupervisor.h:20`의 20초 연결 타임아웃. `ConnectWifi`의 20초 블로킹 루프(`WifiConnector.cpp:62`)는
  와치독을 급식하지 않지만 90초(`Watchdog.h:9`) 이내라 리셋은 발생하지 않는다.
- **반증 확인:** 와치독 보호는 `EspCyclePlatform::Heartbeat`→`wdt::Feed`로 되어 있어 크래시 경로는 막힌다.
  그러나 입력 지연 자체를 막는 장치는 없다(패스 중 버튼 폴링이 멈춘다). `g_suppress_buttons`는 부팅 직후 억제용일 뿐이다.
- **호출/영향 범위:** `loop()` → `RunCycle` (버튼/LAN/순환/타이머 4개 호출점) → `ConnectWifi`/`RunFetchPass`/`Render`.
  영향 모듈: 버튼 디코더, LAN 포털(`TickLanPortal`), 자동 순환(`DecideRotation`).
- **권장 수정 방향:** 한 `loop()` 패스당 `RunCycle`을 최대 1회로 제한(예: 버튼→LAN→순환→타이머 우선순위 중 첫 번째만 실행하고
  나머지는 다음 패스로 이연), 또는 장시간 블로킹 구간(`ConnectWifi` 대기, 패스 예산) 중간에 버튼 폴링을 삽입한다.
- **필요한 회귀 테스트:** Host 단위 테스트 — 가짜 `ICyclePlatform`으로 버튼 이벤트와 타이머 만료를 동시에 발생시키고,
  한 패스당 `RunCycle` 실행 횟수가 1회인지 확인한다. 통합 테스트 — 60초 예산을 소진하는 패스 중 버튼 입력이 다음 패스에서
  누락 없이 처리되는지 확인한다.

### [ISSUE-002] Wi-Fi 링크 실패가 공급자별 재시도 예산을 소모해 링크 복구 후 갱신이 지연된다

- **위치:** `src/app/Coordinator.cpp` (`MarkNetworkUnavailable`, 262~268행), `MarkResult` (185~228행)
- **우선순위:** Medium
- **신뢰도:** Confirmed
- **문제:** `RunCycle`에서 Wi-Fi 연결에 실패하면(`CycleRunner.cpp:72~73`), 그 시점에 due였던 모든 공급자에
  `Outcome::ProviderError`를 기록한다. 이는 서버 오류와 동일한 경로로 `attempts`를 증가시키고 백오프
  (`BackoffSec`→예산 소진 시 정상 주기 대기)를 설정한다. 링크 장애는 공급자 상태와 무관한데도 공급자별 재시도 예산을
  깎아먹어, 링크가 복구된 뒤에도 백오프가 끝날 때까지 갱신이 미뤄진다.
- **발생 조건:** USB 전원에서 Wi-Fi가 끊긴 채 갱신 주기가 도래할 때. 공유기 재부팅·전파 음영 등 일상적인 조건이다.
- **영향:** 복구 후 첫 갱신이 최대 한 주기(+백오프) 늦어진다. 데이터 손실은 아니다(기존 캐시 유지 + `오래된 정보` 표시).
- **근거:** `MarkNetworkUnavailable`은 `DueProviders` 결과를 그대로 `ProviderError`로 기록하며 링크 실패 전용 분기가 없다.
  `MarkResult`의 `default` 분기(219~227행)가 이를 재시도 예산 소모로 처리한다.
- **반증 확인:** `RetryAllowed`·`RateLimitDelaySec` 등 서버 보호 장치는 있으나, 링크 실패를 구분하지 않으므로 이 문제를
  막지 못한다. `auth_blocked`(24시간)와 달리 이 경로는 자동 회복되므로 심각도는 Medium으로 한정한다.
- **호출/영향 범위:** `CycleRunner` → `MarkNetworkUnavailable` → 전체 공급자(`KmaNow`~`KisPrice`)의 `ProviderStatus`.
  `NextAttemptUtc`의 `retry_after_utc` 게이트(161행)가 복구 후 호출 시점을 늦춘다.
- **권장 수정 방향:** 링크 실패는 `attempts`를 증가시키지 않고 `last_attempt_utc`만 갱신하는 별도 결과(또는 `retry_after_utc`를
  짧은 고정값으로 설정)로 기록한다. 서버 오류 백오프와 분리한다.
- **필요한 회귀 테스트:** 단위 테스트 — Wi-Fi 실패를 3회 연속 발생시킨 뒤 링크 복구 시 다음 패스에서 즉시 재시도되는지,
  `attempts`가 증가하지 않는지 확인한다. 경계 테스트 — 일부 공급자만 due인 상태에서 다른 공급자의 백오프가 오염되지 않는지 확인한다.

### [ISSUE-003] LAN 포털 Wi-Fi 전환 테스트 20초 동안 HTTP 서버가 무응답이다

- **위치:** `src/provision/PortalServer_esp32.cpp` (`SwitchWifiTest`, 228~234행)
- **우선순위:** Low
- **신뢰도:** Confirmed
- **문제:** LAN 경로에서 새 Wi-Fi 저장 시 `m.server->close()` 후 20초 블로킹 접속 시험을 수행한다. 이 루프는 와치독만
  급식하고 서버를 폴링하지 않으므로, 포털이 20초간 무응답이고 사용자가 취소할 수 없다. AP 경로의 `ConnectTest`(121~131행)는
  같은 상황에서 `server.Poll()`을 호출해 닫힘 요청을 처리하므로 동작이 불일치한다.
- **발생 조건:** LAN 포털에서 SSID/비밀번호를 바꿔 저장할 때(특히 잘못된 비밀번호 입력 시 20초 전부 소모).
- **영향:** 브라우저에는 이미 응답이 나간 상태라 데이터 측면 영향은 없다. 실패 시 이전 Wi-Fi로 복귀하는 로직(332~349행)이 있어
  복구는 자동이다. 체감상 20초 멈춤 + 취소 불가에 그치므로 Low로 평가한다.
- **근거:** `SwitchWifiTest` 루프에 `Poll()` 호출이 없고, `ConnectTest` 루프에는 `server.Poll()`이 있다.
- **반증 확인:** 와치독(급식 있음), 이전 설정 복귀, 창 만료(`Tick`은 millis 기준으로 사후 평가) 모두 동작하므로
  무한 고착·설정 유실 경로는 없다.
- **호출/영향 범위:** `LanPortal::Poll` → `SwitchWifiTest`. 영향은 LAN 포털 세션에 국한되며 NVS·런타임 캐시에 닿지 않는다.
- **권장 수정 방향:** AP 경로와 동일하게 시험 루프에서 `m.server->Poll()`을 호출하고, 핸들러 종료 요청 시 시험을 중단한다.
- **필요한 회귀 테스트:** Host 테스트 불가 영역(ESP 전용)이므로 실기 테스트 — 틀린 비밀번호 저장 후 5초 내 포털 닫기 요청이
  반영되는지, 이전 Wi-Fi로 복귀하는지 확인한다.

## 5. Potential Functional Gaps

- **Confirmed Gap — 24절기표 유효기간(2026~2028).** `src/domain/SolarTerms.cpp`는 2026~2028 캡처 데이터로 생성되며,
  범위 밖 연도에 대한 계산 폴백이 없다(`SolarTerms.h:19` 주석 "out of range" 시 빈 문자열). 2029년 이후 달력의 절기
  표시·D-day가 동작하지 않는다. README에 "2026~2028 내장"으로 명시되어 있어 숨겨진 버그는 아니나, 만료 시 펌웨어
  업데이트가 필요한 시간 폭탄이다. → 절기 계산식 내장 또는 설정 포털/NVS를 통한 절기표 갱신 경로가 필요하다.
- **Likely Gap — KIS 토큰 1024바이트 상한.** `KisSession::token[1024]`를 초과하는 토큰은 잘라 쓰지 않고
  `ProviderError`로 처리한다(`ProviderJson.cpp:370`). 현재 KIS 토큰 길이에선 동작하나, 발급사 형식 변경 시
  전 종목 조회가 멈춘다. 토큰 길이 상한 초과를 별도 로그/상태로 구분하면 진단이 쉬워진다.
- **추정 — 실기 장기 운용 검증 미완.** Deep Sleep 전류·배터리 수명·80% 충전 교정·100회 wake·USB 24h/72h/7일 등은
  `BLOCKED_HW`로 남아 있다(`docs/12_COVERAGE_AND_GAPS.md`). 코드상 보호 로직은 있으나 실측 근거가 없다.
  현재 버그로 표현하지 않는다.
- **추정 — LAN 포털 실제 브라우저 E2E 미검증.** Host 보안 테스트(`test_ui_security.py` 등)는 통과하나,
  문서상 "포털 로그아웃 이후 실제 브라우저 E2E"는 미확인으로 명시되어 있다. Host/Origin 검사·CSRF·세션 만료 로직은
  코드상 견고하다(`RequestGuard.cpp`, `PortalAuth.cpp` 상수시간 비교).

## 6. Documentation Mismatches

코드와 문서를 대조한 결과, 수치 주장은 모두 코드와 일치한다. 불일치로 볼 만한 항목은 없다.

- 수동 새로고침 120초 쿨다운 → `Coordinator.h:24` `kForceMinGapSec = 120`. 일치.
- 포털 10분 자동 종료 → `PortalAuth.h:16` `kPairCodeTtlSec = 600`. 일치.
- 5회 실패 시 5분 잠금 → `kPairMaxFails = 5`, `kPairLockSec = 300`. 일치.
- 실내 측정 USB 5분/배터리 15분 → `CycleRunner.cpp:56` 300/900초. 일치.
- 90초 먹통 감시 → `Watchdog.h:9` 90초. 3회 연속 크래시 안전모드 → `CyclePlanner.cpp:16`. 일치.
- 개발용 명령(`tools/run_native_tests.py`, `tools/check_public_repo.py`, `scripts/ci_local.ps1`) → 모두 존재. 일치.
- 지원 기기(E1001 전용, E1002/1003 미지원) → `platformio.ini`(보드 고정) 및 AGENTS.md와 일치.

## 7. Recommended Fix Plan

### Phase 1 — Immediate

- [ISSUE-001] `loop()` 패스당 `RunCycle` 1회 제한(또는 블로킹 구간 버튼 폴링). 입력 무응답이 가장 체감되는 경로다.
- [ISSUE-002] 링크 실패와 서버 실패의 재시도 예산 분리. 일상적인 공유기 재부팅 시 복구 지연을 줄인다.

### Phase 2 — Stability

- [ISSUE-003] LAN `SwitchWifiTest` 루프에 서버 폴링 + 취소 처리(AP 경로와 통일).
- 24절기표 만료 대응 설계(계산식 또는 갱신 경로). 당장 동작에는 영향 없으나 유효기간이 정해져 있다.
- KIS 토큰 상한 초과 시 별도 상태 구분(진단 용이성).

### Phase 3 — Structural

- `test_native/` 실행 환경 문서화(툴체인 필요)와 CI 분리 — 현재 Host 테스트만으로 커버되며 C++ 테스트는 로컬 실행 근거가 없다.
- 실기 `BLOCKED_HW` 항목 해소(전류·수명·장시간 운용) — 코드 변경 없이 검증 계획으로 처리한다.

실제 코드는 수정하지 않는다.

## 8. Test Recommendations

- **Unit — 단일 패스 `RunCycle` 횟수:** 가짜 플랫폼에서 버튼+타이머 동시 발생 시 `RunCycle` 호출 1회 + 나머지 이연을 확인한다.
  기대 결과: 두 번째 트리거는 유실 없이 다음 패스에서 처리된다.
- **Unit — 링크 실패 비소모:** `MarkNetworkUnavailable` 호출 후 `attempts` 불변 + 다음 패스 즉시 재시도를 확인한다.
  기대 결과: 서버 오류 백오프(`BackoffSec`)와 무관하게 링크 복구 즉시 갱신한다.
- **Integration — 저장 경로:** 유효/무효 폼 입력 조합(빈 비밀=유지, 삭제 체크, 위도만 입력, 중복 종목)에 대해
  `HandleSave`가 200 오류를 반환하고 NVS가 변경되지 않음을 확인한다. 성공 시 `SaveSettingsVerified` read-back 일치를 확인한다.
- **Integration — 이중 슬롯 복구:** `run.a` 손상(CRC 불일치) 후 `run.b`에서 복원되고, 양쪽 손상 시 빈 스냅샷으로 부팅됨을 확인한다.
- **End-to-End(Host) — 전체 패스:** `DueProviders`→`RunFetchPass`→`Checkpoint` 흐름에서 시계 미검증 시 HTTPS 호출이
  0회임을 확인한다(현재 코드상 보장됨).
- **Concurrency — 토큰 경합:** 토큰 만료와 4종목 조회가 겹칠 때 토큰 발급이 패스당 1회를 초과하지 않는지 확인한다.
- **Regression — 파서:** `test/fixtures/`의 NODATA/결측(`-`)/XML 오류/쿼터 초과 케이스가 기존대로 `NoData`/`AuthError`/
  `QuotaExceeded`로 분류되는지 유지한다(Host 206 테스트에 포함됨).
- **Platform-specific(실기) —** LAN Wi-Fi 오입력 후 20초 이내 취소·복귀([ISSUE-003]), 버튼 연타 시 1회만 처리,
  배터리 저전압 시 포털 진입 차단(`low_battery_mode`), 2029년 절기 표시(현재 미지원 확인용).

## 9. Final Assessment

- **Functional Correctness:** Acceptable — 핵심 갱신·저장·검증 경로가 올바르고 Host 테스트가 뒷받침한다. 입력 지연 1건이 감점 요인이다.
- **Runtime Stability:** Acceptable — 와치독/안전모드/예산 상한이 갖춰져 있으나, 단일 스레드 연쇄 실행이 응답성을 제한한다.
- **Data Integrity:** Good — 이중 슬롯 + CRC + read-back + 쓰기 상한 + 지문 무효화가 일관되게 적용된다.
- **Error Resilience:** Good — 공급자별 auth 차단(24h)/쿼터(자정+10분)/429/백오프가 구분되어 있고, 실패가 캐시를 덮지 않는다.
- **Cross-platform Robustness:** Needs Work — 실기 검증이 `BLOCKED_HW`로 남아 있고, C++ 네이티브 테스트를 이 환경에서 실행하지 못했다.
- **Test Confidence:** Acceptable — Host 206 통과 + 픽스처 기반 파서 회귀가 있으나, ESP 전용 경로(포털 서버·수면·렌더)는 모의 수준이다.

**실제로 먼저 수정할 문제 3개:** [ISSUE-001] 연쇄 `RunCycle` 제한, [ISSUE-002] 링크 실패 예산 분리,
[ISSUE-003] LAN Wi-Fi 시험 중 서버 폴링. 그 다음으로 24절기표 만료 대응을 설계한다.
