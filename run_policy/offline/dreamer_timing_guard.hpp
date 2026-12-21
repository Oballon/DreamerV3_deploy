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
inline constexpr bool PostAcquisitionPair(std::uint32_t delta, double arrival_ms) {
    return delta > 0 && !TickGapOrReset(delta) && arrival_ms < 20.0;
}
inline constexpr bool ActiveTimingFault(double host_gap_ms, double sample_age_ms,
                                        std::uint32_t delta) {
    return host_gap_ms >= 20.0 || sample_age_ms >= 20.0 || TickGapOrReset(delta);
}
}  // namespace dreamer_timing
