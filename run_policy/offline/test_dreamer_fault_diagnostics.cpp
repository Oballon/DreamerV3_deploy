// Host-only format regression. No SDK, policy, or robot dependency.
#include "dreamer_fault_diagnostics.hpp"
#include <cstdlib>
#include <iostream>
#include <limits>
#include <string>

namespace {
void contains(const std::string& line, const std::string& value) {
    if (line.find(value) == std::string::npos) {
        std::cerr << "Missing '" << value << "' in " << line << '\n';
        std::exit(1);
    }
}
void excludes(const std::string& line, const std::string& value) {
    if (line.find(value) != std::string::npos) {
        std::cerr << "Unexpected '" << value << "' in " << line << '\n';
        std::exit(1);
    }
}
}

int main() {
    using namespace dreamer_diagnostics;
    auto estimate = Command("FL_HipY", {100, -.5f, 2.5f, 0, 0, 25},
                            {-.75f, 0, 10}, -3.5f, .32f, 30, 24, 100, 5);
    contains(estimate, "Rejected joint command: FL_HipY reason=estimated_torque,");
    contains(estimate, "estimated_PD_plus_FF_Nm=25");
    contains(estimate, "max_tau_Nm=24");
    contains(estimate, "tau_measured_Nm=10");
    excludes(estimate, "reason=kp,");
    auto measured = MeasuredJoint("FR_Knee", {3, -21, -37}, .349f, 2.8f, 20, 36);
    contains(measured, "reason=position,velocity,torque,");
    contains(measured, "dq_rad_s=-21");
    contains(measured, "tau_Nm=-37");
    auto bounds = Command("HL_HipY", {101, .5f, 5.5f, 31, -25, -26},
                          {0, 0, 0}, -3.5f, .32f, 30, 24, 100, 5);
    contains(bounds, "reason=kp,kd,position_target,velocity_target,feedforward,estimated_torque,");
    auto nonfinite = Command("HR_Knee", {100, 1, 2.5f, 0, 0,
                            std::numeric_limits<float>::infinity()},
                            {1, 0, 0}, .349f, 2.8f, 20, 36, 100, 5);
    contains(nonfinite, "reason=nonfinite_estimated_torque,");
    auto damping = Command("FL_Knee", {0, 0, 5, 0, 0, -40},
                           {1, 8, 0}, .349f, 2.8f, 20, 36, 100, 5);
    contains(damping, "reason=estimated_torque,");
    excludes(damping, "position_target,");
    std::cout << "PASS: 5 offline fault-format cases; no robot control\n";
}
