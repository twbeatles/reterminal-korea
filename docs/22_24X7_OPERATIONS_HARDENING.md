# 22. 24/7 상시 운영 보강 계획 — 조사 결과와 구현 티켓

- 작성: 2026-12-11 KST. 기준 커밋: main `0f3a288`(ADR 0035 반영). 공식 기반: Seeed `8d97d891`(고정, 변경 없음).
- SDK 대조: 설치된 `framework-arduinoespressif32-esp32s3-libs`(esp-idf v5.5.5, `qio_opi/sdkconfig`), Arduino-ESP32 3.3.12.
- 범위: **USB 상시 전원으로 몇 달~몇 년 무인 운영**할 때 E1001 펌웨어에 생길 수 있는 장애와 기능 저하. 배터리 운용은 영향이 있는 항목만 함께 다룬다. 운영 서버는 추가하지 않는다(AGENTS.md).
- 대상 독자: 이 저장소에서 다음 작업을 구현할 에이전트와 검토자. 티켓마다 근거(파일:줄), 변경 지점, 테스트, 완료 기준을 적어 바로 착수할 수 있게 했다.
- 관계: [17 장기 운영 감사](17_LONG_TERM_OPERATIONS_AUDIT.md)(LT-01~13)와 [18 운용 절차](18_DEVICE_OPERATIONS_RUNBOOK.md)를 대체하지 않고 이어받는다. LT 티켓의 현재 상태는 §2에 정리했다. 새 티켓 번호는 `OPS-xx`를 쓴다.
- 이 문서는 조사·계획이다. 코드, 설정 스키마, 파티션은 바꾸지 않았고 기기 플래시도 하지 않았다.

## 0. 요약 — 먼저 할 일

| 순위 | 티켓 | 한 줄 요약 | 기한 성격 |
|---|---|---|---|
| **P0** | OPS-01 | data.go.kr과 KIS의 고정 TLS 루트가 **2027-04-15**에 브라우저 신뢰에서 빠진다. 두 서버 모두 그 전에 새 루트로 옮길 가능성이 높다. 옮기면 기상·대기질·종가·공휴일·KIS 시세가 **모두 TLS 실패**한다. 백업 루트를 미리 넣어야 한다. | **외부 기한**: KIS 리프 인증서 만료 2027-02-02, data.go.kr 2027-04-11 |
| **P0** | OPS-02 | 연속 크래시 3회 뒤 들어가는 안전 모드에서 **USB 전원이면 영원히 빠져나오지 못한다**(전원 재투입 전까지 갱신 중단). | 무인 운영의 단일 고장점 |
| P1 | OPS-03 | 코어덤프가 플래시(0x7F0000, 64KB)에 저장되도록 SDK에 켜져 있으나, 펌웨어가 읽지도 지우지도 않는다. 현장 크래시 원인을 남기지 못하고, 메모리 사본이 플래시에 그대로 남는다. | |
| P1 | OPS-04 | Wi-Fi 링크는 살아 있는데 인터넷/DNS만 안 되는 고착 상태를 복구하는 경로가 없다. | |
| P1 | OPS-05 | 기간이 정해진 데이터와 자격증명의 만료(절기표 2028년 종료, API 키 활용기간, 루트 CA)를 CI와 기기 화면이 미리 알리지 않는다. | 2028-12, 키 발급일 기준 |
| P1 | OPS-06 | TLS용 mbedTLS 버퍼가 **항상 내부 RAM**에 잡힌다(`CONFIG_MBEDTLS_INTERNAL_MEM_ALLOC=y`, 16KB). 장기 단편화 관측 지표가 부족하다. | soak 판정 기준 필요 |
| P2 | OPS-07 | 첫 NTP 성공 뒤에는 시각이 영구히 "검증됨"으로 유지된다. 동기화가 며칠씩 끊겨도 드러나지 않는다. | |
| P2 | OPS-08 | UART 없이 원격으로 상태를 볼 수단이 없다. 이미 있는 LAN 포털 `/status`에 운영 지표를 붙인다. | |
| P2 | OPS-09 | soak 분석 도구가 메모리 추세·공급자 성공률을 자동 판정하지 않는다. | |
| P2 | OPS-10 | 패널 갱신 횟수와 24시간 내 4계조 전체 갱신을 보장·관측하지 않는다. | |
| 결정 | OPS-11 | 조건부 자가 재시작(메모리 고갈 시에만) 여부. soak 데이터가 나온 뒤 ADR로 결정한다. | soak 후 |
| 결정 | OPS-12 | OTA 부재. CA 교체·API 변경 때마다 USB 재플래시가 필요하다. LAN 포털 OTA 도입 여부를 ADR 0002 조건으로 재검토한다. | |

**가장 큰 공백은 장기 실측이 아직 0시간이라는 점이다.** 2026-11-13에 시작한 USB 24h 수집은 후속 플래시 때문에 약 45분 만에 중단됐다(`evidence/long-term-device-2026-11-13/capture-session.json`의 `STOPPED_BY_USER_REQUEST_BEFORE_FOLLOWUP_FLASH_NOT_24H_VERIFIED`). 그 뒤 ADR 0029~0035가 반영된 현재 이미지로는 장기 수집을 한 적이 없다. §5의 순서대로 P0를 고친 이미지로 24h → 72h → 7일 수집을 다시 시작한다.

## 1. 조사 방법과 확인한 사실

### 1.1 확인한 원문

| 대상 | 방법 | 확인일 |
|---|---|---|
| 펌웨어 소스 | `src/` 전체 구조, `main.cpp`, `CycleRunner`, `CyclePlanner`, `RtcPersistence`, `HttpTransport`, `WifiConnector`, `EspClockSync`, `FramePresenter`, `ResultCodes`, `PortalHandler` 정독 | 2026-12-11 |
| 기존 문서·증거 | docs/06, 10, 12, 13, 17, 18, ADR 0002/0005/0022/0027~0031/0035, `evidence/long-term-*`, `evidence/fast-refresh-2026-11-24` | 2026-12-11 |
| SDK 설정 | `~/.platformio/packages/framework-arduinoespressif32-esp32s3-libs/sdkconfig`(esp-idf v5.5.5) | 2026-12-11 |
| 파티션 | `framework-arduinoespressif32/tools/partitions/default_8MB.csv` | 2026-12-11 |
| 실제 TLS 체인 | `openssl s_client -showcerts`로 세 호스트 접속 | 2026-12-11 |
| 백업 루트 존재 여부 | 로컬 certifi 2026.11.20 번들 검색 | 2026-12-11 |
| 외부 정책 | 웹 검색(§8 출처 목록) | 2026-12-11 |

### 1.2 SDK 설정 중 장기 운영과 관련된 값 (esp32s3 qio_opi)

| 설정 | 값 | 의미 |
|---|---|---|
| `CONFIG_ESP_COREDUMP_ENABLE_TO_FLASH` | y (ELF, CRC32) | 크래시 때 `coredump` 파티션에 저장된다. 펌웨어는 이를 읽지 않는다 → OPS-03 |
| `CONFIG_MBEDTLS_INTERNAL_MEM_ALLOC` | y | TLS 할당이 PSRAM이 아닌 내부 RAM으로만 간다 → OPS-06 |
| `CONFIG_MBEDTLS_SSL_MAX_CONTENT_LEN` | 16384, 가변 버퍼 꺼짐 | 연결 하나에 입출력 버퍼 약 32KB+α를 내부 RAM에서 잡는다(정확한 피크는 실측 필요) |
| `CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL` | 4096 | 4KB 초과 일반 할당은 PSRAM으로 갈 수 있다. mbedTLS에는 적용되지 않는다 |
| `CONFIG_ESP_TASK_WDT_TIMEOUT_S` | 5 (앱이 90초로 재설정, ADR 0010) | |
| `CONFIG_ESP_INT_WDT` | y, 300ms | |
| `CONFIG_ESP_BROWNOUT_DET_LVL` | 7 | 저품질 USB 어댑터에서 브라운아웃 리셋 가능. 리셋 원인 로그로 구분할 수 있다 |
| `CONFIG_LWIP_SNTP_UPDATE_DELAY` | 10800000(3시간) | SDK가 3시간마다 백그라운드 재동기화 |
| `CONFIG_LWIP_DHCP_GET_NTP_SRV` | y | DHCP가 알려준 NTP 서버가 쓰일 수 있다(동작은 실기 확인 필요) |
| `CONFIG_HEAP_POISONING_LIGHT` | y | |
| `CONFIG_FREERTOS_CHECK_STACKOVERFLOW_CANARY` | y | |

파티션(`default_8MB.csv`, 32MB 칩에서 앞 8MB만 사용): `nvs 0x9000/20KB`, `otadata 0xE000`, `app0 0x10000/3.2MB`, `app1 0x340000/3.2MB`, `spiffs`, `coredump 0x7F0000/64KB`. **OTA 슬롯 두 개와 코어덤프 파티션이 이미 있으므로** OPS-03과 OPS-12는 파티션을 바꾸지 않고 구현할 수 있다(ADR 0005 미결과 충돌하지 않음).

### 1.3 실제 TLS 체인 (2026-12-11 측정)

| 호스트 | 리프 만료 | 중간 CA (만료) | 루트(현재 고정) | 루트의 브라우저 신뢰 |
|---|---|---|---|---|
| `apis.data.go.kr:443` | **2027-04-11** | GlobalSign RSA OV SSL CA 2018 (2028-11-21) | GlobalSign Root CA - R3 (인증서 만료 2029-03-18) | Mozilla·Chrome: **2027-04-15 웹사이트 신뢰 제거** |
| `oapi.koreaexim.go.kr:443` | 2027-03-05 | Thawte TLS RSA CA G1 (2027-11-02) | DigiCert Global Root G2 (2038-01-15) | 제거 일정 확인 안 됨 |
| `openapi.koreainvestment.com:9443` | **2027-02-02** | Sectigo RSA OV Secure Server CA (2030-12-31) | USERTrust RSA Certification Authority (2038-01-18) | Mozilla: **2027-04-15 웹사이트 신뢰 제거** |

CA/B Forum SC-081에 따라 2026-03-15부터 새 인증서 최대 유효기간은 200일, **2027-03-15부터 100일**, 2029-03-15부터 47일이다. 앞으로 서버 인증서는 더 자주 바뀌고, 갱신 때 체인이 바뀔 기회도 늘어난다.

## 2. 기존 LT 티켓 상태 재정리

| 티켓 | 내용 | 현재 상태(근거) | 남은 일 |
|---|---|---|---|
| LT-01 | 경계 문서화 | 완료(docs/17) | — |
| LT-02 | 60초 `health:` 로그, soak 기간 검사 | 구현(ADR 0027, `main.cpp:101`) | 장기 실측 없음 → §5 |
| LT-03 | 80% 충전 보호 | 구현·레지스터 read-back 실기 확인(ADR 0028/0031) | 실제 전류·75% 재개 사이클 BLOCKED_HW |
| LT-04 | PMIC Unknown/버스 복구 | 구현(ADR 0028) | 물리 fault 미시험 |
| LT-05 | Wi-Fi 이벤트 atomic | 구현. 인위 끊김 1회 11초 복구 | 공유기 재부팅 반복·장시간 미시험. "링크 OK/인터넷 불가"는 범위 밖 → OPS-04 |
| LT-06 | 정지 상한 | 대기 루프 4곳 급식(ADR 0035), watchdog 실기 1회 | 안전 모드 이후 복구 경로 없음 → OPS-02 |
| LT-07 | NVS/RTC 보존 | 구현(ADR 0029/0031) | 실전 전원 차단 10회 |
| LT-08 | 장기 시간·인증서·토큰·달력 | 일부(CA 만료 감시 테스트 ADR 0035, 다음 해 공휴일) | 루트 **신뢰 제거**는 감시 안 함 → OPS-01. 표 만료 → OPS-05. 49.7일 래핑 회귀 → OPS-05 부록 |
| LT-09 | SD/BUSY/잔상 | 단기 확인 | 패널 갱신 수명 관측 → OPS-10 |
| LT-10 | UART 캡처 | 구현(`tools/uart_logger.py`) | 사용 가능 |
| LT-11~13 | 저장 실패 예산·PMIC 진단·strict 판정 | 구현(ADR 0029) | 실기 미적용 상태로 시작된 24h가 중단됨 |

## 3. 신규 발견과 구현 티켓

각 티켓은 AGENTS.md의 작업 단위((a) 계획 (b) 코드 (c) 테스트/빌드 (d) 증거 (e) 회귀)를 따른다. 공통 검증 명령은 §6에 있다.

---

### OPS-01 (P0) — TLS 루트 이전 대비: 호스트별 백업 루트 고정

**문제.** `src/net/CaBundle.h`는 호스트마다 루트를 **하나씩만** 고정한다(`tools/gen_ca_bundle.py:27`의 `HOSTS`). 기존 감시 테스트 `host/tests/test_ca_bundle.py`는 루트 인증서의 *만료일*(여유 365일)과 certifi 포함 여부만 검사한다. 브라우저 신뢰 제거 일정은 보지 않는다. GlobalSign R3의 만료는 2029년이지만, 신뢰 제거는 2027-04-15이다.

**왜 지금인가.**
- GlobalSign은 2026년 7~8월부터 공개 OV 인증서를 R46/E46 계층에서 발급한다(리셀러·클라우드 공지 기준, GlobalSign 원 공지는 미확인). data.go.kr 리프는 2027-04-11에 만료되므로 그 전에 갱신되고, 새 인증서는 R46으로 이어질 가능성이 높다. 교차 서명 체인을 서버가 보내면 R3로도 검증될 수 있으나 서버 설정에 달려 있어 보장할 수 없다.
- KIS의 USERTrust RSA도 Mozilla가 2027-04-15에 웹사이트 신뢰를 제거한다. Sectigo의 후속 루트는 Sectigo Public Server Authentication Root R46/E46이다. KIS 리프는 **2027-02-02** 만료라 1~2개월 안에 바뀔 수 있다.
- OTA가 없으므로(ADR 0002) 체인이 바뀌는 순간 USB 재플래시 전까지 해당 공급자 전부가 실패한다. 화면은 "오래됨" 배지만 보이고 원인이 TLS라는 표시는 없다.

**변경.**
1. `tools/gen_ca_bundle.py`: `HOSTS`를 `호스트 → [루트 이름, ...]`로 바꾸고 다음을 추가한다. 모두 로컬 certifi 2026.11.20에 있음을 확인했다.

   | 호스트 | 현재 | 추가할 백업 루트 (만료) |
   |---|---|---|
   | apis.data.go.kr | GlobalSign Root CA - R3 | GlobalSign Root R46 (2046), GlobalSign Root E46 (2046) |
   | oapi.koreaexim.go.kr | DigiCert Global Root G2 | DigiCert Global Root G3 (2038), DigiCert TLS RSA4096 Root G5 (2046) |
   | openapi.koreainvestment.com | USERTrust RSA | Sectigo Public Server Authentication Root R46 (2046), USERTrust ECC (2038) |

   R6, DigiCert TLS ECC P384 Root G5, Sectigo E46은 RAM 비용을 측정한 뒤 넣을지 결정한다.
2. **호스트별 번들로 나눈다.** 지금은 세 루트 모두를 PEM 하나로 연결해 연결할 때마다 `setCACert`로 파싱한다(`HttpTransport.cpp:98`). 루트를 7~9개로 늘리면 파싱용 내부 RAM이 늘어난다(OPS-06과 충돌). 생성기가 `kCaDataGoKr`, `kCaExim`, `kCaKis` 세 상수를 만들고, URL 호스트로 상수를 고르는 순수 함수 `net::CaBundleForUrl(const char* url)`를 `NetPolicy`에 둔다. `CycleRunner.cpp:83`과 `CalendarRefresh.cpp:66`의 `net::kCaBundlePem` 인자를 이 선택으로 바꾼다. 호출 계약(`IHttpClient::get(..., ca_bundle)`)은 그대로 둔다.
3. **TLS 실패 표면화.** 같은 호스트에서 `HttpError::Tls`가 연속 N회(시작값 3회, 최소 6시간에 걸쳐) 나면 기기 탭에 `<공급자> · 보안 연결 실패(펌웨어 갱신 필요 가능)`를 표시하고 UART에 `tls: host=<host> consecutive=<n>`을 남긴다. 호스트 이름만 기록하고 URL 쿼리(키 포함)는 기록하지 않는다. 판정은 `Coordinator`의 순수 상태(공급자별 연속 TLS 실패 카운터)로 두고 호스트 테스트를 붙인다. 시각 미검증 상태의 TLS 실패는 세지 않는다(시계 문제와 혼동 방지).
4. **감시 테스트 확장.** `host/tests/test_ca_bundle.py`에 다음을 넣는다.
   - 호스트마다 고정 루트가 **2개 이상**인지.
   - 알려진 신뢰 제거 일정표 `test/fixtures/root_distrust.json`(출처 URL·확인일 포함, 수동 갱신)에 따라, 제거일이 1년 안에 오는 루트밖에 없는 호스트가 있으면 실패.
   - 네트워크가 필요한 실체인 검사는 기본 CI에서 제외하고 `python tools/gen_ca_bundle.py --verify`로 수동 실행한다(기존 방식 유지). `--verify`는 "체인 꼭대기가 고정 루트 중 **하나**"로 판정하도록 고친다.
5. ADR 0036 작성: 백업 루트 선정 근거, RAM 측정값, 실패 표시 문구, 되돌리기.

**하지 않는 것.** 인증서 검증 우회(TLS-01 금지 항목), 전체 Mozilla 번들 자동 신뢰, 중간 CA 고정. 중간 CA를 고정하면 47일 인증서 시대에 더 자주 깨진다.

**완료 기준.**
- Host: 호스트-번들 선택, 연속 TLS 실패 카운터와 표시, 감시 테스트 PASS.
- Build: `pio run -e reterminal_e1001` SUCCESS, Flash 증가량 기록(루트당 PEM 약 1.3~2KB).
- Hardware: 세 호스트 모두 `fetch: ... outcome=OK`. TLS 연결 직전·직후 내부 heap/largest 로그(OPS-06)로 루트 추가 전후의 차이를 기록한다.
- **실제 체인 교체는 예측할 수 없다.** 그래서 실기 검증은 "새 루트만 남긴 시험 번들로 현재 서버에 접속하면 실패하고, 현재 루트를 함께 넣으면 성공한다"까지로 한정하고, 그 범위를 증거에 적는다.

**운영 조치(코드와 별개).** 2027-01-15, 2027-03-01, 2027-04-01에 `python tools/gen_ca_bundle.py --verify`를 실행한다. KIS 리프가 2027-02-02 전에 갱신되면 바로 확인한다. §7 운영 달력 참조.

---

### OPS-02 (P0) — 안전 모드 자동 복귀(USB에서 영구 고착 제거)

**근거.**
- `BootTrackReset`(`src/power/RtcPersistence.cpp:115`): `cycle_pending` 중 패닉/WDT 리셋이면 `g_crashes`를 올리고, **POWERON 리셋에서만** 0으로 되돌린다.
- `PlanCycle`(`src/power/CyclePlanner.cpp:16`): `crashes >= 3`이면 `safe_mode`(네트워크 없음, 기기 탭 고정). 버튼 처리보다 먼저 반환하므로 버튼으로도 빠져나올 수 없다.
- `RunCycle`(`src/app/CycleRunner.cpp:100`): `if (!plan.safe_mode) platform.ClearCrashes();` → 안전 모드에서는 카운터가 줄지 않는다.
- USB에서는 30초마다 `RunCycle`이 돌지만(`main.cpp:266`) 매번 같은 판정이 나온다. **전원을 완전히 껐다 켜거나 리셋 버튼을 누르기 전까지 갱신이 멈춘다.** 배터리가 붙어 있으면 USB를 뽑아도 POWERON 리셋이 되지 않는다. 배터리 모드에서도 6시간마다 깨어 같은 판정을 반복한다.

안전 모드는 "크래시 루프가 배터리를 소모하는 것"을 막으려는 장치다. 무인 상시 운영에서는 일시적 원인(서버의 비정상 응답, 일시적 메모리 고갈)이 사라진 뒤 스스로 복귀해야 한다.

**설계(순수 로직 + 어댑터).**
- RTC NOINIT에 `g_safe_since_utc`(또는 부팅 이후 ms)와 `g_safe_probes`를 추가한다. magic/POWERON 초기화 규칙은 기존 `g_crashes`와 같다.
- `CycleInput`에 `safe_elapsed_sec`, `safe_probes`를 추가하고, `PlanCycle`에 **시험 사이클(probation)** 을 넣는다.
  - 안전 모드 진입 후 대기 `min(3600 × 2^probes, 86400)`초(1시간 → 2시간 → … → 최대 24시간)가 지나면 `plan.probation = true`로 일반 사이클을 한 번 허용한다.
  - 시험 사이클이 끝까지 성공하면(`RunCycle` 끝 도달) `ClearCrashes()`와 `safe_probes = 0`. 도중에 다시 크래시하면 `BootTrackReset`이 `crashes`를 올리고 `safe_probes`를 1 올린 상태로 안전 모드가 이어진다.
  - 시험 사이클 직전 UART에 `safe_mode: probation probe=<n> crashes=<c> reset=<reason>`을 남긴다.
- 사용자 탈출구: 안전 모드에서도 **KEY0(녹색) 짧게**는 즉시 시험 사이클을 요청할 수 있게 한다(대기 무시, 시험 횟수에는 포함).
- 배터리: 같은 규칙을 쓰되 대기 하한은 기존 6시간을 유지하고, 저전압 보호가 언제나 우선한다.
- 화면: 기기 탭의 안전 모드 문구에 "다음 자동 재시도 HH:MM"을 붙인다(시각 미검증이면 "약 N시간 뒤").

**테스트(host, `test_native`).**
- crashes=3 → safe, 1시간 전 probation 없음, 1시간 후 probation, 시험 성공 → crashes 0.
- 시험 중 크래시 모의 → probes 증가, 대기 2배, 상한 24시간.
- 저전압과 안전 모드가 겹치면 저전압 우선.
- KEY0로 즉시 시험.
- 기존 `test_stage2.cpp:593`(`p6.safe_mode`)은 의미를 유지하도록 고친다.

**완료 기준.** Host PASS + Build. 실기: `validation_dev`의 정지 주입을 3회 반복하는 시험 플래그(`KDASH_DEV_STABILITY_SELFTEST=2`, RTC 단계 기록)로 안전 모드 진입 → 대기 시간을 짧게 덮어쓴 시험 빌드에서 probation 복귀까지 UART로 확인. 시험 이미지는 끝나면 운영 이미지로 되돌린다(18번 문서 규칙).

---

### OPS-03 (P1) — 코어덤프 요약 기록 후 삭제

**근거.** SDK에서 코어덤프를 플래시에 저장하도록 켜져 있고 파티션도 있다(§1.2). 하지만 `src/`에 `esp_core_dump` 호출이 없다. 지금은 `reset=<int>`와 `crashes=`만 남아 현장 크래시의 위치를 알 수 없다.

**보안 고려.** 코어덤프는 크래시 순간의 RAM 사본이다. Wi-Fi 비밀번호, API 키, KIS 토큰이 들어 있을 수 있다. AGENTS.md는 비밀을 크래시 덤프에 남기지 말라고 한다. 지금도 크래시가 나면 64KB 사본이 플래시에 남은 채로 있다. 이 티켓은 그 사본을 **요약한 직후 지워서** 노출 기간을 줄인다. 덤프 전체를 UART나 포털로 내보내는 기능은 만들지 않는다.

**변경.**
- 새 어댑터 `src/drivers/CrashReport.{h,cpp}`(ESP 전용 `#if`)와 순수 포맷터 `src/util/CrashSummary.{h,cpp}`.
- `setup()`에서 `BootTrackReset()` 직후에 호출한다.
  1. `esp_core_dump_image_check()`가 OK면 `esp_core_dump_get_summary()`로 작업 이름, 예외 PC, 백트레이스 깊이와 PC 최대 8개, 예외 원인을 읽는다.
  2. UART에 `crash: task=<name> pc=0x... cause=<n> bt=0x...,0x... dump_crc=<hex>` 한 줄을 남긴다. 레지스터와 메모리 내용은 남기지 않는다.
  3. 같은 요약을 RTC NOINIT(크기 약 64B)에 보관해 기기 탭과 포털 `/status`(OPS-08)에서 "마지막 크래시: <작업>@<pc>"를 보여준다.
  4. `esp_core_dump_image_erase()`.
- 백트레이스 PC를 함수 이름으로 바꾸는 것은 PC에서 한다: `xtensa-esp32s3-elf-addr2line -pfiaC -e .pio/build/<env>/firmware.elf <pc...>`. 절차를 18번 문서에 추가한다. 빌드마다 `firmware.elf`를 로컬 증거 폴더에 보관해야 해석할 수 있다.
- API 시그니처는 설치된 `esp_core_dump.h`(IDF 5.5.5)로 다시 확인하고 구현한다. 검색으로 확인한 것은 함수 존재와 ELF·flash 조건까지다.

**테스트.** 요약 포맷터(비밀 문자열이 들어가지 않음, 길이 상한, 백트레이스 잘림)는 host 테스트로 한다. 덤프 생성·삭제는 실기 전용이다. `validation_dev`에 의도적 `abort()` 1회 플래그를 추가해 다음 부팅에서 `crash:` 줄이 나오고, 그다음 부팅에서는 나오지 않음(삭제 확인)을 본다. `test_sec01_*` 보안 회귀에 `crash:` 줄 형식을 포함한다.

---

### OPS-04 (P1) — "링크 연결됨, 인터넷 불가" 고착 복구

**근거.** `WifiSupervisor::Tick`(`src/net/WifiSupervisor.cpp:13`)은 `WiFi.status() != WL_CONNECTED`일 때만 재연결하고 라디오를 리셋한다. ADR 0022 "한계"에 적었듯 링크는 붙어 있는데 DHCP 임대 만료, 공유기 NAT·DNS 고장, ESP 내부 lwIP 상태 이상으로 모든 요청이 실패하는 경우는 공급자별 백오프만 늘어난다. 장기 운영에서 흔한 장애 유형이다.

**설계.**
- 순수 클래스 `net::NetHealth`(host 테스트 가능): 패스마다 "시도한 HTTPS 요청 수, 전송 계층 실패 수(`Transport`/`Timeout`/DNS 실패), HTTP 응답을 받은 수"를 입력받는다.
- 판정: **서로 다른 호스트 2곳 이상**에 시도했고 HTTP 응답이 0건인 패스가 연속 3회, 경과 15분 이상이면 `EscalateRadioReset`. 리셋 뒤에도 같으면 다음 단계는 30분 뒤, 그다음 60분 뒤(최대 1시간 간격).
- 동작: 기존 `StartConnect(s, true, usb)`(라디오 리셋) 경로를 재사용한다. 로그 `net: no_internet passes=<n> action=radio_reset`. 단일 호스트 실패(서버 장애)와 TLS 실패(OPS-01)는 이 판정에 넣지 않는다.
- 원인 구분을 위해 `HttpError`에 `Dns`를 추가할지 검토한다. Arduino `HTTPClient`는 DNS 실패를 `HTTPC_ERROR_CONNECTION_REFUSED`로 돌려주는 경우가 있어(`HttpTransport.cpp`의 `MapError` 주석) 구분이 안 될 수 있다. 연결 전에 `WiFi.hostByName()`을 따로 호출해 DNS를 확인하는 방법은 요청 시간 예산 안에서만 쓴다.
- 배터리 모드에는 적용하지 않는다(깨어날 때마다 새로 연결하므로).

**테스트.** NetHealth 상태기계: 정상/단일 호스트 장애/TLS 장애/전체 무응답/회복 후 초기화/에스컬레이션 간격. 실기: 공유기 WAN 케이블을 뽑아 30분 → `net: no_internet` 로그와 라디오 리셋, WAN 복구 뒤 다음 패스에서 OK. 이 시험은 사용자가 공유기를 조작해야 하므로 BLOCKED_HW로 남겨도 된다.

---

### OPS-05 (P1) — 만료되는 데이터·자격증명 감시

**대상과 근거.**

| 항목 | 만료 | 현재 동작 | 근거 |
|---|---|---|---|
| 24절기 상수표 | 2028-12-31 이후 | `terms::CoversYear` false → "절기 정보 없음". 달력은 올해+내년을 보므로 **2028년 1월부터 내년 칸이 빈다** | `src/domain/SolarTerms.h:23`, docs/10 2026-11-24 리마인드 |
| 종목명 오프라인 표(76종) | 상장 변경 시 | 표에 없으면 코드 표시 | ADR 0015/0017 |
| data.go.kr 인증키 활용기간 | 신청건별 기간 | 만료 응답(resultCode 31 `DEADLINE_HAS_EXPIRED`)이 `AuthError`로 분류 → 기기 탭 "키 확인 필요", 하루 1회 재시도 | `src/providers/ResultCodes.cpp:19` |
| KIS 앱키 | 포털 정책 | 401/403 → `AuthError` | 앱키 유효기간 공식 원문은 이번에 확인하지 못함 |
| 고정 루트 CA | §1.3 | OPS-01 | |
| `millis()` 49.7일 래핑 | 49.7일마다 | 코드는 대부분 `(uint32_t)(a-b)` 비교. 전체 회귀는 없음 | `main.cpp:266`, `PageRotation.cpp:17`, `PortalRunner.cpp:236` 등 |

**변경.**
1. `host/tests/test_expiry_watch.py`(새 파일): 절기표의 마지막 연도가 "오늘 + 13개월"보다 앞이면 실패(오늘=2026-12-11 기준 PASS, 2027-12부터 실패하도록). 실패 메시지에 `python tools/gen_solar_terms.py` 갱신 절차를 적는다. 같은 파일에서 `test/fixtures/root_distrust.json`도 검사한다(OPS-01과 공유).
2. 기기: 달력 표시 연도가 `CoversYear` 밖이면 UART에 `calendar: solar_terms_missing year=<y>`를 남기고, 기기 탭에 "절기표 갱신 필요(펌웨어)"를 표시한다.
3. 키 만료 구분: data.go.kr resultCode `31`은 `AuthError`를 유지하되 `ProviderStatus`에 `auth_reason`(1바이트: 일반/기한 만료/미등록)을 추가해 기기 탭 문구를 "키 사용 기한 만료 — 포털에서 연장 후 저장"으로 바꾼다. RTC/NVS 상태 코덱이 바뀌므로 상태 블롭 버전과 마이그레이션 테스트를 함께 고친다. 비용이 크면 문구 구분 없이 UART 로그에만 원인 코드를 남기는 축소안으로 한다.
4. 키가 하나라도 `auth_blocked` 상태로 24시간 넘게 지속되면 생활/시장 탭 헤더에도 작은 경고 아이콘을 띄운다(기기 탭까지 가야만 보이는 문제 해소). 아이콘 글리프는 기존 아이콘 세트에서 고른다.
5. `millis()` 래핑 회귀: `ButtonDecoder`, `DecideRotation`, `WifiSupervisor`, `RefreshPolicy`/FramePresenter의 순수 부분, `CycleBudget`에 `now = 0xFFFFF000` 근처에서 래핑을 넘는 입력을 주는 host 테스트를 `test_native/test_ops_24x7.inc`(새 파일)에 모은다. 기기에서 49.7일 실측은 7일 soak로는 닿지 않는다. 그러니 host 회귀로 대신하고, 이 판정이 실기 검증이 아님을 명시한다.

**운영 조치.** data.go.kr 마이페이지의 활용신청별 기간, KIS 포털의 앱 상태를 §7 달력에 적고 만료 30일 전에 연장한다. 구체적인 기간 규정은 이번 조사에서 원문으로 확인하지 못했다(§9 미확인).

---

### OPS-06 (P1) — 내부 RAM 단편화 관측 강화

**근거.**
- mbedTLS가 내부 RAM만 쓰고(§1.2), HTTPS 요청마다 `NetworkClientSecure`를 새로 만들어 핸드셰이크와 루트 PEM 파싱을 반복한다(`HttpTransport.cpp:97-102`, `setReuse(false)`). ADR 0035는 keep-alive 전환을 거부했다. 따라서 하루 수백 번의 큰 할당/해제가 내부 RAM에서 반복된다.
- 현재 `health:`는 60초마다 free/min/largest를 찍지만(`main.cpp:101`) **TLS 직전 largest**는 모른다. TLS가 실패할 만큼 큰 연속 블록이 남아 있는지가 장기 운영의 핵심 지표다.

**변경.**
1. `fetch:` 로그에 요청 직전 내부 `largest`와 요청 중 최저 free(`heap_caps_get_minimum_free_size`는 누적 최저라 직접 쓸 수 없으므로 요청 전후 free 차이)를 추가한다: `fetch: provider=.. outcome=.. http=.. requests=.. largest_before=<B>`.
2. TLS 핸드셰이크 실패 원인 중 메모리 부족(`MBEDTLS_ERR_SSL_ALLOC_FAILED`)을 구분할 수 있는지 `NetworkClientSecure::lastError()`로 확인하고, 가능하면 `HttpError::NoMemory`로 매핑한다. 불가능하면 이유를 ADR에 남긴다.
3. 하루 1회(KST 03:00 근처, 시각 미검증이면 부팅 후 24시간마다) `stats:` 요약 줄을 UART로 남긴다: uptime, 내부 free/largest의 24시간 최저, PSRAM, Wi-Fi 재연결 횟수, 공급자별 OK/실패 수, 패널 갱신 수(OPS-10), NVS 쓰기 수, 루프 task 스택 여유(`uxTaskGetStackHighWaterMark(nullptr)`).
4. `PSRAM` 이동 검토(결정만): mbedTLS 할당을 PSRAM으로 보내려면 `CONFIG_MBEDTLS_EXTERNAL_MEM_ALLOC`이 필요한데, Arduino 미리 빌드된 라이브러리 설정을 바꿔야 한다(pioarduino 하이브리드 빌드나 lib-builder). 빌드 체인 변경이 크고 공식 예제와 멀어지므로 **기본은 바꾸지 않는다.** soak에서 largest가 TLS 요구량 근처까지 떨어질 때만 ADR로 다시 연다.

**완료 기준.** Host: `stats:` 포맷터와 일일 경계(KST 자정·시각 미검증) 테스트, 비밀 미포함(`test_sec01_*`). Build. Hardware: soak 로그에서 `largest_before`의 시간대별 최저값을 OPS-09 분석기로 산출한다.

---

### OPS-07 (P2) — 시각 동기화 노화 표시

**근거.** `EspClockPlatform::TrustedNtpUtc`(`src/drivers/EspClockSync.cpp:37`)는 NTP 알림이 **한 번이라도** 있었으면 계속 참이다. SDK가 3시간마다 다시 동기화하지만(`CONFIG_LWIP_SNTP_UPDATE_DELAY`), 이후 실패가 이어져도 상태는 바뀌지 않는다. 결정 자체는 합리적이다. 수정 발진기 오차 수십 ppm이면 하루 수 초 수준이고, 시각을 불신하면 HTTPS가 모두 멈추기 때문이다. 다만 운영자가 동기화 실패를 알 수 없다.

**변경.** 마지막 NTP 알림의 `esp_timer` 시각을 저장한다. 72시간 넘게 새 알림이 없으면 `time: ntp_stale hours=<h>`를 로그로 남기고, 기기 탭과 `/status`에 "시각 동기화 N일 전"을 표시한다. 검증 판정(`time_verified`)은 바꾸지 않는다. RTC 쓰기 정책(`ClockPolicy.cpp:16`, 차이 2초 초과 시)도 유지한다. DHCP가 준 NTP 서버(`CONFIG_LWIP_DHCP_GET_NTP_SRV`)가 `configTime`의 서버를 대체하는지는 실기 로그(`sntp_getservername`)로 한 번 확인하고 결과를 docs/10에 적는다.

---

### OPS-08 (P2) — LAN 포털 `/status`를 원격 운영 화면으로

**근거.** 상시 모드 LAN 포털(ADR 0024)은 로그인 코드가 기기 화면에만 보이는 보호를 이미 갖췄다. `/status`는 `status_` 한 줄을 보여 준다(`PortalHandler.cpp:553`, 5초마다 `PortalRunner.cpp:64`에서 생성). UART 수집 PC 없이 운영 상태를 확인하는 가장 싼 경로다.

**변경.** `status_` 생성부를 순수 함수 `portal::BuildOpsStatus(const OpsSnapshot&)`로 분리하고 다음을 넣는다. 모두 비밀이 아닌 값이다.
- 펌웨어 버전·빌드 ID, uptime(일:시:분), 마지막 리셋 원인 문자열, 부팅/크래시 수, 마지막 크래시 요약(OPS-03), 안전 모드와 다음 시험 시각(OPS-02).
- 내부 heap free/largest(현재·24시간 최저), PSRAM free.
- Wi-Fi: RSSI, 연결 유지 시간, 재연결 횟수, 마지막 끊김 사유 코드, 인터넷 불가 판정 횟수(OPS-04).
- 시각: 출처(NTP/RTC), 마지막 NTP 이후 경과(OPS-07).
- 공급자별: 마지막 성공 시각, 연속 실패 수, `auth_blocked`·만료 사유(OPS-05), 연속 TLS 실패(OPS-01).
- 패널: 오늘 갱신 수, 마지막 4계조 전체 갱신 이후 경과(OPS-10). NVS: 오늘 쓰기 수/48.
- SSID, IP 외 네트워크 식별자, 키, 토큰은 넣지 않는다. 기존 `test_sec01_*`에 이 출력을 넣어 검사한다.

응답 크기가 `body_` 버퍼를 넘지 않는지(`o.overflow`) 최대값 입력 host 테스트로 확인한다. JSON 엔드포인트는 만들지 않는다(외부 수집 서버를 전제하지 않기 위해).

---

### OPS-09 (P2) — soak 분석 자동화

**근거.** `tools/soak_report.py`는 기간·공백·재부팅·USB 상태와 heap의 first/last/min만 낸다. 18번 문서는 "안정화 2시간 이후 추세 검토"를 사람에게 맡긴다.

**변경.** `--trend` 옵션을 추가한다.
- 안정화 구간(기본 2시간) 뒤 health 표본으로 내부 free, largest, PSRAM의 1시간 버킷 최저값 시계열과 선형 기울기(B/일)를 계산한다. 추가 의존성 없이 최소제곱을 직접 구현한다.
- `fetch:` 줄로 공급자별 성공률과 연속 실패 최대 길이, `wifi:` 줄로 재연결 횟수와 복구 시간 분포, `display:` 줄로 갱신 수/일, `crash:`, `safe_mode:`, `net: no_internet`, `tls:` 이벤트 수.
- 판정은 **조사 필요 신호**로만 낸다. 예: largest 기울기가 하루 −2% 넘게 지속, 안정화 뒤 최저 largest가 시작 대비 10% 넘게 감소(docs/17 §3 임시 기준 유지). PASS/FAIL로 격상하지 않고 `scope=trend_review_input`으로 표시한다.
- 합성 fixture(`test/fixtures/soak_trend_*.log`)로 기울기·버킷·이벤트 수를 고정하는 host 테스트를 추가한다. fixture가 합성임을 파일 첫 줄에 적는다.

---

### OPS-10 (P2) — 패널 갱신 수명·24시간 전체 갱신

**근거와 추정.** 기본값은 자동 순환 켜짐·5분 간격·장 시간(9~16시, 거래일)에만 생활↔시장 순환이다(`include/Config.h:70-85`). 시계만 바뀐 화면은 30분까지 건너뛴다(`FramePresenter.cpp:145-152`). 거래일 기준 하루 갱신 수는 순환 약 84회 + 시계 약 48회 + 데이터 변경분으로 **약 150~250회, 연 5만~9만 회로 추정**한다. 이 값은 실측이 아니다. GDEY075T7의 정격 갱신 수명은 사양서를 확보하지 못해 모른다(docs/10 미확인 항목). Good Display 일반 지침은 갱신 간격 180초 이상, 부분 갱신 5회마다 전체 갱신, 다색·컬러 패널은 24시간마다 전체 갱신을 권한다. 이 프로젝트는 부분 갱신 5회 상한(ADR 0032)과 갱신 후 패널 슬립(`Uc8179.cpp:191` `SleepPanel`)을 이미 지킨다.

**변경.**
1. 갱신 카운터: 오늘/누적 Full·Fast 수를 RAM과 RTC NOINIT에 두고 `stats:`와 `/status`에 낸다. NVS에는 기존 하루 1회 체크포인트에 누적값만 얹는다. 추가 쓰기는 만들지 않는다.
2. 24시간 보장: 빠른 갱신을 켠 상태에서 4계조 전체 갱신이 24시간 넘게 없었다면 다음 갱신을 전체로 강제한다(`RefreshPolicy`에 `hours_since_full` 입력 추가, host 테스트).
3. 야간 간격(선택, 설정 기본 꺼짐): KST 0~6시에 시계만 바뀌는 갱신을 60분으로 늘리는 옵션. 설정 스키마 v6이 필요하므로 위 1~2와 분리해 사용자 결정 뒤에 진행한다.
4. 런북 추가: 장기 보관·이동 전에는 흰 화면으로 전체 갱신하고 끈다(패널 일반 지침). 기능 구현은 포털 "화면 지우고 종료" 버튼으로 할 수 있으나 우선순위는 낮다.

---

### OPS-11 (결정) — 조건부 자가 재시작

docs/17과 ADR 0027·0029는 **무조건 주기 재부팅**을 거부했다. 원인을 숨기고 연속 시험을 끊기 때문이다. 이 결정은 유지한다. 다만 OPS-06·09의 soak 결과에서 내부 largest가 꾸준히 줄어 TLS 실패로 이어지는 것이 확인되면, 다음 조건을 모두 만족할 때만 계획된 재시작을 하는 안을 ADR로 검토한다.
- 최근 N패스 연속으로 TLS 할당 실패(`NoMemory`)가 났거나 largest가 실측 임계값 아래다(임계값은 soak 데이터로 정한다. 근거 없이 숫자를 정하지 않는다).
- 하루 1회 이하, KST 새벽, 화면 갱신 직후, RTC 스냅샷 저장 뒤.
- 리셋 원인을 `ESP_RST_SW`로 남기고 `rejuvenate: largest=<B> reason=<..>`를 기록한다. `crashes`에는 넣지 않는다.

soak로 근거가 나오기 전에는 구현하지 않는다.

### OPS-12 (결정) — OTA 재검토

ADR 0002는 USB 복구 검증 전에는 OTA를 하지 않기로 했다. 그 뒤 USB 복구·업로드는 실기에서 여러 번 검증됐고(`evidence/long-term-device-2026-11-13`, `fast-refresh-2026-11-24`), 파티션에는 이미 `app0/app1/otadata`가 있다(§1.2). OPS-01처럼 서버 쪽 변화에 따라야 하는 일이 해마다 생기고 인증서 수명은 계속 짧아진다. 기기를 벽이나 책상에 고정해 두는 24/7 운영이라면 매번 USB로 연결하는 비용이 크다.

검토할 범위(ADR 0002의 조건을 그대로 적용):
- LAN 포털 로그인 세션에서만 업로드, 이미지 sha256과 서명 검증(검증 공개키를 펌웨어에 내장, 개인키는 저장소 밖), `esp_ota_*` + 롤백(`CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE`은 Arduino 미리 빌드된 부트로더에 있는지 먼저 확인), 부팅 후 첫 정상 사이클에서 `esp_ota_mark_app_valid_cancel_rollback`.
- secure boot·flash encryption eFuse는 쓰지 않는다(사용자 승인 없이 금지).
- 단일 사용자 기기라서 USB만으로 충분하다고 판단하면 OTA 없이 운영 달력(§7)으로 대신한다. 이 판단은 사용자가 내린다.

## 4. 이미 충분하다고 판단해 손대지 않는 것

| 항목 | 근거 |
|---|---|
| 루프 시간 비교의 래핑 | 주요 경로가 `(uint32_t)(a-b)`, `(int32_t)(deadline - now)` 형식(`main.cpp:266`, `PageRotation.cpp:17`, `HttpTransport.cpp:92`). 회귀만 보강(OPS-05) |
| 2038년 문제 | 내부 시각은 `int64_t` UTC, IDF 5.x `time_t`는 64비트 |
| NVS 마모 | 하루 48회 쓰기 상한(ADR 0029), Wi-Fi `persistent(false)`. 쓰기당 약 3KB × 48 ≈ 하루 144KB를 4개 데이터 페이지(16KB)에 돌리면 페이지당 하루 약 9회 지우기다. NOR 10만 회 가정으로 수십 년(추정). 실측 쓰기 수는 OPS-06 `stats:`로 확인 |
| UART 로그 차단 | 로그는 하드웨어 UART(`Serial1`, CH340)이고 수신자가 없어도 전송이 멈추지 않는다. USB CDC가 아니다 |
| 패널 고전압 유지 | 갱신마다 `SleepPanel` 호출 |
| 충전 상시 연결 | 80% 보호(ADR 0028/0031). 실제 전류 측정은 BLOCKED_HW |
| HTTP keep-alive | ADR 0035에서 거부. 유지 |
| 온도 범위 밖 동작 | 로그만 남기는 설계(ADR 0032·0035). 유지 |

## 5. 실기 장기 검증 재계획

P0(OPS-01·02) 반영 이미지를 기준으로 다시 시작한다. 관측 중에 새 펌웨어를 올리면 연속 시험이 끝난다는 18번 문서 원칙을 지킨다.

| 단계 | 기간 | 이미지 | 수집·판정 | 합격 신호 |
|---|---|---|---|---|
| S0 | 30분 | OPS-01·02·03 반영 `fast_dev`(또는 사용자 지정) | 부팅, 세 호스트 OK, `crash:` 없음, `largest_before` 기록 | 기존 smoke와 같음 |
| S1 | **86,700초 이상 캡처** | 같은 이미지, 재플래시 금지 | `uart_logger.py` + `soak_report.py --events --min-duration-sec 86400 --max-gap-sec 120` + `--trend`(OPS-09) | 연속성 PASS, 의도치 않은 재부팅 0, 추세 신호 없음 |
| S2 | 72시간 | 같은 이미지 | 같음. 기간 중 공유기 재부팅 1회(사용자 조작) 포함 | Wi-Fi 5분 안 복구, 데이터 회복 |
| S3 | 7일 | 같은 이미지 | 같음. 하루 1회 `/status` 화면 기록 | largest 하루 기울기 안정, 갱신 수/일 실측 |
| S4 | 30일(운영 burn-in) | 같은 이미지 | UART 연속 수집이 어려우면 `/status` 주간 기록과 `stats:` 일일 요약으로 대체 | 안전 모드 0, 수동 개입 0 |
| F | 수시 | `validation_dev` | 안전 모드 복귀(OPS-02), 코어덤프 1회(OPS-03), WAN 차단(OPS-04) | 각 티켓 완료 기준 |

S4는 LT 계획에 없던 단계다. 7일로는 하루 단위 경계(월말, 주말·공휴일 연속, NTP 재동기화 누적)를 충분히 겪지 못한다. 연속 UART 수집을 요구하지 않는 대신, 검증 범위가 "관측 공백 있음"임을 보고서에 적는다. 배터리 72시간·sleep/wake 100회·전류는 계측기 확보 전까지 BLOCKED_HW로 유지한다.

## 6. 구현 순서와 공통 검증

```text
주 1:  OPS-01 (백업 루트·호스트별 번들·TLS 실패 표시)  ── 외부 기한
       OPS-02 (안전 모드 시험 사이클)
주 2:  OPS-03 (코어덤프 요약/삭제)  OPS-05 (만료 감시·래핑 회귀)
       → S0 → S1 시작
주 3:  OPS-04 (인터넷 불가 복구)  OPS-06 (TLS largest·stats:)
       OPS-08 (/status)  OPS-09 (--trend)     ※ S1 종료 전에는 기기에 올리지 않는다
주 4+: OPS-07, OPS-10 → 새 이미지로 S1~S3 재수집 → S4
결정:  OPS-11 (S2~S3 결과 후), OPS-12 (사용자 판단)
```

티켓마다:

```powershell
python tools/run_native_tests.py
python -m pytest host/tests -q
python tools/mutation_check.py
python tools/check_stack_usage.py
pio run -e reterminal_e1001
pio run -e reterminal_e1001_fast_dev   # 개인 설정 헤더가 있을 때만
```

- 새 순수 로직은 `#if defined(ARDUINO) && defined(KDASH_BOARD_E1001)` 밖에 둔다. 어댑터는 `platformio.ini`의 `host_native` `build_src_filter`에 맞춘다.
- 새 로그 줄(`tls:`, `crash:`, `safe_mode:`, `net:`, `stats:`)은 `test_sec01_*` 비밀 검사에 넣는다.
- RTC NOINIT 추가 필드는 `BootTrackReset`의 magic/POWERON 초기화 목록에 반드시 넣는다(ADR 0028에서 `RTC_DATA_ATTR` 초기화 문제로 실기 오동작이 있었다).
- 상태 블롭(RTC v2/NVS)을 바꾸는 티켓(OPS-05의 `auth_reason`)은 구버전 읽기 테스트와 지문 유지 테스트를 함께 고친다.
- 결정이 스펙과 다르면 ADR을 남긴다. 예정 번호: 0036 TLS 백업 루트(OPS-01), 0037 안전 모드 복귀(OPS-02), 0038 코어덤프 처리(OPS-03), 0039 인터넷 불가 복구(OPS-04). OPS-05~10은 하나의 ADR 0040 "24/7 관측·만료 감시"로 묶어도 된다.
- 각 티켓의 결과는 `evidence/ops-24x7-<날짜>/summary.md`에 `templates/PROGRESS_REPORT.md` 형식으로 남기고, docs/12에 한 줄 상태를 추가한다.

## 7. 운영 달력 (기기 밖에서 사람이 할 일)

| 날짜 | 할 일 | 관련 |
|---|---|---|
| OPS-01 반영 직후 | `python tools/gen_ca_bundle.py --verify` | OPS-01 |
| 2027-01-15 | 세 호스트 체인 재확인(KIS 리프 2027-02-02 만료 전) | OPS-01 |
| 2027-03-01 | 체인 재확인(EXIM 리프 2027-03-05, 100일 인증서 시작 2027-03-15 전) | OPS-01 |
| 2027-04-01 | 체인 재확인(data.go.kr 리프 2027-04-11, R3·USERTrust RSA 신뢰 제거 2027-04-15 전) | OPS-01 |
| 매년 11월 | 다음 해 공휴일 공개 확인, KRX 휴장 출처 갱신, 종목명 표 점검 | T09, ADR 0015 |
| 2027-12 | **2029년 절기 fixture 확보 후 표 재생성**(CI 실패 예정 시점) | OPS-05 |
| 키별 만료 30일 전 | data.go.kr 활용신청 기간 연장, KIS 앱 상태 확인 | OPS-05 |
| 분기 1회 | `python tools/check_upstream.py`(공식 저장소 드리프트), docs/10 API 수정일 대조 | docs/10 |
| 2027-11-02 | EXIM 중간 CA(Thawte TLS RSA CA G1) 만료. 그 전 체인 확인 | OPS-01 |
| 2028-03-18 | 기존 `test_ca_bundle.py` R3 여유 365일 테스트가 실패하기 시작. OPS-01에서 R3 제거 시점 결정 | OPS-01 |

## 8. 출처 (확인일 2026-12-11)

- 기기 실측: `openssl s_client -showcerts`로 `apis.data.go.kr:443`, `oapi.koreaexim.go.kr:443`, `openapi.koreainvestment.com:9443` 체인 확인. 로컬 certifi 2026.11.20 번들 검색.
- SDK: 설치된 esp-idf v5.5.5 `sdkconfig`, `tools/partitions/default_8MB.csv`(Arduino-ESP32 3.3.12 패키지).
- Mozilla 루트 수명 정책과 R3·USERTrust RSA 웹사이트 신뢰 제거일: [Mozilla Wiki CA/Root CA Lifecycles](https://wiki.mozilla.org/CA/Root_CA_Lifecycles), [GlobalSign: Removal of TLS trust bit for R1 and R3 (Mozilla)](https://support.globalsign.com/ssl/general-ssl/removal-tls-trust-bit-roots-r1-and-r3-mozilla), [Sectigo: Changes to Root CA hierarchies and trust status](https://www.sectigo.com/resource-library/changes-to-root-ca-hierarchies-and-trust-status). GlobalSign 공지와 Mozilla 위키의 날짜 열 표기가 다르다. 이 문서는 Mozilla 위키의 2027-04-15를 기준으로 한다.
- GlobalSign R3 → R46/E46 이전(2026년 7~8월 발급 전환, 교차 호환 기간): [Alibaba Cloud 공지](https://www.alibabacloud.com/help/en/ssl-certificate/product-overview/notice-globalsign-root-certificate-replacement), [Huawei Developer 공지](https://developer.huawei.com/consumer/en/notice/detail/?id=9004212927690313003), [FairSSL 교차서명 안내](https://www.fairssl.dk/en/guides/globalsign-alphassl-cross-sign-windows/), [GlobalSign GCC R46 OV TLS CA 2025](https://www.tbs-certificates.co.uk/FAQ/en/gsgccr46ovtlsca2025.html). 모두 2차 출처이며 GlobalSign 원 공지는 확인하지 못했다.
- 인증서 유효기간 단축(SC-081): [DigiCert FAQ](https://www.digicert.com/faq/tls-ssl-certificate-validity), [Sectigo 200-day](https://www.sectigo.com/blog/200-day-ssl-certificate-expiration-risk), [SSL.com 47-day](https://www.ssl.com/article/preparing-for-47-day-ssl-tls-certificates/). 투표 원문(cabforum.org)은 열지 않았다.
- 전자잉크 운용 지침: [Good Display 사용 지침 뉴스](https://www.good-display.com/news/80.html), [Waveshare 10.85inch 매뉴얼(고전압 유지 경고)](https://www.waveshare.com/wiki/10.85inch_e-Paper_HAT+_Manual), [Waveshare 3.52inch 매뉴얼(180초·24시간)](https://waveshare.com/wiki/3.52inch_e-Paper_HAT_Manual). GDEY075T7 전용 사양서는 아니다.
- 코어덤프 API: [ESP-IDF Core Dump 가이드](https://docs.espressif.com/projects/esp-idf/en/v5.3.4/esp32c6/api-guides/core_dump.html), [`esp_core_dump.h`](https://sourcevu.sysprogs.com/espressif/esp-idf/files/components/espcoredump/include/esp_core_dump.h). 구현 전에 설치된 v5.5.5 헤더로 다시 확인한다.
- data.go.kr 인증키 기한 만료 안내: [공공데이터포털 이용 가이드](https://www.data.go.kr/ugs/selectPublicDataUseGuideMetView.do)(만료 시 이용 기간 확인·갱신 안내, 개발계정·운영계정 구분).
- KIS 토큰 수명·발급 제한: [KIS Developers 토큰 만료 처리 절차](https://apiportal.koreainvestment.com/provider-doc4), [AlgoLab KIS 토큰 트러블슈팅(2차 출처)](https://algolab.co.kr/blog/kis-api-access-token-expiry-refresh-2026). 개인 REST 토큰 24시간·1분 1회 발급 제한은 2차 출처 기준이다. 코드는 응답의 만료 시각을 쓰므로(`Fetcher.cpp:326` `EnsureKisToken`) 수명 값에 의존하지 않는다.

## 9. 미확인·BLOCKED

- **미확인(문서)**: GlobalSign의 R3 이전 1차 공지, data.go.kr과 KIS가 실제로 언제 어떤 체인으로 바꿀지(예측 불가), data.go.kr 개발계정 활용기간·연장 규정 원문, KIS 앱키 유효기간 원문, KIS 2026-10-29 "결과값 제공사항 변경" 상세(로그인 필요, docs/10에 이미 기록), GDEY075T7 사양서의 정격 갱신 수명.
- **BLOCKED_HW**: 모든 장기 soak(S1~S4), 공유기 WAN 차단 시험, 실제 코어덤프 생성/삭제, 충전 전류, 배터리 72h, sleep/wake 100회, 패널 잔상 100회.
- **BLOCKED_CREDENTIALS**: 없음. 기존 로컬 개인 설정 헤더를 쓰며 키를 채팅·커밋에 요구하지 않는다.
- 이 문서의 하루 갱신 수, NVS 마모 수명, TLS RAM 사용량은 **추정치**다. 실측 전에는 합격 기준으로 쓰지 않는다.
