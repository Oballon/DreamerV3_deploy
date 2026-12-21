// Host-only command saturation regression. No SDK, policy, or robot dependency.
#include "dreamer_command_limit.hpp"

#include <cmath>
#include <cstdlib>
#include <iostream>

namespace {
void require(bool ok, const char* message) {
    if (!ok) {
        std::cerr << message << '\n';
        std::exit(1);
    }
}
}  // namespace

int main() {
    using namespace dreamer_command_limit;
    float q = -0.70f;
    float kd = 2.5f;
    require(SaturateJointCommand(100.f, q, kd, 0.f, 0.f, -0.75f, 0.f, -3.5f,
                                 0.32f, 24.f),
            "in-limit stand command rejected");
    require(std::abs(q + 0.70f) < 1e-6f, "in-limit position changed");

    q = -1.35f;
    kd = 2.5f;
    require(SaturateJointCommand(100.f, q, kd, 0.f, 0.f, 0.43f, 0.f, -3.5f,
                                 0.32f, 24.f),
            "standup command was not projected");
    const float stand_tau = EstimatedTorque(100.f, q, kd, 0.f, 0.f, 0.43f, 0.f);
    require(std::abs(stand_tau) <= 24.f + 1e-4f,
            "standup projection exceeded 24 Nm");
    require(q > 0.43f - 0.25f && q < 0.43f,
            "standup projection moved the wrong way");

    q = 0.f;
    kd = 5.f;
    require(SaturateJointCommand(0.f, q, kd, 0.f, 0.f, 1.f, 8.f, 0.349f, 2.8f,
                                 36.f),
            "damping command was not projected");
    require(kd < 5.f && kd > 4.4f, "damping kd was not reduced onto the envelope");
    const float damp_tau = EstimatedTorque(0.f, q, kd, 0.f, 0.f, 1.f, 8.f);
    require(std::abs(damp_tau) <= 36.f + 1e-4f,
            "damping projection exceeded 36 Nm");

    q = 0.1f;
    kd = 1.f;
    require(SaturateJointCommand(30.f, q, kd, 0.f, 0.f, 0.1f, 0.f, -0.53f, 0.53f,
                                 24.f),
            "in-limit RL command rejected");
    require(std::abs(q - 0.1f) < 1e-6f && std::abs(kd - 1.f) < 1e-6f,
            "in-limit RL command changed");

    q = 0.1f;
    kd = 1.f;
    require(!SaturateJointCommand(30.f, q, kd, 0.f, 0.f, 0.1f, 0.f, -0.53f,
                                  0.53f, 0.f),
            "non-positive torque ceiling was accepted");

    std::cout << "PASS: 5 command-limit cases; no robot control\n";
}
