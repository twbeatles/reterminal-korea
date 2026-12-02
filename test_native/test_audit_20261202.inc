// 2026-12-02 감사 후속 수정 회귀 테스트 (ISSUE-001~003, 토큰 상한, 절기표 범위).
#include "../src/app/PassArbiter.h"

// ISSUE-001: 한 loop() 패스에서는 처음 발생한 트리거만 사이클을 가져간다.
void test_pass_arbiter_single_cycle_per_pass() {
  app::PassArbiter a;
  TEST_ASSERT_TRUE(a.Available());
  TEST_ASSERT_TRUE(a.ServeIf(true));  // 첫 트리거가 패스를 가져간다
  TEST_ASSERT_FALSE(a.Available());
  TEST_ASSERT_FALSE(a.ServeIf(true));   // 두 번째 트리거는 다음 패스로 이연
  TEST_ASSERT_FALSE(a.ServeIf(false));  // 발생하지 않은 트리거는 소모하지 않는다
  a.NextPass();
  TEST_ASSERT_TRUE(a.Available());
  TEST_ASSERT_FALSE(a.ServeIf(false));  // miss 뒤에도 패스는 비어 있다
  TEST_ASSERT_TRUE(a.Available());
  TEST_ASSERT_TRUE(a.ServeIf(true));
  a.NextPass();
  TEST_ASSERT_TRUE(a.ServeIf(true));
}

// ISSUE-002: 링크 실패는 시도 시각만 기록하고 서버 재시도 예산을 소모하지 않는다.
void test_link_down_preserves_retry_budget() {
  const int64_t now = Kst("2026-11-02 12:00");
  app::AppState st;
  st.settings = ConfiguredSettings();
  // 기존 서버 백오프: 1회 실패, 재시도 마감은 미래.
  app::MarkResult(st, Provider::KmaNow, Outcome::ProviderError, now, true, -1, 0);
  const int attempts_before = st.providers[(int)Provider::KmaNow].attempts;
  const int64_t backoff_before =
      st.providers[(int)Provider::KmaNow].retry_after_utc;
  TEST_ASSERT_EQUAL_INT(1, attempts_before);
  TEST_ASSERT_TRUE(backoff_before > now);
  app::MarkLinkDown(st, Provider::KmaNow, now);
  const auto& s = st.providers[(int)Provider::KmaNow];
  TEST_ASSERT_EQUAL_INT(attempts_before, s.attempts);  // 예산 불변
  TEST_ASSERT_EQUAL_INT64(backoff_before, s.retry_after_utc);  // 서버 백오프 유지
  TEST_ASSERT_EQUAL_INT64(now, s.last_attempt_utc);  // 시도 시각은 기록
  TEST_ASSERT_EQUAL((int)Outcome::ProviderError, (int)s.last_outcome);
  // 기존 서버 백오프는 여전히 다음 시도를 늦춘다(선행 판정 존중).
  TEST_ASSERT_TRUE(app::NextAttemptUtc(st, Provider::KmaNow, now, true) > now);
  // 서버 판정이 없는 링크 실패: 복구 즉시 재시도한다.
  app::AppState fresh;
  fresh.settings = ConfiguredSettings();
  app::MarkLinkDown(fresh, Provider::KmaNow, now);
  const auto& f = fresh.providers[(int)Provider::KmaNow];
  TEST_ASSERT_EQUAL_INT(0, f.attempts);
  TEST_ASSERT_EQUAL_INT64(0, f.retry_after_utc);
  TEST_ASSERT_EQUAL_INT64(now, f.last_attempt_utc);
  TEST_ASSERT_TRUE(app::NextAttemptUtc(fresh, Provider::KmaNow, now, true) <= now);
}

// KIS 토큰 상한: 초과 토큰은 잘라 쓰지 않고 ProviderError로 처리한다.
void test_kis_token_oversize_is_error_not_truncation() {
  FetchContext ctx = Ctx("2026-11-02 12:00");
  const std::string big(app::kKisTokenCap + 100, 'x');
  const std::string body = "{\"access_token\":\"" + big + "\",\"expires_in\":86400}";
  char tok[app::kKisTokenCap] = {0};
  Outcome o = Outcome::Ok;
  const int64_t exp = pj::KisToken(200, body.c_str(), body.size(), ctx, tok,
                                   sizeof(tok), o);
  TEST_ASSERT_TRUE(exp < 0);
  TEST_ASSERT_EQUAL((int)Outcome::ProviderError, (int)o);
  TEST_ASSERT_EQUAL(0, tok[0]);  // 잘린 토큰을 절대 보관하지 않는다
  // 경계: 상한-1 길이는 정상 처리된다.
  const std::string fit(app::kKisTokenCap - 1, 'y');
  const std::string body2 = "{\"access_token\":\"" + fit + "\",\"expires_in\":86400}";
  const int64_t exp2 = pj::KisToken(200, body2.c_str(), body2.size(), ctx, tok,
                                    sizeof(tok), o);
  TEST_ASSERT_EQUAL((int)Outcome::Ok, (int)o);
  TEST_ASSERT_TRUE(exp2 > ctx.fetched_utc);
  TEST_ASSERT_EQUAL_STRING(fit.c_str(), tok);
}

// 관심종목 중복 정책 통일: (종목, 시장) 쌍 단위. 모든 입력 경로의 단일 검사 지점은 ParseWatchlist다.
void test_watchlist_pair_duplicates() {
  using settings::Validation;
  WatchItem w[kMaxWatchlist];
  size_t n = 0;
  // 정확히 같은 쌍은 거부한다(텍스트 경로 포함).
  TEST_ASSERT_EQUAL((int)Validation::BadWatchlist,
                    (int)settings::ParseWatchlist("005930,005930", w, kMaxWatchlist, n));
  TEST_ASSERT_EQUAL((int)Validation::BadWatchlist,
                    (int)settings::ParseWatchlist("005930:KRX,005930", w, kMaxWatchlist, n));
  // 다른 시장의 같은 종목은 허용한다(KRX와 NXT 시세가 다르다).
  TEST_ASSERT_EQUAL((int)Validation::Ok,
                    (int)settings::ParseWatchlist("005930:KRX,005930:NXT", w, kMaxWatchlist, n));
  TEST_ASSERT_EQUAL(2, (int)n);
  // 백업 가져오기도 같은 정책이다.
  Settings base = settings::DefaultSettings();
  char bad[24];
  const char* dup = "{\"format\":\"kdash-backup\",\"version\":1,\"watchlist\":[\"005930\",\"005930\"]}";
  TEST_ASSERT_EQUAL((int)portal::ImportResult::BadValue,
                    (int)portal::ImportBackup(dup, base, bad, sizeof(bad)));
  const char* cross =
      "{\"format\":\"kdash-backup\",\"version\":1,\"watchlist\":[\"005930:KRX\",\"005930:NXT\"]}";
  TEST_ASSERT_EQUAL((int)portal::ImportResult::Ok,
                    (int)portal::ImportBackup(cross, base, bad, sizeof(bad)));
  TEST_ASSERT_EQUAL(2, (int)base.watch_count);
}

void test_watchlist_row_editor_allows_cross_market() {
  using namespace kdash;
  using namespace kdash::portal;
  using namespace lantest;
  TestRng rng(62);
  Settings s = FullSettings();
  PortalHandler h(s, rng, 0);
  h.UseLan(Hosts(), 600);
  const std::string cookie = Login(h, 1);
  FormField edit[] = {{"sec", "watch"}, {"watch_rows", "1"},
                      {"sym0", "005930"}, {"mkt0", "0"},
                      {"sym1", "005930"}, {"mkt1", "1"}};
  Request r = Req(Method::Post, "/save", edit, 6);
  r.cookie = cookie.c_str();
  r.csrf = h.Csrf();
  Response res = h.Handle(r, 3);
  TEST_ASSERT_EQUAL(200, res.status);
  TEST_ASSERT_TRUE(h.HasPendingSave());
  TEST_ASSERT_EQUAL(2, (int)h.Pending().watch_count);
  TEST_ASSERT_EQUAL((int)Market::Krx, (int)h.Pending().watchlist[0].market);
  TEST_ASSERT_EQUAL((int)Market::Nxt, (int)h.Pending().watchlist[1].market);
}

// 절기표 범위: 표가 다루는 연도를 코드로 조회할 수 있다.
void test_solar_terms_cover_range() {
  TEST_ASSERT_TRUE(terms::CoversYear(2026));
  TEST_ASSERT_TRUE(terms::CoversYear(2027));
  TEST_ASSERT_TRUE(terms::CoversYear(2028));
  TEST_ASSERT_FALSE(terms::CoversYear(2025));
  TEST_ASSERT_FALSE(terms::CoversYear(2029));
  // 표는 날짜 오름차순이므로 양 끝 항목이 범위를 정한다.
  TEST_ASSERT_TRUE(terms::Count() > 0);
  TEST_ASSERT_EQUAL(2026, terms::At(0).year);
  TEST_ASSERT_EQUAL(2028, terms::At(terms::Count() - 1).year);
}
