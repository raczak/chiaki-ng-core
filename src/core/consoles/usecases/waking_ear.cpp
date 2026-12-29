#include "src/core/consoles/usecases/waking_ear.hpp"

#include "src/core/consoles/model/search/search_reply.hpp"

#include <algorithm>

namespace libchiaking::consoles::usecases {

void WakingEar::open(const Console& console,
                     platform::NetworkProvider& network) {
  opened_ = true;
  const auto known = console.last_address();
  const bool searchable = known && !known->is_ipv6();
  if (!searchable && !network.capabilities().broadcast) return;
  auto search = std::make_unique<NetworkSearch>(network, threading_, clock_,
                                                SearchRanges{});
  if (searchable) {
    if (const auto resolved = network.dns().resolve(known->unbracketed(), {})) {
      for (const auto& candidate : resolved.value())
        search->keep_probing(candidate);
    }
  }
  if (search->start()) search_ = std::move(search);
}

auto WakingEar::listen(Console& console, const users::PsUser& as,
                       const HomeNetwork& over) -> Heard {
  if (!opened_) open(console, over.provider_or(network_));
  if (!search_) return heard_;
  if (!search_->pump_once()) {
    search_.reset();
    heard_ = Heard::nothing;
    return heard_;
  }
  const auto replies = search_->replies();
  const auto mine = std::ranges::find(replies, console.hardware_id(),
                                      &SearchReply::hardware_id);
  if (mine == replies.end()) return heard_;
  if (!mine->in_standby()) {
    heard_ = Heard::ready;
    search_.reset();
    return heard_;
  }
  heard_ = Heard::resting;
  if (!resend_)
    resend_ = timing::Deadline::after(clock_, Console::wake_resend_interval);
  if (resend_->expired(clock_)) {
    static_cast<void>(console.wake(as, over));
    resend_ = timing::Deadline::after(clock_, Console::wake_resend_interval);
  }
  return heard_;
}

}  // namespace libchiaking::consoles::usecases
