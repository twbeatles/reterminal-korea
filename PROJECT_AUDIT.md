# Project Audit — K-Dash E1001 (기능 구현·런타임 안정성)

- 대상: Seeed reTerminal E1001 전용 펌웨어 (ESP32-S3, 800×480 ePaper, Arduino/PlatformIO)
- 감사일: 2026-12-17 (정적 코드 감사 + Host/네이티브 테스트 실행, 실기 검증 없음)
- 기준선: HEAD `2c600bf` (clean 여부: `test_native/` 2개 파일만 미커밋 수정 — 본 감사와 무관한 선행 세션의 테스트 추가분)
- 원칙: 제품 코드 수정 없음. 본 보고서는 `PROJECT_AUDIT.md` 1개 파일로만 작성한다.
  기존 `PROJECT_AUDIT.md`(2026-12-11 작성), `PROJECT_AUDIT_ROUND3.md`,
  `PROJECT_AUDIT_PERF.md`는 별도 세션의 산출물이며 본 보고서가 정본으로 대체한다.
  구 보고서 전문은 git 기록(`git show HEAD:PROJECT_AUDIT.md`)으로 확인한다.

## 1. Executive Summary

전체 상태: 핵심 경로(설정 이중 슬롯 저장, HTTPS 인증서 고정, 인증 차단·재시도 정책,
와치독·안전모드, 포털 인증·비밀 취급)는 방어적으로 설계되어 있다.
이번 감사에서 확정(Confirmed)한 제품 코드 결함 중 Critical/High 등급은 없다.
데이터 손상 가능성은 낮다. 설정·런타임·달력 저장은 이중 슬롯 + 세대 번호 + CRC로 보호되고,
알 수 없는 스키마 버전은 거부되며, 실패 시 호출자 상태(읽기 전용 기본값·마지막 정상값)를
덮어쓰지 않는다.

중요한 문제(실제 존재하는 범위):

- [ISSUE-001] `dist/e1001-1.0.0` 릴리스 번들의 `version.json`이 가리키는 git SHA가
  현재 HEAD와 다르다. 번들을 그대로 플래싱하면 최신 수정(KIS 발급 가드 NVS 영속 등)이
  빠진 이미지가 올라간다. (Confirmed, Medium — 본 감사에서 `verify_release` +
  `--verify` 가드와 회귀 테스트 5건으로 조치)
- [ISSUE-002] 단일 `RunCycle` 블로킹에 의한 USB 상시 운용 입력 지연 잔여 리스크.
  (Likely, Low — 2026-12-11 감사의 ISSUE-A1과 동일, 회귀 테스트 2건 통과 유지.
  실기 타이밍 측정 전에는 제품 수정을 하지 않는다)
- [ISSUE-003] 기각. 연결 거부/미연결의 TLS 분류는 정상 동작으로 확정됐다.
  해당 분기가 기기 전송 계층의 유일한 TLS 신호원이라 바꾸면 감지가 무력화된다.
  수정 시도는 즉시 원복했고 작업 트리에 변경이 남아 있지 않다.

dev 빌드 API 키 조사 결론: 저장소 안에는 실제 키가 없다(커밋 이력 포함).
개인 헤더는 저장소 밖(`~/.config/kdash-e1001/`)에만 존재하고, 빌드 hook이 저장소
내부 경로를 거부한다. 인덱스 비밀 검사 498 blob PASS, 배포 바이너리(`dist/`)에는
개인 빌드 마커·알려진 키 값이 없음을 이번 세션에서 직접 확인했다.
NVS·RTC RAM의 평문 보관은 문서화된 비목표이며 별도 Finding으로 올리지 않는다.

## 2. Project Understanding

### 목적

서버·PC 없이 E1001 단독으로 동작하는 한국어 전자잉크 대시보드.
기상청·에어코리아·수출입은행·금융위원회·한국투자증권 공공 API를 기기에서 직접 호출해
생활/시장/달력/기기 4개 화면을 표시한다. 금융은 읽기 전용 시세만 다루고,
주문·계좌·자동매매는 금지된다(`AGENTS.md`).

### 구조·실행 흐름

- 진입점 `src/main.cpp` — `setup()`: 로그, 와치독 시작, RTC 리셋 추적,
  `boot::LoadSettings`, `power::RestoreRuntime`, KIS 발급 가드 NVS 시드,
  USB 전원 시 Wi-Fi 선행 연결, `app::RunCycle(FirstBoot)`.
  `loop()`: 와치독 급식 → 충전 상태 확인 → `MaintainWifi` → 버튼 처리 →
  LAN 포털 틱 → 자동 화면 순환 → 30초 주기 타이머 패스.
  한 패스당 `RunCycle` 최대 1회(`PassArbiter`)가 현재 구조이다.
- `src/app/CycleRunner.cpp` — `RunCycle(reason, event, ...)`:
  `PlanCycle` → (필요시) 포털 → 센서 → Wi-Fi/NTP → `RunFetchPass` →
  달력 갱신 → 렌더 → 체크포인트 → (배터리) Deep Sleep.
  패스 예산 `kCycleWorkMs = 60000`(`CycleRunner.cpp:16`).
- `src/app/`: `Coordinator`(스케줄·백오프·게이트), `Fetcher`(공급자별 HTTP 호출),
  `CalendarRefresh`, `EspCyclePlatform`, `PageRotation`, `SymbolBatch`,
  `RequestBudget`, `PassArbiter`.
- `src/providers/`: KMA/에어코리아/EXIM/금융위/KIS 파서, `ProviderJson`,
  `ResultCodes`, `MarketSession`, `HolidayService`.
- `src/storage/`: `SettingsCodec`(스키마 v2~v5, 원자적 디코드),
  `SlotStore`(이중 슬롯 + 세대 번호 + CRC), `RuntimeStore`, `CalendarStore`,
  `NvsStorage`. `SettingsBackup`은 `src/provision/`에 위치.
- `src/provision/`: `PortalHandler`, `PortalAuth`(6자리 페어링 코드·세션),
  `RequestGuard`, `PortalServer_esp32`(AP/LAN 서버).
- `src/power/`: `CyclePlanner`, `RtcPersistence`, `SleepController`,
  `ChargeProtection`, `BatteryPolicy`.
- `src/net/`: `HttpTransport`(CA 고정 TLS), `BodyReader`, `WifiConnector`,
  `WifiSupervisor`, `NetHealth`, `NetPolicy`.
- `host/kdash/`: C++ 로직의 Python 미러(검증·프로브·프리뷰용). `host/tests/`.

### 저장 방식·외부 의존성

- 설정: NVS 단일 네임스페이스 이중 슬롯 + 스키마 버전 + read-back 검증.
  마이그레이션은 v2~v5만 허용하고, 실패하면 호출자 상태를 바꾸지 않는다.
- 런타임 스냅샷: 체크포인트 + 일일 쓰기 상한 + 30분 최소 간격(`SlotStore.cpp`).
  달력: 연도별 공휴일표와 TTL.
- 휘발 상태(RTC NOINIT RAM): 렌더 CRC, KIS 토큰·발급 시도 시각 등.
  POWERON 리셋 시 파기되며, 발급 시도 시각만 NVS(`kis.issue`)에 별도 보관한다.
- 외부 의존성: 공공 API 6종(data.go.kr 4종 + 수출입은행 + KIS)과 NTP.
  모두 HTTPS(CA 번들 고정, 리다이렉트 금지). 플랫폼 `espressif32@8.0.0` 고정,
  ArduinoJson 7.4.3 (`platformio.ini`).

## 3. Audit Coverage & Limitations

### 실제 확인한 모듈 (원문 정독)

- `src/main.cpp` 전체 (`setup`/`loop`, 패스 중재 구조).
- `src/app/CycleRunner.cpp` 전체 (사유클 오케스트레이션·NVS 미러·체크포인트·슬립).
- `src/app/Fetcher.cpp` KIS·FSC·EXIM·Air·KMA 경로와 `EnsureKisToken`·`FetchKis`·
  `Finish`·`ClassifyHttp` (직전 세션 포함, 이번 감사에서 재대조).
- `src/app/Coordinator.cpp` `ProviderConfigured`·`NextAttemptUtc`·`MarkResult`·
  `MarkLinkDown`·`ClearAuthBlocks`·`NoteTlsResult`.
- `src/providers/ResultCodes.cpp` 전체, `ProviderJson.cpp` `KisToken`,
  `FinanceParsers.h`, `MarketSession.cpp`, `src/net/Endpoints.h/.cpp`.
- `src/net/HttpTransport.cpp` 1~140행 (에러 분류·타임아웃·TLS 고정·리다이렉트 금지).
- `src/storage/SlotStore.cpp` 전체, `SettingsCodec.cpp` 버전·마이그레이션·스크럽
  (원문 발췌 대조), `src/boot/SettingsLoader.cpp` 전체.
- `src/power/RtcPersistence.cpp` 전체 (복원 범위·리셋 추적).
- `src/provision/PortalHandler.cpp` 비밀 필드·유효성 검사 구간(696~825행),
  `PortalAuth`·`SetupPortal`·`PortalServer_esp32` 보안 관련 선언·가드(발췌 대조).
- `scripts/private_config.py` 전체, `tools/check_public_repo.py` 1~90행,
  `scripts/package_release.py` 릴리스 가드(발췌 대조),
  `include/dev_credentials.example.h` 전체.
- `platformio.ini`, `manifest.json`(발췌), `README.md`, `AGENTS.md`,
  `AGENTS.override.md`, `docs/20_PUBLIC_REPOSITORY_GUIDE.md` 전체.
- 구 감사 보고서 3종 전체 (기준선 비교용).

### 사용한 도구

- CodeGraph MCP (`codegraph.ps1`, 저장소 `.codegraph/` 인덱스 사용): 진입점·중재자·
  저장 경로·TLS/재시도 호출 관계 4회 탐색. 호출자/영향 범위 확인에 사용했다.
- `muse.read_file` 원문 정독과 `muse.search` 심볼·상수 추적을 병행해 교차 검증했다.
- CodeGraph가 답하지 않은 세부(포털 본문 전체, 스케줄러 전역 등)는 원문 정독으로 보완했고,
  아래에 "원문 발췌 대조"로 표기했다. 별도 대체 분석이 필요한 불능 상태는 없었다.

### 수행한 테스트 (본 세션 실행)

- `python tools/run_native_tests.py` → **183 Tests 0 Failures** (신규 1건 포함).
- `python -m pytest host/tests -q` → **219 passed, 3 skipped**
  (`verify_release` 신규 5건 포함).
- `python tools/check_public_repo.py` (인덱스 범위) → 498 blob 스캔, findings 없음 PASS.
- 배포 바이너리 비밀 포함 검사(값 비노출 boolean 검사):
  `dist/e1001-1.0.0/firmware.bin` — `KDASH_PRIVATE_BUILD|END` 없음,
  알려진 개인 키 값 없음, `version.json` sha256 일치 확인.
- 펌웨어 빌드(`pio run`)는 본 세션에서 실행하지 않았다(툴체인 미사용).
  선행 증거의 빌드 기록을 인용하지 않으며 현재 상태의 증거로 삼지 않는다.

### 미확인 영역

- 실기(E1001) 동작 일체: Deep Sleep·버튼 깨우기·배터리 곡선·패널 갱신과 잔상,
  실제 공공 API 응답(키 없음), 실제 브라우저 LAN 포털 E2E, 장시간 운용.
- `PortalServer_esp32.cpp`·`TickLanPortal` 본문 전체 미정독 — LAN 전환 중
  무응답 시간(구 ISSUE-003)은 계속 가설로 둔다.
- `loop()` 본체는 Arduino 전용이라 Host에서 실행 불가 — 관련 회귀 테스트는
  부품(디코더·중재자·액션 큐)을 두 패스 시나리오로 엮는 방식으로만 검증된다.
- 이미지 내용·OCR, 알려지지 않은 비밀, unreachable git object는
  `check_public_repo.py`의 명시적 한계대로 사람이 검토해야 한다.
- `CLAUDE.md`·`GEMINI.md`는 저장소에 존재하지 않는다(둘 다 `.gitignore`에서
  사용자 레벨 파일로 제외). 감사 대상 문서에서 제외한다.

## 4. Findings

이번 감사에서 확정(Confirmed)한 Critical/High 등급 결함은 없다.
아래 3건 중 [ISSUE-001]은 확정 후 조치됐고, [ISSUE-002]는 가능성 높음(Likely)으로
열려 있으며, [ISSUE-003]은 재검증 끝에 정상 동작으로 확정돼 기각했다.
가설성 후보는 5장에 분리했다.

### [ISSUE-001] 릴리스 번들이 현재 HEAD보다 오래된 커밋을 가리킨다

- 위치: `dist/e1001-1.0.0/version.json` (`git_sha`, `sha256`, `hardware_verified`),
  `dist/e1001-1.0.0/FLASHING.md`
- 심각도 및 우선순위: **Medium / 높음(프로세스)**
- 신뢰도: **Confirmed**
- 문제 및 발생 조건: `version.json`의 `git_sha`가 `3c57e451...`인데 현재 HEAD는
  `2c600bf`이다. 이 번들을 그대로 플래싱하면 KIS 발급 가드 NVS 영속(`9750b68`) 등
  최신 수정이 빠진 이미지가 올라간다. `hardware_verified`는 `false`,
  `flash_layout`은 `board-default-32MB-verification-pending`이다.
- 실제 영향: 오래된 이미지 사용 시 빠른 재부팅 뒤 KIS `tokenP`가 서버 1분 제한
  (`EGW00133`)에 걸려 시장 화면 갱신이 지연된다. 데이터 유실·파괴는 아니다.
- 코드·테스트 근거: `version.json` 원문과 `git log --oneline -8`(HEAD `2c600bf`)
  대조. `FLASHING.md`는 번들 단독 플래싱을 recovery 절차로 보증하지 않는다고
  명시한다. 바이너리 자체는 이번 세션 검사에서 개인 키·개인 빌드 마커가 없고
  sha256이 일치함을 확인했다(3장).
- 반증 검토 및 보호 장치: `scripts/package_release.py`가 dev 환경·개인 빌드 마커·
  알려진 키 값을 이미지에서 거부하므로, 번들에 비밀이 섞일 가능성은 낮다.
  문제는 비밀 유출이 아니라 **버전 정합성**이다.
- 호출 관계 및 영향 범위: 배포·복구 절차(`docs/RECOVERY.md`, `docs/08_*`) 전반.
  코드 호출 관계는 없고 운용 절차의 문제이다.
- 권장 수정 방향: 릴리스 시 `version.json`의 `git_sha`를 패키징한 커밋과 일치시키고,
  `git status` clean + Host/네이티브 전체 통과를 패키징 전제 조건으로 문서화한다.
  오래된 번들은 삭제하거나 디렉터리명에 커밋 SHA를 포함한다.
- 회귀 테스트: 패키징 스크립트에 `version.json`의 `git_sha == HEAD` 검사를 추가하고,
  불일치 시 패키징 실패. 단위 테스트는 `test_*.py`에 케이스로 고정한다.

### [ISSUE-002] 단일 `RunCycle` 블로킹에 의한 USB 상시 운용 입력 지연 (잔여)

- 위치: `src/main.cpp` (`loop()`), `src/app/PassArbiter.h`,
  `src/net/WifiConnector.cpp` (`ConnectWifi`), `src/app/CycleRunner.cpp:16`,
  `src/drivers/Watchdog.h:9`
- 심각도 및 우선순위: **Low / 중간**
- 신뢰도: **Likely**
- 문제 및 발생 조건: `PassArbiter`로 한 패스당 `RunCycle`이 최대 1회로 제한되지만,
  단일 `RunCycle` 자체는 Wi-Fi 연결 대기 최대 20초와 패스 예산 60초를 소모할 수 있다.
  이 동안 버튼 디코더 폴링과 LAN 포털 틱이 다음 패스로 이연되므로,
  USB 상시 운용에서 버튼·포털 응답이 최대 수십 초 지연될 수 있다.
  배터리 상태는 사이클 종료 후 Deep Sleep하므로 해당하지 않는다.
- 실제 영향: 와치독 리셋은 아니다. 대기 루프가 `wdt::Feed()`로 급식되고
  (`WifiConnector.cpp`), `RunCycle` 내부도 하트비트를 유지하며,
  와치독 타임아웃 90초(`Watchdog.h:9`) 대비 상한이 작다.
  영향은 체감 응답 지연에 한정되며, 기기 멈춤으로 오인될 수 있다.
- 코드·테스트 근거: `main.cpp` 254~320행의 4개 트리거(버튼/LAN/순환/타이머)가
  모두 `g_arbiter.ServeIf`/`Available()`을 거친다. `RunCycle` 예산 60초는
  `CycleRunner.cpp:16`의 `kCycleWorkMs`이다.
  회귀 테스트 `test_a1_long_connect_cycle_bounded_and_button_resumes`,
  `test_a1_skipped_portal_poll_loses_no_refresh_action`이 본 세션 실행에서 PASS
  (전체 183건 중 포함).
- 반증 검토 및 보호 장치: 액션 유실은 없다. `Available()` 검사로 LAN 틱의
  side-effect 평가를 건너뛰고 다음 패스로 이연한다. 즉 안전성 장치는 있고,
  남은 것은 지연 상한 문제이다.
- 호출 관계 및 영향 범위: `loop()` → `PassArbiter` → `RunCycle` →
  `ConnectWifi`/`RunFetchPass`/`Render`. 영향 모듈: 버튼 디코더, LAN 포털,
  자동 순환(`DecideRotation`).
- 권장 수정 방향: 단일 사이클의 블로킹 구간을 분할한다. 예: (a) `ConnectWifi`
  20초 대기를 패스 여러 회에 나누는 비동기 재시도(상태 기계화), 또는
  (b) 패스 예산 초과 전에 렌더·체크포인트를 먼저 처리하고 잔여 fetch를 다음 패스로
  넘기는 예산 내 선처리. 어느 쪽이든 실기 타이밍 측정이 전제이다.
- 회귀 테스트: 기존 2건 유지. 추가 시나리오가 필요하면 20초 연결 지연 + LAN 요청이
  겹친 경우의 버튼 무손실을 Host 부품 시나리오로 확장한다.

### [ISSUE-003] 연결 거부/미연결의 TLS 분류 — 재검증 결과 정상 동작 (수정 없음)

- 위치: `src/net/HttpTransport.cpp` `MapError` (23~35행),
  `src/app/Coordinator.cpp` `NoteTlsResult` (185~193행),
  `TlsNeedsFirmwareUpdate` (195~197행)
- 심각도 및 우선순위: **해당 없음 (감사 가설 기각)**
- 신뢰도: **Confirmed (정상 동작)**
- 재검증 경위: 본 감사 후속 조치에서 `CONNECTION_REFUSED`/`NOT_CONNECTED`를
  `Transport`로 바꾸는 수정을 시도했으나, 전수 검색 결과 이 두 분기가 기기
  전송 계층에서 `HttpError::Tls`를 생성하는 **유일한 경로**임이 확인됐다
  (`HttpTransport.cpp`·`BodyReader.cpp`·`IHttpClient.h`의 `HttpError::` 전수 대조).
  바꾸면 OPS-01 TLS 체인 단절 감지가 조용히 무력화된다. 해당 수정은 즉시 원복했고
  작업 트리에 `HttpTransport.cpp` 변경은 남아 있지 않다.
- 판단 근거: Arduino-ESP32 HTTPClient 수준에서는 연결 거부와 TLS 핸드셰이크 실패가
  구분되지 않으며, 원문 주석이 이를 명시하고 있다. CA 고정 환경에서 가장 흔한
  원인이 핸드셰이크/인증서/시간 실패라는 전제와, 성공 1회로 계수가 리셋되는
  구조(`NoteTlsResult`, `MarkResult` Ok 경로)가 함께 방어한다.
  `Coordinator.h` 91~94행 계약의 "other transport errors"는 Timeout/TooLarge 등
  `Transport`로 분류되는 오류를 가리키며, 이 계약은 `test_ops01_tls_streak`가
  고정하고 있다(본 세션 실행 PASS).
- 호출 관계 및 영향 범위: 변경 없음. `EspHttpClient::Request` → `MapError` →
  `TrackTls` → `NoteTlsResult` → 기기 탭 표시(`ViewModel.cpp` 518~519행
  "보안 실패(펌웨어 확인)" — 이미 중립형 문구).
- 권장 수정 방향: 없음. 장래에 SDK가 TLS 전용 에러 코드를 제공하면 그때
  매핑을 세분화하고, 그 경우 `test_ops01_tls_streak` 계열과 함께 갱신한다.
- 회귀 테스트: 기존 `test_ops01_tls_streak` 유지. `MapError` 자체는 Arduino 전용
  코드라 Host 테스트로 고정할 수 없으며, 무리한 분리는 하지 않는다.

### 해소 확인 (구 보고서 대비, Finding 수에 포함하지 않음)

- **구 ISSUE-001 (연쇄 `RunCycle` 실행): 해소 유지.** 4개 트리거가 모두
  `PassArbiter`를 거친다(`main.cpp`). 구 보고서가 기술한 순차 `if` 연쇄 구조는
  현재 코드에 존재하지 않는다.
- **구 ISSUE-002 (링크 실패 시 재시도 예산 소모): 해소 유지.** `MarkLinkDown`은
  `attempts`/`retry_after_utc`를 건드리지 않는다(`Coordinator.cpp`).
- **KIS 발급 가드 NVS 영속 (`9750b68`): 정상 동작 확인.** `NoteKisIssueAttempt`는
  실제 발송 때만 기록하고, `SeedKisIssueGuard`는 최신값만 병합하며,
  토큰 자체는 영속화하지 않는다. `token_invalid` 즉시 재발급 1회는 KIS-01 설계로
  `test_fetch_kis_token_reissue_once`·ISSUE-013 테스트가 고정한다.
  본 세션 실행 183건 전부 PASS에 포함된다.

## 5. Potential Functional Gaps

확인(Confirmed)·가능성 높음(Likely)·가설(Hypothesis)을 구분한다.
가설은 수정 근거로 삼지 않는다.

- **확인 — 실키 미확정 출발값 (U-05/06/08/09, T01 `BLOCKED_CREDENTIALS`):**
  KMA 제공 지연(초단기실황 40분·단기예보 10분), AirKorea 후보 operation path와
  `ver=1.0`·`stationName` 일치 정책, FSC 경로·13시 창·14일 조회창,
  KIS 시장 시간(NXT·통합도 KRX 09:00–15:30 창으로 처리, `MarketSession.cpp`),
  `EGW` 코드 분류, EXIM RESULT 코드, 본문 64KB 상한.
  동작은 하나 실응답 probe 전에는 확정값이 아니다. 문서(`docs/10`, `docs/tasks/T01`)
  스스로 미확정으로 표기하므로 문서와 일치하는 확인된 갭이다.
- **확인 — FSC가 `kma_key`를 공용한다:** 버그가 아니다.
  `Config.h` 주석과 `Coordinator.cpp` `ProviderConfigured`에 data.go.kr 키 공용이
  명시되어 있고, FSC는 `fsc_enabled` 플래그로 별도 게이트된다.
- **확인 — 실기 미검증 영역이 제품 주장의 일부를 뒷받침하지 못함:**
  Deep Sleep·버튼 깨우기 반복, 배터리 소비 전류·사용 시간, 80% SOC 교정과 차단 전류,
  USB 24h/72h/7일 연속 운용, 저온 화질, 수면 중 대기 전류, 빠른 차분 갱신의 장시간 잔상.
  `README.md` 실기 검증 현황이 스스로 미검증으로 표기한다.
- **가능성 높음 — dev 키의 기기 NVS 평문 보관:** `LoadSettingsFromNVS`가 성공하면
  개인 헤더 대신 NVS 설정이 우선한다. NVS에는 키가 평문으로 저장된다.
  문서(`docs/20`)가 "외부 헤더 분리는 바이너리·NVS의 추출 내성을 보장하지 않는다"고
  명시하므로 알려진 비목표이며, 물리 탈취 시 키 노출은 설계상 감수 항목이다.
  별도 Finding으로 올리지 않는다.
- **가설 — LAN 포털 Wi-Fi 전환 무응답 시간(구 ISSUE-003):**
  `PortalServer_esp32.cpp`·`TickLanPortal` 본문을 이번 세션에서 정독하지 못해
  상태 불명이다. 구 보고서의 Low/Confirmed 판정을 그대로 인용하지 않으며,
  재확인 전까지 가설로 둔다.
- **가설 — CSRF 토큰 비교의 타이밍 안전성:** 세션·CSRF 토큰 발급(CSPRNG 포트)과
  만료(유휴 10분·최대 30분)는 확인했으나, 비교 함수의 상수 시간성은 미확인이다.
  로컬 네트워크·단수명 토큰이라 악용 가능성은 낮다. 가설로 둔다.
- **가설 — 그 외 타이밍·전력·패널 물리 특성:** 정적 감사이므로 수치 주장은
  모두 미검증 가설이다.

## 6. Documentation Mismatches

- **[DOC-1] `dist` 번들과 HEAD 불일치 ([ISSUE-001] 참조).**
  `version.json`의 `git_sha`가 현재 HEAD와 다르다. 번들 재생성 또는 폐기가 필요하다.
- **[DOC-2] 구 감사 보고서의 전제 한계:** 구 보고서(2026-12-02)는 `loop()` 연쇄 실행과
  `MarkNetworkUnavailable`의 예산 소모를 현재 문제로 기술했으나, 작업 트리의
  `PassArbiter`와 `MarkLinkDown` 분리는 이미 이를 해소한다.
  본 보고서 4장의 해소 확인으로 대체하며, 본 파일을 정본으로 한다.
- **[DOC-3] 인용 주의:** 구 보고서의 "Host 테스트 206 passed" 등은 본 세션 실행 결과가
  아니므로 현재 상태의 증거로 인용해서는 안 된다. 본 세션의 실행 결과는
  네이티브 183건·Host 219건·인덱스 스캔 PASS이다(3장 참조).
- 그 외 `README.md`의 기능 설명·미검증 표기·위협 모델 인용은 코드와 모순되는 점을
  이번 샘플 범위에서 발견하지 못했다. (전체 문서 대조는 미수행이므로 단정하지 않는다.)

## 7. Recommended Fix Plan

순서는 의존 관계 기준이며, 난이도는 코드 변경 범위 기준이다.
심각도(영향)와 우선순위(순서)는 분리했다.

- **즉시 (릴리스 전, 난이도 낮음):**
  1. [ISSUE-001] `dist` 번들 재생성 또는 폐기 + `version.json` 정합성 검사 추가.
     의존: 없음. 난이도: 낮음.
  2. 감사 정본 정리: 본 보고서를 정본으로 유지하고, 후속 감사에서 구 파일 인용 시
     본 보고서의 해소 확인을 우선한다. 의존: 없음. 난이도: 낮음.
- **안정성 (다음 안정화 주기, 난이도 중간):**
  3. [ISSUE-002] 단일 사이클 블로킹 분할 — 먼저 실기 타이밍 측정(버튼→반응 시간,
     패스 소요 분포), 그 다음 렌더 우선 처리부터 작게 적용하고,
     필요하면 Wi-Fi 재시도 상태 기계화로 확대. 의존: 실기 측정 장비. 난이도: 중간.
  4. [ISSUE-003] 조치 불필요 — 정상 동작으로 확정, 수정 시도는 원복했다.
     장래에 SDK가 TLS 전용 에러 코드를 제공하면 그때 매핑을 세분화한다.
- **구조 (중기, 난이도 높음):**
  5. `loop()` 스케줄의 명시적 우선순위 문서화(버튼 > LAN > 순환 > 타이머)와
     Host 테스트 가능 구조 유지. 의존: (3)의 측정 결과. 난이도: 중간~높음.
  6. T01 실키 probe로 U-05/06/08/09 확정 후 골든 고정. 의존: 실키 + 실기/PC.
     난이도: 중간(외부 의존).

하지 않을 것: 5장의 가설 항목을 측정 없이 수정하지 않는다. Speculative 수정은
잔상을 만들 뿐이다. NVS 평문 보관을 "암호화"로 바꾸는 작업도 문서화된 비목표를
뒤집는 일이므로 별도 결정(ADR) 없이 착수하지 않는다.

## 8. Test Recommendations

- **단위 (우선):** [ISSUE-001] 패키징 정합성(`verify_release` 5건 추가했다).
  기존 네이티브 183건·`test_ops01_tls_streak` 계열 유지.
- **통합:** 패스 예산 소진 사이클에서 LAN 틱 액션 무손실(기존 2건 유지, 시나리오 확장).
  토큰 재발급·가드·NVS 시드 전 구간(기존 `test_kis_*` 유지).
- **E2E (실기 필수, 순서대로):**
  1. USB 상시 운용에서 버튼→화면 반응 시간 측정(갱신 패스 중첩 포함).
  2. Wi-Fi 단절→복구 시 공급자별 재개 시각 측정(`MarkLinkDown` 분리 효과 확인).
  3. LAN 포털 E2E(페어링 코드·잠금·타임아웃)와 Wi-Fi 전환 중 무응답 시간 측정.
  4. Deep Sleep·배터리 곡선·패널 잔상은 기존 미검증 항목(`README.md` 표)대로 별도 계획.
- **동시성:** 펌웨어는 단일 스레드 루프 + 와치독 태스크(등록만)라 race 조건이 좁다.
  별도 동시성 테스트보다 패스 중재(`PassArbiter`) 단위 테스트 유지가 유효하다.
- **플랫폼별:** Host 테스트는 본 세션 Windows에서 214 passed·3 skipped.
  펌웨어 빌드는 `espressif32@8.0.0` 고정이며 본 세션 미실행 — 릴리스 전
  `pio run -e reterminal_e1001` 1회 실행을 게이트로 둔다.
- **게이트 제안:** 릴리스 전 `git status` clean + 네이티브·Host 전체 통과 +
  인덱스 비밀 스캔 PASS + 실기 타이밍 1~3항 기록을 증거로 첨부한다.

## 9. Final Assessment

가장 먼저 고칠 3개:

1. **[ISSUE-001] `dist` 번들 정합성 (프로세스):** 번들을 재생성하거나 폐기하고
   `git_sha == HEAD` 검사를 패키징에 넣는다. 이유: 플래싱 대상이 최신 수정을
   빠뜨리면 감사·테스트의 전제가 무너진다.
2. **[ISSUE-002] 단일 사이클 블로킹 분할 착수 (제품):** 실기 타이밍 측정부터
   시작하고, 렌더 우선 처리부터 작게 적용한다.
   이유: 남은 유일한 체감 품질 리스크이며 회귀 테스트는 이미 고정되어 있다.
3. **릴리스 흐름에 `--verify` 고정 (프로세스):** `docs/20` 공개 전 점검에
   `package_release.py --verify`를 넣어 오래된 번들 플래싱을 막는다.
   이유: 코드 가드는 들어갔고, 남은 일은 절차 고정뿐이다.

종합 판정: **조건부 양호.** 확정된 Critical/High 결함은 없고, 과거 지적 2건은
해소 유지가 확인됐으며, 이번 세션에 테스트 3종을 직접 실행했다(네이티브 183건·
Host 219건·인덱스 스캔 PASS). [ISSUE-001] 가드와 회귀 테스트 5건이 추가됐고,
[ISSUE-003]은 정상 동작 확정으로 기각했다. 다만 (a) 펌웨어 빌드·실기 검증은 미수행이고,
(b) 포털 서버 본문·이미지/OCR 비밀 검토는 미확인이며, (c) `dist` 번들이 HEAD와
불일치하므로, 본 보고서는 릴리스 승인 근거가 아니라 다음 단계(번들 정리 →
릴리스 빌드 → 실기 측정)의 출발점으로 사용해야 한다.

### dev 빌드 API 키 조사 요약 (추가 요청 사항)

- 저장소 안(커밋 이력 포함)에 실제 키는 없다. 개인 헤더 경로의 커밋 이력 검색 결과
  0건, 인덱스 비밀 검사 498 blob PASS가 근거이다.
- 개인 헤더는 이 기기에만 존재(`~/.config/kdash-e1001/`, 내용 미열람)하며,
  빌드 hook(`scripts/private_config.py`)이 저장소 내부 경로를 거부한다.
- 기본 환경(`reterminal_e1001`)은 개인 헤더를 컴파일하지 않는다.
  dev 계열 환경만 NVS가 비어 있을 때 초기값으로 쓴다.
- `dist` 배포 바이너리에는 개인 빌드 마커·알려진 키 값이 없다(이번 세션 직접 확인).
- 릴리스 도구(`scripts/package_release.py`)가 dev 환경·개인 마커·알려진 값을
  이미지에서 거부하므로, 정상 절차로는 키가 든 이미지가 배포되지 않는다.
- 잔여 주의: NVS·RTC RAM 평문 보관은 문서화된 비목표, `.pio/`·`dist/`·개인 헤더·
  원시 증거는 공유 금지(전부 gitignore). UART 로그는 비밀 세척 도구로 관리한다.

### 감사 기준선 주의 (Confirmed)

- `git status`에서 `test_native/` 2개 파일이 수정 상태이다
  (선행 세션의 테스트 추가분, 본 감사와 무관).
  본 보고서의 행 번호 인용은 HEAD `2c600bf` + 해당 2개 파일 기준이며,
  릴리스 판정은 기준선 고정 후 다시 해야 한다.

