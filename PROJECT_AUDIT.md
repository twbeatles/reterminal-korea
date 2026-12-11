# Project Audit — K-Dash E1001 (종합 감사 보고서)

- 대상: Seeed reTerminal E1001 전용 펌웨어 (ESP32-S3, 800×480 ePaper, Arduino/PlatformIO)
- 감사일: 2026-12-11 (정적 코드 감사, 실기 검증 없음)
- 감사 기준: 작업 트리 직접 정독 (커밋 `0f3a288` 이후 미커밋 변경 포함 상태)
- 원칙: 제품 코드 수정 없음. 본 보고서는 `PROJECT_AUDIT.md` 1개 파일로만 작성한다.
  기존 `PROJECT_AUDIT.md`(2026-12-02 작성)와 `PROJECT_AUDIT_ROUND3.md`, `PROJECT_AUDIT_PERF.md`는
  별도 세션의 산출물이며 본 보고서가 대체한다.
- 선행 감사 ref 상태: 호출자가 전달한 prior result 6건이 모두 결과 저장소 오류
  (`result storage is unavailable`, `result index unavailable`)로 본문을 수신하지 못했고,
  `reads[]`도 비어 있어 선행 감사 본문을 재사용하지 못했다. 아래 내용은 본 세션의 직접 확인에만 근거한다.

## 1. Executive Summary

전체 상태: 핵심 경로(설정 이중 슬롯 저장, HTTPS 인증서 고정, 인증 차단·재시도 정책, 와치독·안전모드)는
방어적으로 설계되어 있다. 과거 감사에서 지적된 가장 큰 두 가지(루프 내 연쇄 `RunCycle` 실행,
Wi-Fi 링크 실패 시 재시도 예산 소모)는 현재 작업 트리에서 해소된 것으로 확인된다.
`PassArbiter`가 한 `loop()` 패스당 `RunCycle`을 최대 1회로 제한하고,
`MarkLinkDown`이 링크 실패를 서버 재시도 예산과 분리한다.

확정(Confirmed)된 제품 코드 결함은 이번 감사에서 새로 발견하지 못했다.
잔여 리스크 1건(Likely, 심각도 Low): 단일 `RunCycle` 자체가 여전히 Wi-Fi 연결 대기
최대 20초와 패스 예산 60초를 소모하므로, USB 상시 운용에서 버튼·LAN 포털 응답이
최대 수십 초 지연될 수 있다. 크래시나 데이터 손상으로 이어지는 경로는 아니다.

데이터 손상/유실 가능성: 낮다. 설정·런타임·달력 저장은 이중 슬롯과 read-back 검증으로 보호된다
(코드 구조상 확인, 이번 세션에서 저장 모듈 원문은 일부만 정독했으므로 단정은 Coverage 한계에 기록한다).

가장 먼저 고칠 3개는 [9. Final Assessment](#9-final-assessment)에 정리했다.

## 2. Project Understanding

### 목적

서버·PC 없이 E1001 단독으로 동작하는 한국어 전자잉크 대시보드.
기상청·에어코리아·수출입은행·금융위원회·한국투자증권 공공 API를 기기에서 직접 호출해
생활/시장/달력/기기 4개 화면을 표시한다. 금융은 읽기 전용 시세만 다루고,
주문·계좌·자동매매는 금지된다(`AGENTS.md`).

### 주요 진입점

- `src/main.cpp` — `setup()`: 로그, 와치독 시작, RTC 리셋 추적, NVS 로드,
  `boot::LoadSettings`, `power::RestoreRuntime`, USB 전원 시 Wi-Fi 선행 연결,
  `app::RunCycle(FirstBoot)`. `loop()`: 와치독 급식 → 충전 상태 확인 →
  `MaintainWifi` → 버튼 처리 → LAN 포털 틱 → 자동 화면 순환 → 30초 주기 타이머 패스.
  한 패스당 `RunCycle` 최대 1회(`PassArbiter`, `src/app/PassArbiter.h`)가 현재 구조이다.
- `src/app/CycleRunner.cpp` — `RunCycle(reason, event, ...)`: `PlanCycle` →
  (필요시) 포털 → 센서 → Wi-Fi/NTP → `RunFetchPass` → 달력 갱신 → 렌더 →
  체크포인트 → (배터리) Deep Sleep. 패스 예산 `kCycleWorkMs = 60000`(`CycleRunner.cpp:16`).

### 핵심 모듈

- `src/app/`: `Coordinator`(스케줄/백오프/게이트), `Fetcher`(공급자별 HTTP 호출),
  `CycleRunner`, `CalendarRefresh`, `EspCyclePlatform`, `PageRotation`, `SymbolBatch`,
  `RequestBudget`, `PassArbiter`.
- `src/providers/`: KMA/에어코리아/EXIM/금융위/KIS 파서, `ProviderJson`,
  `ResultCodes`, `MarketSession`, `HolidayService`.
- `src/storage/`: `SettingsCodec`, `SlotStore`(이중 슬롯), `RuntimeStore`,
  `CalendarStore`, `NvsStorage`, `SettingsBackup`은 `src/provision/`에 위치.
- `src/provision/`: `PortalHandler`, `PortalAuth`(6자리 페어링 코드·세션),
  `RequestGuard`, `PortalServer_esp32`(AP/LAN 서버), `SettingsBackup`(비밀 제외).
- `src/power/`: `CyclePlanner`, `RtcPersistence`, `SleepController`,
  `ChargeProtection`, `BatteryPolicy`.
- `src/net/`: `HttpTransport`(CA 고정 TLS), `BodyReader`, `WifiConnector`,
  `WifiSupervisor`, `NetHealth`, `NetPolicy`.
- `src/drivers/`, `src/ui/`, `src/domain/`, `src/util/`, `src/boot/`, `include/`.

### 데이터 저장 방식 (코드 구조상 파악, 원문 일부만 정독)

- 설정: NVS 단일 네임스페이스 이중 슬롯 + 스키마 버전 + read-back 검증
  (기존 감사와 `PortalRunner.cpp`의 `RestartAfterConfig` 흐름으로 확인).
- 런타임 스냅샷: 체크포인트 + 쓰기 상한, 달력: 연도별 공휴일표와 TTL.
- 휘발 상태(RTC NOINIT RAM): 렌더 CRC, KIS 토큰 등. 전원 차단 시 소멸한다.

### 외부 의존성

- 공공 API 6종(data.go.kr 4종 + 수출입은행 + KIS)과 NTP. 모두 HTTPS(CA 번들 고정,
  리다이렉트 금지). 플랫폼 `espressif32@8.0.0` 고정, ArduinoJson 7.4.3
  (`platformio.ini`에서 확인).

## 3. Audit Coverage & Limitations

### 실제 확인한 모듈 (원문 정독)

- `src/main.cpp` 전체 (`setup`/`loop`, 229~322행의 패스 중재 구조 포함).
- `src/app/PassArbiter.h` 전체 (단일 사이클/패스 게이트).
- `src/app/Coordinator.cpp` 1~300행 (스케줄·`MarkResult`·`MarkLinkDown`·`MarkNetworkUnavailable`).
- `src/net/WifiConnector.cpp` 1~80행 (`ConnectWifi` 블로킹 대기와 와치독 급식).
- `src/net/HttpTransport.cpp` 1~139행 (TLS 고정, 타임아웃, `body_` 널 가드).
- `src/provision/PortalRunner.h` 전체 및 `PortalRunner.cpp` 1~100행 (LAN/AP 포털 구조).
- `platformio.ini`, `manifest.json`, `README.md`, `AGENTS.md` 전체.
- `PROJECT_AUDIT.md`(구 보고서), `PROJECT_AUDIT_ROUND3.md` 전체 (기준선 비교용).

### 사용한 도구

- `muse.read_file` 원문 정독과 `muse.search` 심볼·상수 추적만 사용했다.
- CodeGraph: 저장소 루트에 `.codegraph/` 디렉터리가 존재함은 확인했으나,
  본 에이전트에 CodeGraph 호출 수단이 부여되지 않아 사용하지 못했다.
  호출 관계는 원문 정독으로 수동 추적했다.
- `git log`/`git status`로 기준선(HEAD `0f3a288`)과 작업 트리 상태를 확인했다.

### 수행한 테스트

- 없음. 감사 세션(본 보고서 초판 작성 시)에서는 빌드·`pytest`·네이티브 테스트를 실행하지 않았다.
  아래에 인용하는 테스트 수(예: 구 보고서의 206 passed)는 선행 기록의 인용이며
  감사 세션의 실행 결과가 아니다.
  단, 후속 수정 작업에서 [ISSUE-A1] 회귀 테스트 2건을 추가하고
  `tools/run_native_tests.py`로 전체 180 PASS를 확인했다(4장·8장 참조).

### 미확인 영역

- 실기(E1001) 동작 일체: Deep Sleep·버튼 깨우기·배터리 곡선·패널 갱신과 잔상,
  실제 공공 API 응답(키 없음), 실제 브라우저 LAN 포털 E2E, 장시간 운용.
  `README.md`의 실기 검증 현황 표도 동일 영역을 미검증으로 명시한다.
- 저장 모듈 원문(`SlotStore`·`RuntimeStore`·`SettingsCodec` 전체)과
  포털 보안 모듈 원문(`PortalAuth`·`RequestGuard`·`SettingsBackup` 전체)은
  이번 세션에서 정독하지 못했으므로, 해당 영역의 확정 판정은 내리지 않는다.
- 작업 트리가 미커밋 변경 상태이므로(아래 참조), 본 보고서의 행 번호 인용은
  감사 시점 작업 트리 기준이며 커밋 고정 기준이 아니다.

## 4. Findings

이번 감사에서 새로 확정(Confirmed)한 제품 코드 결함은 없다.
아래 [ISSUE-A1] 1건은 정적 확인에 근거한 잔여 리스크(Likely)이며, 수를 늘리지 않기 위해
가설성 후보는 5장에 분리했다. 구 보고서의 ISSUE-001/002는 해소 확인으로만 기록한다.

### [ISSUE-A1] 단일 `RunCycle` 블로킹에 의한 USB 상시 운용 입력 지연 (잔여)

- **위치:** `src/main.cpp` (`loop()` 229~322행), `src/app/PassArbiter.h` 전체,
  `src/net/WifiConnector.cpp` 56~78행, `src/net/WifiSupervisor.h:20`,
  `src/app/CycleRunner.cpp:16`
- **심각도:** Low / **우선순위:** Medium / **신뢰도:** Likely
- **문제:** `PassArbiter`로 한 패스당 `RunCycle`이 최대 1회로 제한되지만,
  단일 `RunCycle` 자체는 Wi-Fi 연결 대기 최대 20초(`kWifiAttemptTimeoutMs = 20u * 1000u`)와
  패스 예산 60초(`kCycleWorkMs = 60000`)를 소모할 수 있다.
  이 동안 버튼 디코더 폴링과 LAN 포털 틱이 다음 패스로 이연되므로,
  USB 상시 운용에서 버튼·포털 응답이 최대 수십 초 지연될 수 있다.
- **발생 조건:** USB 전원 상태에서 갱신 패스 실행 중 버튼 입력이나 LAN 포털 요청이 겹칠 때.
  배터리 상태는 사이클 종료 후 Deep Sleep하므로 해당하지 않는다.
- **실제 영향:** 와치독 리셋은 아니다. `ConnectWifi` 대기 루프가 `wdt::Feed()`로 급식되고
  (`WifiConnector.cpp:63~66`), `RunCycle` 내부도 하트비트를 유지한다(기존 설계).
  영향은 체감 응답 지연에 한정되며, 기기 멈춤으로 오인될 수 있다.
- **코드 근거:**
  - `PassArbiter::ServeIf`는 패스당 첫 번째 발화 트리거에만 사이클을 허용한다
    (`PassArbiter.h:23~28`). 연쇄 실행은 막히지만 단일 실행 시간 자체는 줄이지 않는다.
  - `ConnectWifi`는 `WL_CONNECTED`까지 최대 20초 블로킹 대기한다
    (`WifiConnector.cpp:63`, 상수 `WifiSupervisor.h:20`).
  - 30초 타이머·자동 순환·버튼·LAN 틱이 모두 같은 중재를 거치므로(`main.cpp` 254~320행),
    패스 예산을 다 쓰는 사이클 직후의 입력은 다음 패스로 밀린다.
- **반증 검토·보호 장치:** 와치독 보호는 유지된다(대기 루프 내 `Feed`, 90초급 타임아웃 대비 20초 상한).
  `g_arbiter.Available()` 검사로 LAN 틱의 side-effect 평가를 건너뛰어
  액션 유실 없이 이연한다(`main.cpp` 270행 주석). 즉 안전성 장치는 있고, 남은 것은 지연 상한 문제이다.
- **호출 관계·영향 범위:** `loop()` → `PassArbiter` → `RunCycle` → `ConnectWifi`/`RunFetchPass`/`Render`.
  영향 모듈: 버튼 디코더(`ButtonDecoder`), LAN 포털(`TickLanPortal`), 자동 순환(`DecideRotation`).
- **권장 수정 방향:** 단일 사이클의 블로킹 구간을 분할한다. 예: (a) `ConnectWifi` 20초 대기를
  패스 여러 회에 나누는 비동기 재시도(상태 기계화), 또는 (b) 패스 예산 초과 전에 렌더·체크포인트를
  먼저 처리하고 잔여 fetch를 다음 패스로 넘기는 예산 내 선처리. (a)가 근본적이나 변경 범위가 크고,
  (b)는 렌더 우선 보장이라 작게 시작할 수 있다. 어느 쪽이든 동작 변경이므로 실기 타이밍 측정이 전제이다.
- **회귀 테스트:** Host 단위 테스트 — 가짜 `ICyclePlatform`으로 20초 연결 지연을 시뮬레이션하고
  버튼 이벤트가 유실 없이 다음 패스에서 처리되는지 확인한다. 통합 테스트 — 60초 예산 소진 패스 중
  LAN 틱 액션이 손실되지 않는지 확인한다.
  두 테스트 모두 `test_native/test_audit_20261211.inc`에 작성됐다
  (`test_a1_long_connect_cycle_bounded_and_button_resumes`,
  `test_a1_skipped_portal_poll_loses_no_refresh_action`).
  `loop()` 본체는 Arduino 전용이라 Host에서 실행할 수 없어, 실제 부품(디코더·
  중재자·포털 액션 큐·오케스트레이터)을 두 패스 시나리오로 엮어 검증한다.
  2026-12-11 `tools/run_native_tests.py` 실행: 180개 전부 PASS(신규 2건 포함).

### 해소 확인 (구 보고서 대비, Finding 수에 포함하지 않음)

- **구 ISSUE-001 (연쇄 `RunCycle` 실행): 해소.** `loop()`의 4개 트리거(버튼/LAN/순환/타이머)가
  모두 `g_arbiter.ServeIf`/`Available()`을 거치며(`main.cpp` 231, 254, 270~271, 279, 303, 315행),
  `PassArbiter.h` 2~14행 주석이 ISSUE-001을 명시적으로 인용한다.
  구 보고서가 기술한 순차 `if` 연쇄 구조는 현재 코드에 존재하지 않는다.
- **구 ISSUE-002 (링크 실패 시 재시도 예산 소모): 해소.** `MarkNetworkUnavailable`은
  `MarkLinkDown`만 호출하고(`Coordinator.cpp:288~294`), `MarkLinkDown`은
  `attempts`/`retry_after_utc`를 건드리지 않고 `last_attempt_utc`와 `last_outcome`만 갱신한다
  (279~286행 주석: "without spending the server retry budget").
- **구 부수 지적 (ConnectWifi 대기 중 와치독 미급식): 해소.** 현재 대기 루프는 매 반복마다
  `wdt::Feed()`한다(`WifiConnector.cpp:64`).

## 5. Potential Functional Gaps

확인(Confirmed)·가능성 높음(Likely)·가설(Hypothesis)을 구분한다.
가설은 수정 근거로 삼지 않는다.

- **확인 — 실기 미검증 영역이 제품 주장의 일부를 뒷받침하지 못함:**
  Deep Sleep·버튼 깨우기 반복, 배터리 소비 전류·사용 시간, 80% SOC 교정과 차단 전류 계측,
  USB 24h/72h/7일 연속 운용, 저온 화질, 수면 중 대기 전류, 빠른 차분 갱신의 장시간 잔상.
  `README.md` 실기 검증 현황이 스스로 미검증으로 표기하므로 문서와 일치하는 확인된 갭이다.
- **가능성 높음 — 감사 기준선 미고정:** 약 20개 파일의 미커밋 변경 상태에서 감사했으므로,
  본 보고서의 결론과 릴리스 산출물의 일치가 보장되지 않는다. 커밋 고정 후
  변경분(`Coordinator`, `CycleRunner`, `Fetcher`, `CaBundle.h` 등)에 대한 차분 재확인이 필요하다.
- **가설 — LAN 포털 Wi-Fi 전환 20초 무응답(구 ISSUE-003):** 본 세션에서
  `PortalServer_esp32.cpp`·`TickLanPortal` 본문을 정독하지 못해 상태 불명이다.
  구 보고서의 Low/Confirmed 판정을 그대로 인용하지 않으며, 재확인 전까지 가설로 둔다.
- **가설 — 그 외 타이밍·전력·패널 물리 특성:** 정적 감사이므로 수치 주장은 모두 미검증 가설이다.

## 6. Documentation Mismatches

- **[DOC-1] 구 `PROJECT_AUDIT.md`(2026-12-02)의 ISSUE-001/002 기술이 현재 코드와 불일치한다.**
  구 보고서는 `loop()` 연쇄 실행과 `MarkNetworkUnavailable`의 예산 소모를 현재 문제로 기술하지만,
  작업 트리의 `PassArbiter`와 `MarkLinkDown` 분리는 이미 이를 해소한다.
  본 보고서 4장의 해소 확인으로 대체하며, 본 파일을 정본으로 한다.
  구 보고서 전문은 작업 트리에서 본 파일에 덮어써졌으므로, 이력은 git 기록
  (`git show HEAD:PROJECT_AUDIT.md`, 커밋 `0f3a288` 이전)으로 확인한다.
- **[DOC-2] 인용 주의:** 구 보고서의 "Host 테스트 206 passed" 등은 본 세션 실행 결과가 아니므로
  현재 상태의 증거로 인용해서는 안 된다. 본 세션은 테스트를 실행하지 않았다(3장 참조).
- 그 외 `README.md`의 기능 설명·미검증 표기·위협 모델 인용은 코드와 모순되는 점을
  이번 샘플 범위에서 발견하지 못했다. (전체 문서 대조는 미수행이므로 단정하지 않는다.)

## 7. Recommended Fix Plan

순서는 의존 관계 기준이며, 난이도는 코드 변경 범위 기준이다.

- **즉시 (릴리스 전, 난이도 낮음):**
  1. 작업 트리 커밋 고정 또는 변경분 분리 후 감사 기준선 확정 (본 보고서의 전제 조건).
     의존: 모든 후속 판단의 전제. 난이도: 낮음(판단만 필요).
  2. 구 감사 파일 정본 정리: 본 보고서를 정본으로 명시하고 구 파일에 superseded 표기 추가.
     의존: (1) 이후. 난이도: 낮음.
- **안정성 (다음 안정화 주기, 난이도 중간):**
  3. [ISSUE-A1] 단일 사이클 블로킹 분할 — 먼저 실기 타이밍 측정(버튼→반응 시간, 패스 소요 분포),
     그 다음 렌더 우선 처리(b)부터 적용하고, 필요하면 Wi-Fi 재시도 상태 기계화(a)로 확대.
     의존: 실기 측정 장비. 난이도: 중간.
- **구조 (중기, 난이도 높음):**
  4. `loop()` 스케줄의 명시적 우선순위 문서화(버튼 > LAN > 순환 > 타이머)와
     Host 테스트 가능 구조 유지(`PassArbiter` 단위 테스트 추가).
     의존: (3)의 측정 결과. 난이도: 중간~높음(테스트 설계 포함).

하지 않을 것: 가설 항목(5장의 LAN 전환 무응답 등)을 측정 없이 수정하지 않는다.
Speculative 수정은 잔상을 만들 뿐이다.

## 8. Test Recommendations

- **Host 테스트(우선):** [ISSUE-A1] 회귀 테스트 2건 작성 완료 —
  (a) 20초 연결 지연 시뮬레이션에서 버튼 이벤트 무손실,
  (b) 60초 예산 소진 패스에서 LAN 틱 액션 무손실.
  `test_native/test_audit_20261211.inc`, 2026-12-11 전체 180 PASS.
- **네이티브 테스트:** `test_native/` Unity 스위트를 커밋 고정 후 1회 전체 실행.
  본 세션 미실행(Arduino 툴체인 다운로드 필요).
- **실기 검증 (필수, 순서대로):**
  1. USB 상시 운용에서 버튼→화면 반응 시간 측정(갱신 패스 중첩 조건 포함).
  2. Wi-Fi 단절→복구 시 공급자별 재개 시각 측정(`MarkLinkDown` 분리 효과 확인).
  3. LAN 포털 E2E(페어링 코드·잠금·타임아웃)와 Wi-Fi 전환 중 무응답 시간 측정.
  4. Deep Sleep·배터리 곡선·패널 잔상은 기존 미검증 항목(`README.md` 표)대로 별도 계획 수립.
- **게이트 제안:** 릴리스 전 `git status` clean + Host/네이티브 전체 통과 +
  실기 타이밍 1~3항 기록을 증거로 첨부한다.

## 9. Final Assessment

가장 먼저 고칠 3개:

1. **감사 기준선 고정 (프로세스):** 미커밋 약 20개 파일 상태를 커밋·분리하고,
   본 보고서 인용 행 번호를 고정 커밋 기준으로 다시 확정한다.
   이유: 코드가 이미 고쳐져 있는데 기준선이 흔들리면 모든 판정이 무효화된다.
2. **[ISSUE-A1] 단일 사이클 블로킹 분할 착수 (제품):** 실기 타이밍 측정부터 시작하고,
   렌더 우선 처리부터 작게 적용한다.
   이유: 남은 유일한 Likely 리스크이며 체감 품질을 직접 좌우한다.
3. **[ISSUE-A1] 회귀 테스트 2건 추가 (테스트):** 완료.
   버튼 무손실·LAN 액션 무손실 테스트를 Host 스위트에 고정했다
   (`test_native/test_audit_20261211.inc`, 2026-12-11 전체 180 PASS).
   남은 일은 실기 타이밍 측정(8장 순서 1~3항)이다.

종합 판정: **조건부 양호.** 제품 코드의 확정 결함은 발견되지 않았고 과거 지적 2건은
해소 확인됐다. 다만 (a) 테스트를 실행하지 않았고, (b) 저장·포털 보안 모듈 원문을
다 읽지 못했으며, (c) 기준선이 미커밋 상태이므로, 본 보고서는 릴리스 승인 근거가 아니라
다음 단계(기준선 고정 → 테스트 실행 → 실기 측정)의 출발점으로 사용해야 한다.


### 감사 기준선 주의 (Confirmed)

- `git status`에서 약 20개 파일이 수정 상태로 확인된다
  (`Coordinator.cpp/.h`, `main.cpp`, `CycleRunner.cpp`, `Fetcher.cpp/.h`,
  `HttpTransport.cpp`, `CaBundle.h`, `CyclePlanner.cpp/.h` 등).
  따라서 본 감사는 HEAD 커밋이 아니라 미커밋 포함 작업 트리를 대상으로 하며,
  릴리스 판정은 커밋 고정 후 다시 해야 한다.
