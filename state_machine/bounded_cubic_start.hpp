#pragma once

#if !defined(DREAMER_STATE_SIM) && !defined(DREAMER_DEPLOY_PREPARE)
#error "Dreamer simulation / locked deployment preparation only"
#endif
#include "parameters/control_parameters.h"
#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <string>

// Software trajectory bounds only. The deployment's reviewed physical limits
// and per-frame command checks remain independent and are not replaced here.
// With zero terminal velocity the cubic Bezier control points are
// x0, x0+v0*T/3, xf, xf. Restrict its second control point before planning.
// The derivative is also a Bezier curve: v0, 3*(xf-x0)/T-v0, 0.
inline void BoundCubicStartVelocity(const char* state, const ControlParameters& cp,
                                    float T, const VecXf& x0, const VecXf& xf,
                                    VecXf& v0) {
    if (!std::isfinite(T) || !(T > 0.f) || x0.size() != 12 ||
        xf.size() != 12 || v0.size() != 12 || !x0.allFinite() ||
        !xf.allFinite() || !v0.allFinite())
        throw std::runtime_error(std::string(state) + " invalid cubic initial conditions");
    for (int i=0; i<12; ++i) {
        const int axis = i % 3;
        const bool right_hipx = axis == 0 && (i/3)%2 == 1;
        const float lo = right_hipx ? -cp.fl_joint_upper_(axis) : cp.fl_joint_lower_(axis);
        const float hi = right_hipx ? -cp.fl_joint_lower_(axis) : cp.fl_joint_upper_(axis);
        const float vmax = cp.joint_vel_limit_(axis);
        if (!std::isfinite(lo) || !std::isfinite(hi) || !(lo < hi) ||
            !std::isfinite(vmax) || !(vmax > 0.f) ||
            x0(i) < lo || x0(i) > hi || xf(i) < lo || xf(i) > hi)
            throw std::runtime_error(std::string(state) + " endpoint/limit invalid at joint " + std::to_string(i) +
                " q_initial_rad=" + std::to_string(x0(i)) + " q_final_rad=" + std::to_string(xf(i)) +
                " q_min_rad=" + std::to_string(lo) + " q_max_rad=" + std::to_string(hi) +
                " vmax_rad_s=" + std::to_string(vmax));
        const float middle = 3.f*(xf(i)-x0(i))/T;
        const float lower = std::max({-vmax, 3.f*(lo-x0(i))/T, middle-vmax});
        const float upper = std::min({ vmax, 3.f*(hi-x0(i))/T, middle+vmax});
        if (!std::isfinite(lower) || !std::isfinite(upper) || lower > upper)
            throw std::runtime_error(std::string(state) + " infeasible cubic velocity bounds at joint " + std::to_string(i) +
                " q_initial_rad=" + std::to_string(x0(i)) + " q_final_rad=" + std::to_string(xf(i)) +
                " duration_s=" + std::to_string(T) + " lower_rad_s=" + std::to_string(lower) +
                " upper_rad_s=" + std::to_string(upper));
        const float before = v0(i);
        v0(i) = std::clamp(before, lower, upper);
        if (before != v0(i))
            std::cerr << "[Dreamer " << state << "] joint " << i
                      << " initial reference velocity " << before << " -> "
                      << v0(i) << " rad/s\n";
    }
}
