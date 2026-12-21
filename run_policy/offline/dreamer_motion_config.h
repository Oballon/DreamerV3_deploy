#pragma once
#include <array>
#include <cstdint>
#include <string>

struct JointMotionLimit {
    float q_min, q_max, max_dq, max_tau, max_kp, max_kd;
};
enum class ThermalProtection {
    Unreviewed,
    SiteApprovedTimedTrial
};

struct ReviewedMotionConfig {
    std::string ip;
    uint16_t port;
    std::array<JointMotionLimit,12> limits;
    float max_roll, max_pitch;
    ThermalProtection thermal = ThermalProtection::Unreviewed;
    uint32_t trial_seconds = 0;
};
// Numeric limits can be checked without any SDK objects; not motion clearance.
ReviewedMotionConfig ConfiguredLimits();
// Motion authorization remains a separate compiled gate.
// First commissioning only: a finite, site-selected duration is mandatory.
inline constexpr uint32_t kMinTrialSeconds = 15;
inline constexpr uint32_t kMaxTrialSeconds = 60;
ReviewedMotionConfig ReviewedConfig(uint32_t trial_seconds);
