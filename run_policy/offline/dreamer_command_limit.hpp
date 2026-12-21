#pragma once

// Torque-envelope projection for host commands. No SDK, Eigen, or I/O.
// Site torque ceilings stay unchanged; oversized PD requests are pulled back
// onto the reviewed envelope instead of aborting a recoverable motion frame.
#include <algorithm>
#include <cmath>

namespace dreamer_command_limit {
inline float EstimatedTorque(float kp, float q, float kd, float dq, float ff,
                             float q_meas, float dq_meas) {
    return kp * (q - q_meas) + kd * (dq - dq_meas) + ff;
}

inline bool SaturateJointCommand(float kp, float& q, float& kd, float dq,
                                 float ff, float q_meas, float dq_meas,
                                 float q_min, float q_max, float max_tau) {
    if (!std::isfinite(kp) || !std::isfinite(q) || !std::isfinite(kd) ||
        !std::isfinite(dq) || !std::isfinite(ff) || !std::isfinite(q_meas) ||
        !std::isfinite(dq_meas) || !std::isfinite(q_min) ||
        !std::isfinite(q_max) || !std::isfinite(max_tau) || !(max_tau > 0.f) ||
        !(q_min < q_max))
        return false;
    float estimated = EstimatedTorque(kp, q, kd, dq, ff, q_meas, dq_meas);
    if (!std::isfinite(estimated)) return false;
    if (std::abs(estimated) <= max_tau) return true;

    const float target = std::copysign(max_tau, estimated);
    if (kp > 0.f) {
        q = q_meas + (target - kd * (dq - dq_meas) - ff) / kp;
        q = std::min(q_max, std::max(q_min, q));
    } else {
        const float residual = target - ff;
        const float speed_err = dq - dq_meas;
        if (std::abs(speed_err) > 1e-6f)
            kd = std::max(0.f, residual / speed_err);
        else if (std::abs(ff) > max_tau)
            return false;
    }
    estimated = EstimatedTorque(kp, q, kd, dq, ff, q_meas, dq_meas);
    return std::isfinite(estimated) && std::abs(estimated) <= max_tau + 1e-4f;
}
}  // namespace dreamer_command_limit
