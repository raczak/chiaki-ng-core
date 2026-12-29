#include "src/core/consoles/usecases/waking_ear.hpp"

#include "tests/unit/api/consoles/home_rig.hpp"

#include <gtest/gtest.h>

#include <chrono>
#include <cstdint>
#include <memory>

namespace api_consoles_test {
namespace {

using libchiaking::AccountId;
using libchiaking::consoles::Console;
using libchiaking::consoles::Generation;
using libchiaking::consoles::HomeNetwork;
using libchiaking::consoles::usecases::WakingEar;
using libchiaking::testing::FakeConsole;
using Heard = WakingEar::Heard;

class WakingEarTest : public HomeConsolesTest {
 protected:
  auto step(std::chrono::milliseconds later = std::chrono::milliseconds{100})
      -> Heard {
    home.clock.now.fetch_add(static_cast<std::uint64_t>(
        std::chrono::microseconds{later}.count()));
    return ear.listen(*console, *user, HomeNetwork{});
  }

  std::shared_ptr<libchiaking::users::PsUser> user =
      home.home_user(7, "home_player");
  std::shared_ptr<Console> console = home.paired(
      living_room, Generation::ps5, "127.0.0.1", AccountId{7}, "3a5f9c1e");
  WakingEar ear{home.network, home.threading, home.clock};
};

TEST_F(WakingEarTest, HearsNothingFromAConsoleDiscoveryCannotReach) {
  for (int count = 0; count < 50; ++count) EXPECT_EQ(step(), Heard::nothing);
}

TEST_F(WakingEarTest, StaysOnRestingWhileTheConsoleIsSilentUntilItIsReady) {
  FakeConsole fake{home.network, {.name = "Living room"}};
  fake.rest();
  EXPECT_EQ(step(), Heard::nothing);
  fake.serve();
  EXPECT_EQ(step(), Heard::resting);
  for (int second = 0; second < 24; ++second)
    ASSERT_EQ(step(std::chrono::seconds{1}), Heard::resting);
  fake.wake_for(living_room_credential);
  fake.serve();
  Heard heard = step();
  for (int count = 0; count < 30 && heard != Heard::ready; ++count) {
    fake.serve();
    heard = step();
  }
  EXPECT_EQ(heard, Heard::ready);
}

TEST_F(WakingEarTest, SendsTheWakeUpAgainWhileTheConsoleSaysItRests) {
  FakeConsole fake{home.network, {.name = "Living room"}};
  fake.rest();
  for (int count = 0; count < 45; ++count) {
    static_cast<void>(step());
    fake.serve();
  }
  EXPECT_GE(fake.wakeups().size(), 3U);
  EXPECT_LE(fake.wakeups().size(), 5U);
}

}  // namespace
}  // namespace api_consoles_test
