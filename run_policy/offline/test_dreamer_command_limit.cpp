// Host-only command saturation regression. No SDK, inference, or robot dependency.
#include "dreamer_command_limit.hpp"

#include <algorithm>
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

void check_r256_frame(bool over_limit) {
    using namespace dreamer_command_limit;
    // Pinned R256 fixture: action mapping from lite3_dreamer_policy.cpp;
    // joint bounds and ceilings from lite3_control_parameters.cpp.
    constexpr float q0[] = {0.f, -0.65f, 1.3f};
    constexpr float scale[] = {0.125f, 0.25f, 0.25f};
    constexpr float q_min[] = {-0.53f, -3.50f, 0.349f};
    constexpr float q_max[] = {0.53f, 0.32f, 2.80f};
    constexpr float max_dq[] = {30.f, 30.f, 20.f};
    constexpr float max_tau[] = {24.f, 24.f, 36.f};
    constexpr float kp = 30.f, dq_des = 0.f, ff = 0.f;
    constexpr float tolerance = 1e-5f;

    std::cout << "R256 synthetic " << (over_limit ? "over limit" : "in limit")
              << ": estimated PD torque only, no motor feedback\n";
    for (int i = 0; i < 12; ++i) {
        const int axis = i % 3;
        const bool hip = i == 0;  // FL_HipX
        const bool knee = i == 11;  // HR_Knee
        const float raw = hip ? 1.25f : knee ? -1.4f : 0.f;
        const float clipped = std::clamp(raw, -1.f, 1.f);
        const float requested = q0[axis] + scale[axis] * clipped;
        const bool expect_projection = over_limit && (hip || knee);
        const float q_meas = expect_projection ? (hip ? -0.5f : 2.4f) : q0[axis];
        const float dq_meas = expect_projection ? (hip ? -10.f : 4.f) : 0.f;
        require(requested >= q_min[axis] && requested <= q_max[axis] &&
                    q_meas >= q_min[axis] && q_meas <= q_max[axis] &&
                    std::abs(dq_meas) <= max_dq[axis],
                "R256 fixture violates position or measured velocity bounds");

        float projected = requested;
        float kd = 1.f;
        const float before = EstimatedTorque(kp, requested, kd, dq_des, ff, q_meas, dq_meas);
        require((std::abs(before) > max_tau[axis]) == expect_projection,
                "R256 fixture does not exercise the intended torque case");
        require(SaturateJointCommand(kp, projected, kd, dq_des, ff, q_meas, dq_meas,
                                     q_min[axis], q_max[axis], max_tau[axis]),
                "R256 fixture command rejected");
        const float after = EstimatedTorque(kp, projected, kd, dq_des, ff, q_meas, dq_meas);
        const float from_projected = (projected - q0[axis]) / scale[axis];
        require(kd == 1.f && std::abs(after) <= max_tau[axis] + 1e-4f,
                "R256 position projection changed damping or exceeded envelope");
        if (!expect_projection) {
            require(projected == requested && std::abs(from_projected - clipped) < tolerance,
                    "R256 in-envelope position or clipped representation changed");
            continue;
        }

        const float expected_q = hip ? -0.03333333f : 1.33333333f;
        const float expected_tau = hip ? 24.f : -36.f;
        require(std::abs(projected - expected_q) < tolerance &&
                    std::abs(after - expected_tau) < 1e-4f &&
                    std::abs(from_projected - clipped) > tolerance &&
                    std::abs(from_projected - raw) > tolerance,
                "R256 projected position, torque, or action mismatch differs from expectation");
        std::cout << "  " << (hip ? "FL_HipX" : "HR_Knee") << ": q_target(rad)="
                  << requested << " -> " << projected << ", delta=" << projected - requested
                  << ", tau_est(Nm)=" << before << " -> " << after
                  << ", raw=" << raw << ", clipped=" << clipped
                  << ", action_from_projected_q=" << from_projected << '\n';
    }
    if (!over_limit) std::cout << "  0/12 positions projected\n";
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

    check_r256_frame(false);
    check_r256_frame(true);
    std::cout << "PASS: 5 command-limit cases and 2 R256 frames; no robot control\n";
}
