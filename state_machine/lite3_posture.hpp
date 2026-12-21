#pragma once

#include "basic_function.hpp"
#include "parameters/control_parameters.h"

#include <algorithm>
#include <cmath>

inline float Lite3HipYFromHeight(float height, const ControlParameters& cp) {
    const float l1 = cp.thigh_len_;
    const float l2 = cp.shank_len_;
    if (!std::isfinite(height) || std::fabs(height) >= l1 + l2) return 0.f;
    float theta =
        -std::acos((l1 * l1 + height * height - l2 * l2) / (2.f * height * l1));
    return functions::LimitNumber(theta, cp.fl_joint_lower_(1),
                                  cp.fl_joint_upper_(1));
}

inline float Lite3KneeFromHeight(float height, const ControlParameters& cp) {
    const float l1 = cp.thigh_len_;
    const float l2 = cp.shank_len_;
    if (!std::isfinite(height) || std::fabs(height) >= l1 + l2) return 0.f;
    float theta = float(M_PI) - std::acos((l1 * l1 + l2 * l2 - height * height) /
                                          (2.f * l1 * l2));
    return functions::LimitNumber(theta, cp.fl_joint_lower_(2),
                                  cp.fl_joint_upper_(2));
}

inline bool Lite3NearHeightPose(const VecXf& joint_pos, float height,
                                const ControlParameters& cp, float tol_rad) {
    if (joint_pos.size() != 12 || !joint_pos.allFinite() || !(tol_rad > 0.f))
        return false;
    const float hipy = Lite3HipYFromHeight(height, cp);
    const float knee = Lite3KneeFromHeight(height, cp);
    for (int i = 0; i < 12; ++i) {
        const int axis = i % 3;
        const float goal = axis == 0 ? 0.f : (axis == 1 ? hipy : knee);
        if (std::abs(joint_pos(i) - goal) > tol_rad) return false;
    }
    return true;
}
