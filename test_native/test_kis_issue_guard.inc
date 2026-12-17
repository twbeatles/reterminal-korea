// KIS tokenP 1-minute guard across POWERON reboots.
// Regression: the 2026-12-15 device log showed provider=6 (KisPrice)
// RATE_LIMITED http=403 right after a fast EN-reset reboot. POWERON resets
// wipe the RAM/RTC KIS session (BootTrackReset clears the RTC blob and
// RestoreRuntime skips the restore), so the in-memory 65s issuance guard
// cannot cover rapid reboots and a doomed second tokenP request goes out
// (server answers EGW00133 "1분당 1회"). The issuance attempt timestamp
// (UTC epoch, not a secret) must survive reboots in NVS so the guard holds.
static void SetupKisGuardState(app::AppState& st, size_t watch) {
  st.settings = settings::DefaultSettings();
  st.settings.providers.fsc_enabled = false;
  st.settings.providers.kis_enabled = true;
  strcpy(st.settings.providers.kis_app_key, "FAKEAPPKEY0000000");
  strcpy(st.settings.providers.kis_app_secret, "FAKEAPPSECRET000000");
  for (size_t i = 0; i < watch; i++) strcpy(st.settings.watchlist[i].symbol, "005930");
  st.settings.watch_count = watch;
}

void test_kis_fast_reboot_does_not_reissue_within_guard() {
  // First boot (Monday regular session): token issued at T.
  const int64_t t1 = Kst("2026-11-02 10:00");
  app::AppState st1;
  SetupKisGuardState(st1, 1);
  app::Snapshot snap1;
  app::KisSession kis1;
  FakeHttp http1;
  http1.On("oauth2/tokenP", 200, "kis_token_ok.json");
  http1.On("inquire-price", 200, "kis_ok.json");
  http1.On("inquire-index-price", 200, "kis_index_ok.json");
  app::PassLog log1;
  FetchContext ctx1 = Ctx("2026-11-02 10:00");
  app::RunFetchPass(st1, snap1, kis1, http1, net::kCaBundlePem, ctx1, true, 0, &log1);
  TEST_ASSERT_EQUAL(1, http1.Count("oauth2/tokenP"));
  TEST_ASSERT_EQUAL_INT64(t1, kis1.last_issue_attempt_utc);
  // The cycle records the attempt that was actually sent (mirrors RunCycle).
  FakeStorage storage;
  app::NoteKisIssueAttempt(storage, kis1.last_issue_attempt_utc);

  // POWERON reboot 30s later: RAM/RTC session is gone, only NVS survives.
  // The seeded guard must suppress the second tokenP request.
  app::AppState st2;
  SetupKisGuardState(st2, 1);
  app::Snapshot snap2;
  app::KisSession kis2;
  TEST_ASSERT_TRUE(app::SeedKisIssueGuard(storage, kis2));
  TEST_ASSERT_EQUAL_INT64(t1, kis2.last_issue_attempt_utc);
  FakeHttp http2;
  http2.On("oauth2/tokenP", 200, "kis_token_ok.json");
  http2.On("inquire-price", 200, "kis_ok.json");
  http2.On("inquire-index-price", 200, "kis_index_ok.json");
  FetchContext ctx2 = Ctx("2026-11-02 10:00");
  ctx2.now_utc += 30;
  ctx2.fetched_utc += 30;
  app::PassLog log2;
  app::RunFetchPass(st2, snap2, kis2, http2, net::kCaBundlePem, ctx2, true, 0, &log2);
  TEST_ASSERT_EQUAL(0, http2.Count("oauth2/tokenP"));
  bool saw_rate_limited = false;
  for (int i = 0; i < log2.count; i++) {
    if (log2.entries[i].provider == Provider::KisPrice &&
        log2.entries[i].outcome == Outcome::RateLimited)
      saw_rate_limited = true;
  }
  TEST_ASSERT_TRUE(saw_rate_limited);
}

void test_kis_issue_stamp_roundtrip_and_rejects_garbage() {
  FakeStorage storage;
  app::KisSession kis;
  TEST_ASSERT_FALSE(app::SeedKisIssueGuard(storage, kis));  // missing key
  TEST_ASSERT_EQUAL_INT64(0, kis.last_issue_attempt_utc);
  const int64_t t = Kst("2026-11-02 10:00");
  app::NoteKisIssueAttempt(storage, t);
  TEST_ASSERT_TRUE(app::SeedKisIssueGuard(storage, kis));
  TEST_ASSERT_EQUAL_INT64(t, kis.last_issue_attempt_utc);
  TEST_ASSERT_FALSE(app::SeedKisIssueGuard(storage, kis));  // already current
  // A newer in-memory value (e.g. RTC restore raced ahead) wins.
  kis.last_issue_attempt_utc = t + 10;
  TEST_ASSERT_FALSE(app::SeedKisIssueGuard(storage, kis));
  TEST_ASSERT_EQUAL_INT64(t + 10, kis.last_issue_attempt_utc);
  // Short records are ignored.
  const uint8_t short_rec[] = {1, 2, 3};
  TEST_ASSERT_TRUE(storage.write_atomic(app::kKisIssueStampKey, short_rec, sizeof(short_rec)));
  app::KisSession fresh;
  TEST_ASSERT_FALSE(app::SeedKisIssueGuard(storage, fresh));
  TEST_ASSERT_EQUAL_INT64(0, fresh.last_issue_attempt_utc);
  // Zero/non-positive records are ignored.
  const uint8_t zero_rec[8] = {0};
  TEST_ASSERT_TRUE(storage.write_atomic(app::kKisIssueStampKey, zero_rec, sizeof(zero_rec)));
  TEST_ASSERT_FALSE(app::SeedKisIssueGuard(storage, fresh));
  TEST_ASSERT_EQUAL_INT64(0, fresh.last_issue_attempt_utc);
  // Restoring the valid stamp still works afterwards.
  app::NoteKisIssueAttempt(storage, t);
  TEST_ASSERT_TRUE(app::SeedKisIssueGuard(storage, fresh));
  TEST_ASSERT_EQUAL_INT64(t, fresh.last_issue_attempt_utc);
}

void test_kis_token_1min_rejection_is_rate_limited_and_seeds_guard() {
  // EGW00133 end-to-end: the server answers tokenP with 403 "1분당 1회".
  // It must be RateLimited (never AuthError/auth_blocked), no quote may be
  // attempted, and the *sent* attempt must still seed the reboot guard —
  // the server counts it toward the per-minute window either way.
  const int64_t t1 = Kst("2026-11-02 10:00");
  app::AppState st1;
  SetupKisGuardState(st1, 1);
  app::Snapshot snap1;
  app::KisSession kis1;
  FakeHttp http1;
  http1.On("oauth2/tokenP", 403, "kis_token_1min.json");
  http1.On("inquire-price", 200, "kis_ok.json");
  app::PassLog log1;
  FetchContext ctx1 = Ctx("2026-11-02 10:00");
  app::RunFetchPass(st1, snap1, kis1, http1, net::kCaBundlePem, ctx1, true, 0, &log1);
  TEST_ASSERT_EQUAL(1, http1.Count("oauth2/tokenP"));
  TEST_ASSERT_EQUAL(0, http1.Count("inquire-price"));
  TEST_ASSERT_EQUAL('\0', kis1.token[0]);
  TEST_ASSERT_EQUAL_INT64(t1, kis1.last_issue_attempt_utc);
  const auto& ps = st1.providers[(int)Provider::KisPrice];
  TEST_ASSERT_EQUAL((int)Outcome::RateLimited, (int)ps.last_outcome);
  TEST_ASSERT_FALSE(ps.auth_blocked);
  TEST_ASSERT_TRUE(ps.retry_after_utc > t1);
  TEST_ASSERT_FALSE(snap1.has_kis[0]);

  // A reboot 30s later must still suppress the next tokenP request.
  FakeStorage storage;
  app::NoteKisIssueAttempt(storage, kis1.last_issue_attempt_utc);
  app::AppState st2;
  SetupKisGuardState(st2, 1);
  app::Snapshot snap2;
  app::KisSession kis2;
  TEST_ASSERT_TRUE(app::SeedKisIssueGuard(storage, kis2));
  FakeHttp http2;
  http2.On("oauth2/tokenP", 200, "kis_token_ok.json");
  http2.On("inquire-price", 200, "kis_ok.json");
  FetchContext ctx2 = Ctx("2026-11-02 10:00");
  ctx2.now_utc += 30;
  ctx2.fetched_utc += 30;
  app::PassLog log2;
  app::RunFetchPass(st2, snap2, kis2, http2, net::kCaBundlePem, ctx2, true, 0, &log2);
  TEST_ASSERT_EQUAL(0, http2.Count("oauth2/tokenP"));
}
