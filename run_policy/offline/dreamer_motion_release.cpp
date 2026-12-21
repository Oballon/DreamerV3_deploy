#include "dreamer_motion_config.h"
#include "parameters/control_parameters.h"
#include <algorithm>
#include <cmath>
#include <stdexcept>

// Configuration preparation only. No SDK objects or motor commands here.
// SDK temperatures are unavailable; firmware protection in continuous SDK mode
// has not been confirmed. Do not mark that review as passed.
ReviewedMotionConfig ConfiguredLimits() {
    const ControlParameters cp(RobotType::Lite3);
    ReviewedMotionConfig cfg{};
    cfg.ip = "192.168.2.1";
    cfg.port = 43893;
    constexpr float rad = 0.017453292519943295f;
    cfg.max_roll = 30.f * rad;
    cfg.max_pitch = 45.f * rad;
    cfg.thermal = ThermalProtection::Unreviewed;

    // Independent ceiling for this reviewed release. Reuse the project
    // values only when no higher than the approved 24/24/36 Nm envelope.
    constexpr float reviewed_torque_ceiling[3] = {24.f, 24.f, 36.f};
    for (int i=0; i<12; ++i) {
        const int j=i%3;
        const float tau=cp.torque_limit_(j);
        if (!std::isfinite(tau) || tau<=0.f || tau>reviewed_torque_ceiling[j])
            throw std::runtime_error("MOTION LOCKED: project torque cap exceeds reviewed site ceiling");
        cfg.limits[i] = {
            cp.fl_joint_lower_(j), cp.fl_joint_upper_(j),
            cp.joint_vel_limit_(j), tau,
            std::max(cp.swing_leg_kp_(j), 30.f),
            // Includes the installed SDK's normal-return kd=5 command.
            std::max(cp.swing_leg_kd_(j), 5.f)
        };
    }
    return cfg;
}

ReviewedMotionConfig ReviewedConfig(uint32_t trial_seconds) {
    // Operator reports that the responsible site lead approved temporary
    // operation without valid host temperature telemetry. Firmware thermal
    // protection under SDK control is still UNVERIFIED. This is not a
    // temperature protection function, nor proof of a safe thermal duration.
    if (trial_seconds < kMinTrialSeconds || trial_seconds > kMaxTrialSeconds)
        throw std::runtime_error("MOTION LOCKED: finite site-approved trial duration required (15..60 s)");
    auto cfg=ConfiguredLimits();
    cfg.thermal=ThermalProtection::SiteApprovedTimedTrial;
    cfg.trial_seconds=trial_seconds;
    return cfg;
}
