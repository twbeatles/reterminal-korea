#pragma once
// PassArbiter: single-cycle-per-pass gate for loop() (ISSUE-001).
//
// A loop() pass evaluates up to four cycle triggers (button, LAN portal tick,
// auto-rotation, 30 s timer). Each RunCycle can block for tens of seconds
// (fetch budget + Wi-Fi connect + render), so running several in one pass
// stalls button and portal handling. The arbiter grants the pass to the first
// trigger that fires; the rest are re-evaluated on the next pass.
//
// Trigger priority is the evaluation order in loop(): button > LAN portal
// tick > auto-rotation > 30 s timer. The button block runs first every pass,
// so a decoded event always claims a fresh pass; the rest are re-evaluated
// on the next pass.
//
// Deferral is lossless: every trigger is level- or time-based. The button
// decoder simply resumes on the next pass (it is polled every pass, never
// from inside a cycle), the LAN tick is skipped whole (no action is consumed),
// rotation is pure recomputation, and the timer is wall-clock based.
// The watchdog is fed inside RunCycle, so this gate bounds input latency only.
namespace kdash {
namespace app {

class PassArbiter {
 public:
  // Claims the pass when `fired` is true. Returns true only for the first
  // fired trigger of the pass; the caller may run its cycle only then.
  // A non-firing trigger never consumes the pass.
  bool ServeIf(bool fired) {
    if (!fired || served_) return false;
    served_ = true;
    return true;
  }
  // True while no trigger has claimed this pass. Use it to skip evaluations
  // with side effects (e.g. the LAN portal poll, which consumes actions).
  bool Available() const { return !served_; }
  // Starts the next loop() pass.
  void NextPass() { served_ = false; }

 private:
  bool served_ = false;
};

}  // namespace app
}  // namespace kdash
