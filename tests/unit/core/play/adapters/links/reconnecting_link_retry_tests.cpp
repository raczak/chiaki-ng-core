#include "tests/support/enum_printing.hpp"
#include "tests/unit/core/play/adapters/links/reconnecting_link_rig.hpp"

#include <gtest/gtest.h>

#include <chrono>
#include <cstdint>
#include <vector>

namespace play_test {
namespace {

namespace play = libchiaking::play;
namespace rp = libchiaking::net::protocol::remote_play;
using ReconnectingRig = reconnecting_links::Rig;

class ReconnectingLinkRetry : public ::testing::Test {
 protected:
  void SetUp() override {
    ASSERT_TRUE(rig_.link().start());
    ASSERT_EQ(rig_.link().state(), rp::StreamState::establishing_route);
    rig_.current().fail(rp::StreamError::ctrl_timeout);
    ASSERT_EQ(rig_.sink().failures(), 0U);
    ASSERT_EQ(rig_.sink().states(),
              std::vector{rp::StreamState::establishing_route});
    ASSERT_TRUE(rig_.link().pump_once());
  }

  auto rig() -> ReconnectingRig& { return rig_; }

 private:
  ReconnectingRig rig_;
};

TEST_F(ReconnectingLinkRetry, WakesTheConsoleAndAnnouncesTheNextAttempt) {
  EXPECT_EQ(rig().watcher().wakes(), 1U);
  ASSERT_EQ(rig().watcher().tries().size(), 1U);
  const auto& first = rig().watcher().tries()[0];
  EXPECT_EQ(first.attempt, 2U);
  EXPECT_TRUE(first.woke);
  EXPECT_FALSE(first.reconnecting);
  EXPECT_EQ(first.rest, play::StartPolicy::rest_between_attempts);
}

TEST_F(ReconnectingLinkRetry, ReleasesTheFailedAttemptAndStaysConnecting) {
  EXPECT_EQ(rig().script().stopped(), 1U);
  EXPECT_EQ(rig().script().destroyed(), 1U);
  EXPECT_EQ(rig().link().state(), rp::StreamState::establishing_route);
}

TEST_F(ReconnectingLinkRetry, TakesOnlyWhatNeedsNoAttemptWhileResting) {
  EXPECT_TRUE(rig().link().report_video_loss(1, 2));
  const auto refused = rig().link().request_idr();
  ASSERT_FALSE(refused);
  EXPECT_EQ(refused.error(), rp::StreamError::invalid_state);
  EXPECT_TRUE(rig().link().wait(std::chrono::milliseconds{1}));
  EXPECT_TRUE(rig().link().wait(std::chrono::milliseconds{0}));
}

TEST_F(ReconnectingLinkRetry, OpensTheNextAttemptOnceTheRestIsOver) {
  rig().clock().advance(std::chrono::milliseconds{1999});
  EXPECT_TRUE(rig().link().pump_once());
  EXPECT_EQ(rig().script().opened(), 1U);
  rig().clock().advance(std::chrono::milliseconds{1});
  EXPECT_TRUE(rig().link().pump_once());
  EXPECT_EQ(rig().script().opened(), 2U);
  EXPECT_EQ(rig().link().state(), rp::StreamState::establishing_route);
}

TEST_F(ReconnectingLinkRetry, WaitsForAWokenConsoleThatRefusesTheSession) {
  const auto refuse_after_a_rest = [this] {
    rig().clock().advance(play::StartPolicy::rest_between_attempts);
    ASSERT_TRUE(rig().link().pump_once());
    rig().current().fail(rp::StreamError::session_init_refused);
    ASSERT_TRUE(rig().link().pump_once());
  };
  const auto rests =
      static_cast<std::uint32_t>(play::StartPolicy::default_waking_wait /
                                 play::StartPolicy::rest_between_attempts);
  for (std::uint32_t rest = 1; rest < rests; ++rest) {
    SCOPED_TRACE(rest);
    refuse_after_a_rest();
    EXPECT_EQ(rig().sink().failures(), 0U);
  }
  EXPECT_EQ(rig().watcher().tries().size(), rests);
  EXPECT_EQ(rig().watcher().wakes(), 1U);
  refuse_after_a_rest();
  EXPECT_EQ(rig().watcher().tries().size(), rests);
  EXPECT_EQ(rig().sink().failures(), 1U);
}

TEST_F(ReconnectingLinkRetry, HoldsTheNextAttemptWhileTheConsoleSaysItWakes) {
  using Heard = play::ReconnectingLink::Watcher::Heard;
  rig().watcher().says(Heard::waking);
  for (int second = 1; second < 30; ++second) {
    rig().clock().advance(std::chrono::seconds{1});
    ASSERT_TRUE(rig().link().pump_once());
  }
  EXPECT_EQ(rig().script().opened(), 1U);
  EXPECT_EQ(rig().link().state(), rp::StreamState::establishing_route);
  rig().watcher().says(Heard::ready);
  EXPECT_TRUE(rig().link().pump_once());
  EXPECT_EQ(rig().script().opened(), 2U);
}

TEST(ReconnectingLinkAwake, WaitsForAConsoleThatIsOnButNotAcceptingYet) {
  ReconnectingRig rig;
  rig.watcher().says(play::ReconnectingLink::Watcher::Heard::ready);
  ASSERT_TRUE(rig.link().start());
  rig.current().fail(rp::StreamError::session_init_refused);
  ASSERT_TRUE(rig.link().pump_once());
  EXPECT_EQ(rig.sink().failures(), 0U);
  ASSERT_TRUE(rig.link().pump_once());
  EXPECT_EQ(rig.script().opened(), 2U);
  for (int refusals = 0; refusals < 5; ++refusals) {
    rig.current().fail(rp::StreamError::session_init_refused);
    ASSERT_TRUE(rig.link().pump_once());
    rig.clock().advance(play::StartPolicy::rest_between_attempts);
    ASSERT_TRUE(rig.link().pump_once());
  }
  EXPECT_EQ(rig.sink().failures(), 0U);
  EXPECT_EQ(rig.watcher().wakes(), 1U);
  rig.current().stream();
  EXPECT_EQ(rig.link().state(), rp::StreamState::streaming);
}

TEST_F(ReconnectingLinkRetry, OpensAtOnceWhenTheConsoleSaysItIsReady) {
  using Heard = play::ReconnectingLink::Watcher::Heard;
  rig().watcher().says(Heard::ready);
  rig().clock().advance(std::chrono::milliseconds{1});
  EXPECT_TRUE(rig().link().pump_once());
  EXPECT_EQ(rig().script().opened(), 2U);
}

TEST_F(ReconnectingLinkRetry, RestsBetweenAttemptsOnceTheConsoleWasReady) {
  using Heard = play::ReconnectingLink::Watcher::Heard;
  rig().watcher().says(Heard::ready);
  ASSERT_TRUE(rig().link().pump_once());
  rig().current().fail(rp::StreamError::session_init_refused);
  ASSERT_TRUE(rig().link().pump_once());
  const auto listened = rig().watcher().listened();
  EXPECT_TRUE(rig().link().pump_once());
  EXPECT_EQ(rig().script().opened(), 2U);
  rig().clock().advance(play::StartPolicy::rest_between_attempts);
  EXPECT_TRUE(rig().link().pump_once());
  EXPECT_EQ(rig().script().opened(), 3U);
  EXPECT_EQ(rig().watcher().listened(), listened);
}

TEST_F(ReconnectingLinkRetry, TriesAnywayOnceTheWakingWaitIsOver) {
  using Heard = play::ReconnectingLink::Watcher::Heard;
  rig().watcher().says(Heard::waking);
  rig().clock().advance(play::StartPolicy::default_waking_wait -
                        std::chrono::seconds{1});
  ASSERT_TRUE(rig().link().pump_once());
  EXPECT_EQ(rig().script().opened(), 1U);
  rig().clock().advance(std::chrono::seconds{1});
  ASSERT_TRUE(rig().link().pump_once());
  EXPECT_EQ(rig().script().opened(), 2U);
}

TEST_F(ReconnectingLinkRetry, ReconnectsWithoutWakingAfterAStreamFails) {
  rig().clock().advance(play::StartPolicy::rest_between_attempts);
  ASSERT_TRUE(rig().link().pump_once());
  ASSERT_EQ(rig().script().opened(), 2U);
  rig().current().stream();
  rig().current().fail(rp::StreamError::ctrl_timeout);
  EXPECT_TRUE(rig().link().pump_once());
  EXPECT_EQ(rig().watcher().wakes(), 1U);
  ASSERT_EQ(rig().watcher().tries().size(), 2U);
  const auto& second = rig().watcher().tries()[1];
  EXPECT_EQ(second.attempt, 3U);
  EXPECT_FALSE(second.woke);
  EXPECT_TRUE(second.reconnecting);
  EXPECT_EQ(rig().sink().failures(), 0U);
}

TEST(ReconnectingLinkReconnecting,
     ReconnectsAnInternetStreamTheConsoleWentSilentOn) {
  ReconnectingRig rig{play::Where::internet};
  ASSERT_TRUE(rig.link().start());
  rig.current().stream();
  rig.current().lose(play::LinkFailure::lost(
      rp::ActiveSessionFailure{rp::ActiveHandshakeState::ready,
                               rp::ActiveSessionError::peer_silent,
                               {},
                               {}}));
  EXPECT_TRUE(rig.link().pump_once());
  ASSERT_EQ(rig.watcher().tries().size(), 1U);
  EXPECT_TRUE(rig.watcher().tries()[0].reconnecting);
  EXPECT_FALSE(rig.watcher().tries()[0].woke);
  EXPECT_EQ(rig.sink().failures(), 0U);
}

class ReconnectingLinkOffline : public ::testing::Test {
 protected:
  void SetUp() override {
    ASSERT_TRUE(rig_.link().start());
    rig_.current().stream();
    rig_.current().lose(play::LinkFailure::lost(
        rp::ActiveSessionFailure{rp::ActiveHandshakeState::ready,
                                 rp::ActiveSessionError::peer_silent,
                                 {},
                                 {}}));
    ASSERT_TRUE(rig_.link().pump_once());
  }

  void fail_after(std::chrono::milliseconds rest, bool reached_network) {
    rig_.clock().advance(rest);
    ASSERT_TRUE(rig_.link().pump_once());
    if (reached_network)
      rig_.current().fail(rp::StreamError::ctrl_network_failure);
    else
      rig_.current().lose(play::LinkFailure{
          rp::FailureStage::psn_open, rp::StreamError::route_failed,
          play::PsnFailure{libchiaking::psn::remote_play::SessionError{
              .kind = libchiaking::psn::remote_play::SessionErrorKind::
                  transport_failure,
              .transport = libchiaking::platform::HttpError::disconnected}}});
    ASSERT_TRUE(rig_.link().pump_once());
  }

  void fail_offline() {
    fail_after(play::StartPolicy::rest_between_attempts, false);
  }

  auto rig() -> ReconnectingRig& { return rig_; }

 private:
  ReconnectingRig rig_{play::Where::internet};
};

TEST_F(ReconnectingLinkOffline, KeepsReconnectingWithoutCountingWhileOffline) {
  for (std::uint32_t attempt = 0;
       attempt < play::StartPolicy::reconnect_attempts + 1; ++attempt) {
    SCOPED_TRACE(attempt);
    fail_offline();
  }
  ASSERT_EQ(rig().watcher().tries().size(),
            play::StartPolicy::reconnect_attempts + 2);
  EXPECT_FALSE(rig().watcher().tries().front().offline);
  EXPECT_TRUE(rig().watcher().tries().back().offline);
  EXPECT_TRUE(rig().watcher().tries().back().reconnecting);
  EXPECT_EQ(rig().watcher().wakes(), 0U);
  EXPECT_EQ(rig().sink().failures(), 0U);
}

TEST_F(ReconnectingLinkOffline, CountsOfflineAttemptsOnceTheWaitIsOver) {
  fail_offline();
  fail_after(play::StartPolicy::offline_wait, false);
  fail_offline();
  EXPECT_EQ(rig().sink().failures(), 0U);
  fail_offline();
  EXPECT_EQ(rig().watcher().tries().size(), 4U);
  EXPECT_EQ(rig().sink().failures(), 1U);
}

TEST_F(ReconnectingLinkOffline,
       StartsTheWaitAgainOnceAnAttemptReachedTheNetwork) {
  fail_offline();
  fail_after(play::StartPolicy::offline_wait, true);
  EXPECT_FALSE(rig().watcher().tries().back().offline);
  for (int attempt = 0; attempt < 3; ++attempt) {
    SCOPED_TRACE(attempt);
    fail_offline();
  }
  EXPECT_TRUE(rig().watcher().tries().back().offline);
  EXPECT_EQ(rig().sink().failures(), 0U);
}

/// A console that takes time to leave rest mode, accepts a session it is not
/// ready to stream, then holds it for a minute after its client went away.
class StubbornConsole {
 public:
  using Seconds = std::chrono::seconds;

  explicit StubbornConsole(std::chrono::seconds in_use_wait)
      : rig_(play::Where::home, in_use_wait) {}

  /// Plays the start out; returns how long it took, or nothing on failure.
  auto play() -> std::optional<Seconds> {
    EXPECT_TRUE(rig_.link().start());
    for (Seconds now{0}; now < Seconds{300}; now += Seconds{1}) {
      if (attempts_ != rig_.script().opened()) {
        attempts_ = rig_.script().opened();
        if (answer(now)) return now;
      }
      if (!rig_.link().pump_once() || rig_.sink().failures() != 0)
        return std::nullopt;
      rig_.clock().advance(Seconds{1});
    }
    return std::nullopt;
  }

  auto rig() -> ReconnectingRig& { return rig_; }
  auto refusals() const -> int { return refusals_; }
  void already_awake_holding_until(Seconds until) { held_until_ = until; }

 private:
  auto answer(Seconds now) -> bool {
    if (now < held_until_) {
      ++refusals_;
      rig_.current().fail(rp::StreamError::session_init_in_use);
    } else if (held_until_ == Seconds{0} && now < ready_at) {
      rig_.current().fail(rp::StreamError::session_init_timeout);
    } else if (held_until_ == Seconds{0}) {
      held_until_ = now + holds_for;
      rig_.current().fail(rp::StreamError::ctrl_timeout);
    } else {
      rig_.current().stream();
      return true;
    }
    return false;
  }

  static constexpr Seconds ready_at{25};
  static constexpr Seconds holds_for{60};

  ReconnectingRig rig_;
  unsigned attempts_{};
  Seconds held_until_{0};
  int refusals_{};
};

TEST(ReconnectingLinkInUse, OnePressOutlastsTheSessionItLeftHalfOpen) {
  StubbornConsole console{std::chrono::seconds{90}};
  const auto took = console.play();
  ASSERT_TRUE(took);
  EXPECT_LE(*took, std::chrono::seconds{95});
  EXPECT_GT(console.refusals(), 6);
  EXPECT_EQ(console.rig().sink().failures(), 0U);
}

TEST(ReconnectingLinkInUse, GivesUpHalfWayWithoutTheWait) {
  StubbornConsole console{std::chrono::seconds{0}};
  EXPECT_FALSE(console.play());
}

TEST(ReconnectingLinkInUse, ASecondPressWaitsForTheFirstOnesSession) {
  StubbornConsole console{std::chrono::seconds{90}};
  console.already_awake_holding_until(std::chrono::seconds{58});
  const auto took = console.play();
  ASSERT_TRUE(took);
  EXPECT_LE(*took, std::chrono::seconds{65});
  EXPECT_EQ(console.rig().watcher().wakes(), 0U);
}

TEST(ReconnectingLinkInUse, TellsAnotherPlayerApartInTheEnd) {
  StubbornConsole console{std::chrono::seconds{90}};
  console.already_awake_holding_until(std::chrono::seconds{3600});
  EXPECT_FALSE(console.play());
  EXPECT_EQ(console.rig().sink().failures(), 1U);
  ASSERT_TRUE(console.rig().link().failure());
  EXPECT_EQ(console.rig().link().failure()->result(),
            rp::StreamError::session_init_in_use);
}

TEST(ReconnectingLinkHearing, WakesASleeperWithoutWaitingForTheTimeout) {
  using Heard = play::ReconnectingLink::Watcher::Heard;
  ReconnectingRig rig;
  ASSERT_TRUE(rig.link().start());
  ASSERT_TRUE(rig.link().pump_once());
  EXPECT_EQ(rig.watcher().wakes(), 0U);
  rig.watcher().says(Heard::waking);
  ASSERT_TRUE(rig.link().pump_once());
  EXPECT_EQ(rig.watcher().wakes(), 1U);
  EXPECT_EQ(rig.script().stopped(), 1U);
  ASSERT_EQ(rig.watcher().tries().size(), 1U);
  EXPECT_TRUE(rig.watcher().tries()[0].woke);
  EXPECT_EQ(rig.watcher().tries()[0].attempt, 2U);
  for (int second = 0; second < 25; ++second) {
    rig.clock().advance(std::chrono::seconds{1});
    ASSERT_TRUE(rig.link().pump_once());
  }
  EXPECT_EQ(rig.script().opened(), 1U) << "nothing knocks while it wakes";
  rig.watcher().says(Heard::ready);
  ASSERT_TRUE(rig.link().pump_once());
  EXPECT_EQ(rig.script().opened(), 2U);
  EXPECT_EQ(rig.watcher().wakes(), 1U);
  rig.current().stream();
  EXPECT_EQ(rig.sink().failures(), 0U);
}

TEST(ReconnectingLinkHearing, LeavesAnAttemptRunningOnAConsoleThatIsOn) {
  using Heard = play::ReconnectingLink::Watcher::Heard;
  ReconnectingRig rig;
  rig.watcher().says(Heard::ready);
  ASSERT_TRUE(rig.link().start());
  ASSERT_TRUE(rig.link().pump_once());
  ASSERT_TRUE(rig.link().pump_once());
  EXPECT_EQ(rig.watcher().listened(), 1U) << "one answer is enough";
  EXPECT_EQ(rig.watcher().wakes(), 0U);
  EXPECT_EQ(rig.script().opened(), 1U);
}

TEST(ReconnectingLinkHearing, KeepsTheAttemptWhenTheConsoleCannotBeWoken) {
  using Heard = play::ReconnectingLink::Watcher::Heard;
  ReconnectingRig rig;
  rig.watcher().refuse_to_wake();
  rig.watcher().says(Heard::waking);
  ASSERT_TRUE(rig.link().start());
  ASSERT_TRUE(rig.link().pump_once());
  ASSERT_TRUE(rig.link().pump_once());
  EXPECT_EQ(rig.watcher().wakes(), 1U);
  EXPECT_EQ(rig.script().stopped(), 0U);
  EXPECT_EQ(rig.sink().failures(), 0U);
}

TEST(ReconnectingLinkHearing, NeverListensUnderAStream) {
  using Heard = play::ReconnectingLink::Watcher::Heard;
  ReconnectingRig rig;
  ASSERT_TRUE(rig.link().start());
  rig.current().stream();
  rig.watcher().says(Heard::waking);
  ASSERT_TRUE(rig.link().pump_once());
  EXPECT_EQ(rig.watcher().listened(), 0U);
  EXPECT_EQ(rig.watcher().wakes(), 0U);
}

TEST(ReconnectingLinkHearing, LeavesAnInternetStartAlone) {
  ReconnectingRig rig{play::Where::internet};
  rig.watcher().says(play::ReconnectingLink::Watcher::Heard::waking);
  ASSERT_TRUE(rig.link().start());
  ASSERT_TRUE(rig.link().pump_once());
  EXPECT_EQ(rig.watcher().listened(), 0U);
  EXPECT_EQ(rig.script().stopped(), 0U);
}

TEST(ReconnectingLinkHearing, KnocksAgainSoonWhenAReadyConsoleTurnsItAway) {
  using Heard = play::ReconnectingLink::Watcher::Heard;
  ReconnectingRig rig;
  rig.watcher().says(Heard::ready);
  ASSERT_TRUE(rig.link().start());
  ASSERT_TRUE(rig.link().pump_once());
  for (std::uint32_t knock = 0; knock < play::StartPolicy::answered_rests;
       ++knock) {
    SCOPED_TRACE(knock);
    rig.current().fail(rp::StreamError::session_init_refused);
    ASSERT_TRUE(rig.link().pump_once());
    ASSERT_EQ(rig.watcher().tries().back().rest,
              play::StartPolicy::rest_after_answer);
    rig.clock().advance(play::StartPolicy::rest_after_answer);
    ASSERT_TRUE(rig.link().pump_once());
    ASSERT_EQ(rig.script().opened(), knock + 2);
  }
  rig.current().fail(rp::StreamError::session_init_refused);
  ASSERT_TRUE(rig.link().pump_once());
  EXPECT_EQ(rig.watcher().tries().back().rest,
            play::StartPolicy::rest_between_attempts);
  EXPECT_EQ(rig.sink().failures(), 0U);
}

/// A PS5 leaving rest mode as one was measured: its control port opens 12
/// seconds before Remote Play can stream and before it says it is on. A
/// session taken in between never streams and is held for a minute. While the
/// port is closed nothing answers, so a try lasts the whole phase timeout.
class MeasuredConsole {
 public:
  using Millis = std::chrono::milliseconds;
  using Heard = play::ReconnectingLink::Watcher::Heard;

  enum class Discovery : std::uint8_t { heard, mute };

  MeasuredConsole(Discovery discovery, bool awake)
      : discovery_(discovery),
        rig_(play::Where::home, std::chrono::seconds{90}) {
    if (awake) woken_at_ = Millis{-60'000};
  }

  /// Plays the start out; returns when the picture came, or nothing.
  auto play() -> std::optional<Millis> {
    speak();
    EXPECT_TRUE(rig_.link().start());
    for (; now_ < Millis{300'000}; now_ += step) {
      speak();
      if (attempts_ != rig_.script().opened()) {
        attempts_ = rig_.script().opened();
        opened_at_ = now_;
      }
      if (rig_.script().stopped() < attempts_ && answer()) return now_;
      if (!rig_.link().pump_once() || rig_.sink().failures() != 0)
        return std::nullopt;
      if (!woken_at_ && rig_.watcher().wakes() != 0) woken_at_ = now_;
      rig_.clock().advance(step);
    }
    return std::nullopt;
  }

  auto tries() const -> unsigned { return attempts_; }

 private:
  auto since_wake() const -> std::optional<Millis> {
    return woken_at_ ? std::optional{now_ - *woken_at_} : std::nullopt;
  }
  void speak() {
    if (discovery_ == Discovery::mute) return;
    const auto awake = since_wake();
    rig_.watcher().says(awake && *awake >= ready ? Heard::ready
                                                 : Heard::waking);
  }
  auto answer() -> bool {
    const auto awake = since_wake();
    if (!awake || *awake < port_open) {
      if (now_ - opened_at_ >= phase_timeout)
        rig_.current().fail(rp::StreamError::session_init_timeout);
      return false;
    }
    if (now_ < held_until_) {
      rig_.current().fail(rp::StreamError::session_init_in_use);
      return false;
    }
    if (*awake >= ready) {
      rig_.current().stream();
      return true;
    }
    held_until_ = now_ + holds_for;
    rig_.current().fail(rp::StreamError::ctrl_timeout);
    return false;
  }

  static constexpr Millis step{100};
  static constexpr Millis phase_timeout{5'000};
  static constexpr Millis port_open{12'000};
  static constexpr Millis ready{24'000};
  static constexpr Millis holds_for{60'000};

  Discovery discovery_;
  ReconnectingRig rig_;
  Millis now_{0};
  Millis opened_at_{0};
  Millis held_until_{-1};
  std::optional<Millis> woken_at_;
  unsigned attempts_{};
};

TEST(ReconnectingLinkMeasuredWake, PlaysTheMomentAHeardConsoleIsReady) {
  MeasuredConsole console{MeasuredConsole::Discovery::heard, false};
  const auto took = console.play();
  ASSERT_TRUE(took);
  EXPECT_LE(*took, std::chrono::milliseconds{24'500});
  EXPECT_EQ(console.tries(), 2U);
}

TEST(ReconnectingLinkMeasuredWake, StillPlaysWhenDiscoveryIsMute) {
  MeasuredConsole console{MeasuredConsole::Discovery::mute, false};
  const auto took = console.play();
  ASSERT_TRUE(took);
  EXPECT_LE(*took, std::chrono::milliseconds{95'000});
}

TEST(ReconnectingLinkMeasuredWake, PlaysAtOnceOnAConsoleAlreadyOn) {
  MeasuredConsole console{MeasuredConsole::Discovery::heard, true};
  const auto took = console.play();
  ASSERT_TRUE(took);
  EXPECT_LE(*took, std::chrono::milliseconds{100});
  EXPECT_EQ(console.tries(), 1U);
}

TEST(ReconnectingLinkGivingUp, ReleasesAFailureNotWorthAnotherTry) {
  ReconnectingRig rig;
  ASSERT_TRUE(rig.link().start());
  rig.current().fail(rp::StreamError::pipeline_failed);
  EXPECT_EQ(rig.sink().failures(), 0U);
  EXPECT_TRUE(rig.link().pump_once());
  EXPECT_TRUE(rig.watcher().tries().empty());
  EXPECT_EQ(rig.sink().failures(), 1U);
  EXPECT_EQ(rig.link().state(), rp::StreamState::failed);
  ASSERT_TRUE(rig.link().failure());
  EXPECT_EQ(rig.link().failure()->result(), rp::StreamError::pipeline_failed);
  rig.current().stream();
  ASSERT_FALSE(rig.sink().states().empty());
  EXPECT_EQ(rig.sink().states().back(), rp::StreamState::streaming);
  EXPECT_TRUE(rig.link().stop());
  EXPECT_EQ(rig.link().state(), rp::StreamState::stopped);
}

TEST(ReconnectingLinkGivingUp, EndsTheLinkWhenTheConsoleWillNotWake) {
  ReconnectingRig rig;
  rig.watcher().refuse_to_wake();
  ASSERT_TRUE(rig.link().start());
  rig.current().fail(rp::StreamError::ctrl_timeout);
  EXPECT_TRUE(rig.link().pump_once());
  EXPECT_EQ(rig.watcher().wakes(), 1U);
  EXPECT_TRUE(rig.watcher().tries().empty());
  EXPECT_EQ(rig.sink().failures(), 1U);
  EXPECT_EQ(rig.script().destroyed(), 0U);
}

TEST(ReconnectingLinkOverTheInternet, TriesAgainOnceWithoutWaking) {
  ReconnectingRig rig{play::Where::internet};
  ASSERT_TRUE(rig.link().start());
  rig.current().fail(rp::StreamError::ctrl_network_failure);
  EXPECT_TRUE(rig.link().pump_once());
  EXPECT_EQ(rig.watcher().wakes(), 0U);
  ASSERT_EQ(rig.watcher().tries().size(), 1U);
  EXPECT_FALSE(rig.watcher().tries()[0].woke);
  rig.clock().advance(play::StartPolicy::rest_between_attempts);
  EXPECT_TRUE(rig.link().pump_once());
  rig.current().fail(rp::StreamError::ctrl_network_failure);
  EXPECT_TRUE(rig.link().pump_once());
  EXPECT_EQ(rig.watcher().tries().size(), 1U);
  EXPECT_EQ(rig.sink().failures(), 1U);
}

}  // namespace
}  // namespace play_test
