#pragma once

#include <cstdint>

namespace dreamer_timing {
// These helpers preserve the native motion loop's existing limits and
// unsigned counter arithmetic. They do not acquire or control the robot.
inline constexpr std::uint32_t TickDelta(std::uint32_t current, std::uint32_t previous) {
    return current - previous;
}
inline constexpr bool TickGapOrReset(std::uint32_t delta) {
    return delta > 20;
}
// A one-count backward step is not a uint32 wrap. Wrap from UINT32_MAX to 0
// produces TickDelta==1. Small regressions were observed at SDK handoff.
inline constexpr std::uint32_t kMaxSmallTickRegression = 10;
inline constexpr bool TickSmallRegression(std::uint32_t current,
                                          std::uint32_t previous) {
    if (current >= previous) return false;
    const std::uint32_t backward = previous - current;
    return backward > 0 && backward <= kMaxSmallTickRegression;
}
inline constexpr bool PostAcquisitionPair(std::uint32_t delta, double arrival_ms) {
    return delta > 0 && !TickGapOrReset(delta) && arrival_ms < 20.0;
}
inline constexpr bool ActiveTimingFault(double host_gap_ms, double sample_age_ms,
                                        std::uint32_t delta) {
    return host_gap_ms >= 20.0 || sample_age_ms >= 20.0 || TickGapOrReset(delta);
}
}  // namespace dreamer_timing
