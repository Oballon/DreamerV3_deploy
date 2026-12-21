#pragma once

// Error formatting only. This header has no SDK, Eigen, or command I/O.
#include <cmath>
#include <iomanip>
#include <limits>
#include <sstream>
#include <string>

namespace dreamer_diagnostics {
struct JointValues {
    float q, dq, tau;
};
struct CommandValues {
    float kp, q, kd, dq, ff, estimated;
};

// Field names/units are explicit because different rejection causes require
// different fixes. These functions do not authorize or send a command.
inline std::string MeasuredJoint(const char* name, JointValues v,
                                float q_min, float q_max, float max_dq, float max_tau) {
    std::ostringstream out;
    out << std::setprecision(std::numeric_limits<float>::max_digits10)
        << "Measured joint limit: " << name << " reason=";
    if (v.q < q_min || v.q > q_max) out << "position,";
    if (std::abs(v.dq) > max_dq) out << "velocity,";
    if (std::abs(v.tau) > max_tau) out << "torque,";
    out << " q_rad=" << v.q << " q_min_rad=" << q_min << " q_max_rad=" << q_max
        << " dq_rad_s=" << v.dq << " max_dq_rad_s=" << max_dq
        << " tau_Nm=" << v.tau << " max_tau_Nm=" << max_tau;
    return out.str();
}

inline std::string Command(const char* name, CommandValues c, JointValues v,
                           float q_min, float q_max, float max_dq, float max_tau,
                           float max_kp, float max_kd) {
    std::ostringstream out;
    out << std::setprecision(std::numeric_limits<float>::max_digits10)
        << "Rejected joint command: " << name << " reason=";
    if (c.kp < 0 || c.kp > max_kp) out << "kp,";
    if (c.kd < 0 || c.kd > max_kd) out << "kd,";
    if (c.kp > 0 && (c.q < q_min || c.q > q_max)) out << "position_target,";
    if (std::abs(c.dq) > max_dq) out << "velocity_target,";
    if (std::abs(c.ff) > max_tau) out << "feedforward,";
    if (!std::isfinite(c.estimated)) out << "nonfinite_estimated_torque,";
    else if (std::abs(c.estimated) > max_tau) out << "estimated_torque,";
    out << " q_target_rad=" << c.q << " q_measured_rad=" << v.q
        << " q_min_rad=" << q_min << " q_max_rad=" << q_max
        << " dq_target_rad_s=" << c.dq << " dq_measured_rad_s=" << v.dq
        << " max_dq_rad_s=" << max_dq
        << " kp=" << c.kp << " max_kp=" << max_kp
        << " kd=" << c.kd << " max_kd=" << max_kd
        << " ff_Nm=" << c.ff << " estimated_PD_plus_FF_Nm=" << c.estimated
        << " tau_measured_Nm=" << v.tau << " max_tau_Nm=" << max_tau;
    return out.str();
}
}  // namespace dreamer_diagnostics
