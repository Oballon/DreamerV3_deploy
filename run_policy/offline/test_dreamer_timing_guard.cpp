// Compile without Eigen, SDK or ONNX Runtime.
#include "dreamer_timing_guard.hpp"
#include <iostream>
#include <limits>

using namespace dreamer_timing;
constexpr auto max_tick = std::numeric_limits<std::uint32_t>::max();

static_assert(TickDelta(1001, 1000) == 1);
static_assert(TickDelta(7, 7) == 0);
static_assert(TickDelta(0, max_tick) == 1);
static_assert(TickDelta(4, max_tick - 5) == 10);
static_assert(TickGapOrReset(TickDelta(1, 1000)));
static_assert(!TickGapOrReset(20));
static_assert(TickGapOrReset(21));
static_assert(PostAcquisitionPair(1, 0.1));
static_assert(PostAcquisitionPair(20, 19.999));
static_assert(!PostAcquisitionPair(0, 0.1));
static_assert(!PostAcquisitionPair(21, 0.1));
static_assert(!PostAcquisitionPair(1, 20.0));
static_assert(!ActiveTimingFault(19.999, 19.999, 20));
static_assert(!ActiveTimingFault(0.1, 0.1, 0)); // duplicate: caller waits, never sends
static_assert(ActiveTimingFault(20.0, 0.1, 1));
static_assert(ActiveTimingFault(0.1, 20.0, 1));
static_assert(ActiveTimingFault(0.1, 0.1, 21));
static_assert(ActiveTimingFault(0.1, 0.1, TickDelta(1, 1000)));
static_assert(TickSmallRegression(3564976u, 3564977u));
static_assert(TickSmallRegression(10, 11));
static_assert(TickSmallRegression(20, 30));
static_assert(!TickSmallRegression(11, 10));
static_assert(!TickSmallRegression(10, 10));
static_assert(!TickSmallRegression(0, max_tick));
static_assert(!TickSmallRegression(10, 31));
static_assert(TickGapOrReset(TickDelta(3564976u, 3564977u)));

int main() {
    std::cout << "PASS: 26 compile-time timing guard cases; no robot control\n";
}
