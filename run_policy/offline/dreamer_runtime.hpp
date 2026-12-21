#pragma once

// Shared Lite3 telemetry helpers for shadow inference and deployment.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <iostream>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <vector>

#include "lite3_dreamer_policy.h"
#include "receiver.h"

#ifdef DREAMER_DEPLOY
#include "state_machine.hpp"
#endif

namespace dreamer_rt {

using Clock = std::chrono::steady_clock;

inline double ms(Clock::duration d) {
    return std::chrono::duration<double, std::milli>(d).count();
}

struct Sample {
    RobotData data{};
    Clock::time_point received{};
    bool valid = false;
};

struct Latest {
    std::mutex mu;
    std::condition_variable cv;
    Sample last;
    void accept(const RobotData& d) {
        std::lock_guard<std::mutex> lock(mu);
        last = {d, Clock::now(), true};
        cv.notify_one();
    }
    Sample first() {
        std::unique_lock<std::mutex> lock(mu);
        if (!cv.wait_for(lock, std::chrono::seconds(3), [&] { return last.valid; }))
            throw std::runtime_error(
                "No SDK telemetry; check port/stream, do not request control");
        return last;
    }
    Sample get() {
        std::lock_guard<std::mutex> lock(mu);
        return last;
    }
};

inline constexpr float rad = 0.017453292519943295f;
inline const char* joint_names[] = {
    "FL_HipX", "FL_HipY", "FL_Knee", "FR_HipX", "FR_HipY", "FR_Knee",
    "HL_HipX", "HL_HipY", "HL_Knee", "HR_HipX", "HR_HipY", "HR_Knee"};

inline RobotBasicState observation(const RobotData& d, bool gyro_deg) {
    for (float x : d.imu.buffer_float)
        if (!std::isfinite(x)) throw std::runtime_error("Nonfinite IMU");
    RobotBasicState ro{};
    ro.base_rpy = rad * Vec3f(d.imu.angle_roll, d.imu.angle_pitch, d.imu.angle_yaw);
    ro.base_omega = (gyro_deg ? rad : 1.f) *
                    Vec3f(d.imu.angular_velocity_roll, d.imu.angular_velocity_pitch,
                          d.imu.angular_velocity_yaw);
    ro.base_acc = Vec3f(d.imu.acc_x, d.imu.acc_y, d.imu.acc_z);
    ro.base_rot_mat =
        (Eigen::AngleAxisf(ro.base_rpy(2), Vec3f::UnitZ()) *
         Eigen::AngleAxisf(ro.base_rpy(1), Vec3f::UnitY()) *
         Eigen::AngleAxisf(ro.base_rpy(0), Vec3f::UnitX()))
            .matrix();
    ro.joint_pos.resize(12);
    ro.joint_vel.resize(12);
    ro.joint_tau.resize(12);
    for (int i = 0; i < 12; ++i) {
        const auto& j = d.joint_data.joint_data[i];
        if (!std::isfinite(j.position) || !std::isfinite(j.velocity) ||
            !std::isfinite(j.torque) || !std::isfinite(j.temperature))
            throw std::runtime_error("Nonfinite joint telemetry");
        ro.joint_pos(i) = j.position;
        ro.joint_vel(i) = j.velocity;
        ro.joint_tau(i) = j.torque;
    }
    return ro;
}

inline void header(std::ostream& out) {
    out << "frame,tick,imu_timestamp,host_ms,tick_dt_ms,age_ms,wake_late_ms,"
           "inference_ms";
    for (auto prefix : {"rpy_raw", "gyro_raw", "gyro_rad_s", "acc", "gravity"})
        for (auto axis : {"x", "y", "z"}) out << ',' << prefix << '_' << axis;
    for (auto prefix : {"q", "dq", "tau", "temp", "raw_action", "action", "q_target"})
        for (auto name : joint_names) out << ',' << prefix << '_' << name;
    out << '\n';
}

template <class V>
inline void write3(std::ostream& out, const V& v) {
    for (int i = 0; i < 3; ++i) out << ',' << v(i);
}

inline double quantile(std::vector<double> v, double p) {
    std::sort(v.begin(), v.end());
    return v[std::min(v.size() - 1, size_t(std::ceil(p * v.size())) - 1)];
}

inline void stats(const char* label, const std::vector<double>& v) {
    std::cout << label << " p50/p95/max (ms): " << quantile(v, .5) << ' '
              << quantile(v, .95) << ' ' << *std::max_element(v.begin(), v.end())
              << '\n';
}

#ifdef DREAMER_DEPLOY
// Candidate commands terminate in memory. The staged matrix is transmitted
// only by the timed motion path.
class ShadowRobot final : public RobotInterface {
public:
    RobotBasicState observation{};
    double stamp = 0;
    ShadowRobot() : RobotInterface("Lite3_read_only", 12) {
        joint_cmd_ = MatXf::Zero(12, 5);
    }
    void Start() override {}
    void Stop() override {}
    double GetInterfaceTimeStamp() override { return stamp; }
    VecXf GetJointPosition() override { return observation.joint_pos; }
    VecXf GetJointVelocity() override { return observation.joint_vel; }
    VecXf GetJointTorque() override { return observation.joint_tau; }
    Vec3f GetImuRpy() override { return observation.base_rpy; }
    Vec3f GetImuOmega() override { return observation.base_omega; }
    Vec3f GetImuAcc() override { return observation.base_acc; }
    VecXf GetContactForce() override { return VecXf::Zero(4); }
    void SetJointCommand(Eigen::Matrix<float, Eigen::Dynamic, 5> input) override {
        joint_cmd_ = input;
    }
};

class ShadowCommand final : public UserCommandInterface {
public:
    void Start() override {}
    void Stop() override {}
    UserCommand GetUserCommand() override {
        UserCommand cmd{};
        cmd.target_mode = int(RobotMotionState::RLControlMode);
        return cmd;
    }
    void SetMotionStateFeedback(const MotionStateFeedback& feedback) override {
        msfb_ = feedback;
    }
};

class PreparedPolicy {
    std::shared_ptr<ShadowRobot> robot_ = std::make_shared<ShadowRobot>();
    StateMachine machine_;

public:
    PreparedPolicy(const std::string& model, unsigned seed)
        : machine_(RobotType::Lite3, robot_, std::make_shared<ShadowCommand>(), model,
                   seed) {}
    void OnEnter() { machine_.BeginPolicyShadow(); }
    void OnExit() { machine_.EndPolicyShadow(); }
    bool CarryIsReset() const {
        return machine_.ShadowRL().ShadowPolicy().CarryIsReset();
    }
    const auto& RawAction() const {
        return machine_.ShadowRL().ShadowPolicy().RawAction();
    }
    const auto& ClippedAction() const {
        return machine_.ShadowRL().ShadowPolicy().ClippedAction();
    }
    RobotAction GetRobotAction(const RobotBasicState& ro, double stamp) {
        robot_->observation = ro;
        robot_->stamp = stamp;
        machine_.StepPolicyShadow();
        RobotAction action{};
        action.kp = robot_->joint_cmd_.col(0);
        action.goal_joint_pos = robot_->joint_cmd_.col(1);
        action.kd = robot_->joint_cmd_.col(2);
        action.goal_joint_vel = robot_->joint_cmd_.col(3);
        action.tau_ff = robot_->joint_cmd_.col(4);
        return action;
    }
};
#endif

}  // namespace dreamer_rt
