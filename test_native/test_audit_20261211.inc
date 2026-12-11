// 2026-12-11 감사(ISSUE-A1 잔여 리스크) 회귀 테스트.
//
// 단일 RunCycle이 Wi-Fi 연결 대기(최대 kWifiAttemptTimeoutMs)와 패스 예산을
// 소모하는 동안에도 버튼·LAN 포털 입력이 유실되지 않는다는 계약을 Host에서
// 고정한다. loop() 본체는 Arduino 전용이라 Host에서 실행할 수 없으므로,
// loop()가 의존하는 실제 부품(디코더·중재자·포털 액션 큐·오케스트레이터)을
// 두 패스 시나리오로 엮어 검증한다.
#include "../src/app/PassArbiter.h"
#include "../src/drivers/ButtonDecoder.h"
#include "../src/provision/PortalHandler.h"

// ISSUE-A1(a): 20초 연결 지연 사이클도 끝까지 수행되고, 버튼 디코더는 다음
// 패스에서 새 입력을 받는다(고착·중복 없음). PassArbiter가 패스를 버튼에
// 넘긴 뒤 LAN/순환/타이머가 다음 패스로 이연된다는 순서 계약도 함께 고정한다.
void test_a1_long_connect_cycle_bounded_and_button_resumes() {
  using namespace kdash;
  // 패스 1: 눌림→뗌이 ShortKey0 하나로 디코딩된다.
  ButtonDecoder dec;
  TEST_ASSERT_EQUAL((int)ButtonEvent::None, (int)dec.Feed({0, 0x01}));
  TEST_ASSERT_EQUAL((int)ButtonEvent::None, (int)dec.Feed({120, 0x01}));
  TEST_ASSERT_EQUAL((int)ButtonEvent::ShortKey0, (int)dec.Feed({200, 0x00}));
  // 버튼이 패스를 차지하면 같은 패스의 다른 트리거는 다음 패스로 밀린다.
  app::PassArbiter arb;
  TEST_ASSERT_TRUE(arb.Available());
  TEST_ASSERT_TRUE(arb.ServeIf(true));
  TEST_ASSERT_FALSE(arb.Available());
  TEST_ASSERT_FALSE(arb.ServeIf(true));

  app::AppState st;
  st.settings = settings::DefaultSettings();
  strcpy(st.settings.providers.kma_key, "AUDIT-FAKE-KEY");
  st.providers[(int)Provider::KmaForecast].auth_blocked = true;
  st.providers[(int)Provider::KmaForecast].retry_after_utc = INT64_MAX / 2;
  app::Snapshot sn;
  app::KisSession kis;
  FakeStorage storage;
  FakeHttp http;
  CycleFake p;
  http.On("getUltraSrtNcst", 200, "kma_ultra_ok.json");
  p.connect_ms = net::kWifiAttemptTimeoutMs;  // Wi-Fi 최대 대기 시뮬레이션
  app::RunCycle(power::CycleWake::Button, ButtonEvent::ShortKey0, st, sn, kis,
                &http, storage, 0, "test", p);
  TEST_ASSERT_EQUAL(1, p.connects);
  TEST_ASSERT_EQUAL(1, p.renders);
  TEST_ASSERT_FALSE(st.display_failed);
  TEST_ASSERT_TRUE(p.beats >= 3);  // 블로킹 대기 중에도 와치독 급식
  TEST_ASSERT_EQUAL_UINT32(net::kWifiAttemptTimeoutMs, p.ms);  // 상한 내 종료
  TEST_ASSERT_EQUAL(0, p.portals);  // 짧은 눌림은 포털을 열지 않는다

  // 패스 2: 디코더는 새 눌림을 정상적으로 한 번만 보고한다.
  arb.NextPass();
  TEST_ASSERT_TRUE(arb.Available());
  TEST_ASSERT_EQUAL((int)ButtonEvent::None, (int)dec.Feed({300, 0x00}));
  TEST_ASSERT_EQUAL((int)ButtonEvent::None, (int)dec.Feed({400, 0x01}));
  TEST_ASSERT_EQUAL((int)ButtonEvent::None, (int)dec.Feed({520, 0x01}));
  TEST_ASSERT_EQUAL((int)ButtonEvent::ShortKey0, (int)dec.Feed({600, 0x00}));
  const int retains_before = p.retains;
  app::RunCycle(power::CycleWake::Timer, ButtonEvent::None, st, sn, kis, &http,
                storage, 0, "test", p);
  TEST_ASSERT_EQUAL(retains_before + 1, p.retains);  // 다음 패스 사이클 정상 수행
}

// ISSUE-A1(b): 버튼이 차지한 패스에서 포털 폴을 통째로 건너뛰어도 대기 중인
// LAN "지금 새로고침" 액션은 유실되지 않고, 예산 소진 패스가 끝난 뒤에도
// 다음 패스에서 한 번만 수거된다.
void test_a1_skipped_portal_poll_loses_no_refresh_action() {
  using namespace kdash;
  using namespace kdash::portal;
  using namespace lantest;
  TestRng rng(77);
  Settings s = FullSettings();
  PortalHandler h(s, rng, 0);
  h.UseLan(Hosts(), 0);  // 상시 모드: 만료 없음
  const std::string cookie = Login(h, 1);
  Request r = Req(Method::Post, "/refresh");
  r.cookie = cookie.c_str();
  r.csrf = h.Csrf();
  TEST_ASSERT_EQUAL(200, h.Handle(r, 2).status);  // LAN에서 새로고침 요청 도착

  // 패스 1: 버튼이 패스를 차지 → 포털 폴을 통째로 건너뜀(수거 시도 없음).
  app::PassArbiter arb;
  TEST_ASSERT_TRUE(arb.ServeIf(true));
  app::AppState st;
  st.settings = settings::DefaultSettings();
  strcpy(st.settings.providers.kma_key, "AUDIT-FAKE-KEY");
  app::Snapshot sn;
  app::KisSession kis;
  FakeStorage storage;
  FakeHttp http;  // 규칙 없음: fetch 단계 진입 자체가 없어야 한다
  CycleFake p;
  p.connect_ms = 60001;  // 연결 stall로 패스 예산 소진 시뮬레이션
  app::RunCycle(power::CycleWake::Button, ButtonEvent::ShortKey0, st, sn, kis,
                &http, storage, 0, "test", p);
  TEST_ASSERT_EQUAL(1, p.connects);
  TEST_ASSERT_EQUAL(0, (int)http.urls.size());  // 예산 소진: fetch 미진입
  // 건너뛴 폴에서 유실 없음: 액션이 그대로 대기했다가 한 번만 수거된다.
  TEST_ASSERT_EQUAL((int)PortalAction::Refresh, (int)h.TakeAction());
  TEST_ASSERT_EQUAL((int)PortalAction::None, (int)h.TakeAction());

  // 패스 2: 이연된 포털 트리거가 다음 패스를 차지한다.
  arb.NextPass();
  TEST_ASSERT_TRUE(arb.Available());
  TEST_ASSERT_TRUE(arb.ServeIf(true));
}
