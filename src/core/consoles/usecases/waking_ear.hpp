/// @file
/// @brief Declares usecases::WakingEar, which listens for a woken console to
/// say it is ready without blocking the caller.
#pragma once

#include "libchiaking/detail/consoles/console.hpp"
#include "libchiaking/detail/consoles/home_network.hpp"
#include "libchiaking/detail/users/ps_user.hpp"
#include "libchiaking/platform/net/provider.hpp"
#include "libchiaking/platform/runtime/clock_provider.hpp"
#include "libchiaking/platform/runtime/threading.hpp"
#include "src/core/consoles/adapters/search/network_search.hpp"
#include "src/core/utils/timing/deadline.hpp"

#include <cstdint>
#include <memory>
#include <optional>

namespace libchiaking::consoles::usecases {

/// @brief Asks a console that was just woken how it is doing, over the
/// discovery protocol, a step at a time.
///
/// Wake::and_wait does the same for a caller that can block. This one is for
/// the session thread, which must stay responsive: each listen() sends the
/// probes due, reads what arrived and returns. While the console says it is
/// still in rest mode the wake-up, an unacknowledged datagram, is sent again
/// every Console::wake_resend_interval. A console leaving rest mode says
/// nothing for a while, so what it last said stands until it speaks again.
/// The search closes once the console is ready. Use from one thread.
class WakingEar {
 public:
  /// @brief What the console last said.
  enum class Heard : std::uint8_t {
    /// @brief Nothing yet; discovery may not reach it at all.
    nothing,
    /// @brief It was in rest mode, and has not said otherwise since.
    resting,
    /// @brief It is switched on.
    ready,
  };

  /// @brief Prepares to listen; nothing is sent until listen().
  ///
  /// @param network The platform's provider, used when @p over names none;
  ///     must outlive this object.
  /// @param threading Makes the search's locks; must outlive this object.
  /// @param clock The monotonic clock; must outlive this object.
  WakingEar(platform::NetworkProvider& network,
            platform::ThreadingProvider& threading,
            const platform::ClockProvider& clock) noexcept
      : network_(network), threading_(threading), clock_(clock) {}

  /// @brief Takes one step: opens the search on the first call, then probes,
  /// reads and resends the wake-up as due.
  ///
  /// Blocks only on the first call, while the address is resolved, and while a
  /// wake-up is sent.
  ///
  /// @param console The console that was woken.
  /// @param as The user whose pairing authorises the wake-up.
  /// @param over The provider the console is reached through.
  /// @return What it last said; Heard::nothing also when it cannot be searched
  ///     for.
  auto listen(Console& console, const users::PsUser& as,
              const HomeNetwork& over) -> Heard;

 private:
  /// @brief Opens a search aimed at the console's last address.
  ///
  /// @param console The console.
  /// @param network The provider to search over.
  void open(const Console& console, platform::NetworkProvider& network);

  /// @brief The platform's sockets, DNS and interfaces.
  platform::NetworkProvider& network_;
  /// @brief Makes the locks of the search.
  platform::ThreadingProvider& threading_;
  /// @brief The monotonic clock.
  const platform::ClockProvider& clock_;
  /// @brief The running search; null before the first step, once the console is
  /// ready and when it could not run.
  std::unique_ptr<NetworkSearch> search_;
  /// @brief Whether the search was opened, so it is tried once.
  bool opened_{};
  /// @brief What the console last said.
  Heard heard_{Heard::nothing};
  /// @brief When the wake-up is sent again; empty until the console says it
  /// rests.
  std::optional<timing::Deadline> resend_;
};

}  // namespace libchiaking::consoles::usecases
