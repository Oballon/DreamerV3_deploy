/**
 * @file rl_control_state_onnx.hpp
 * @brief rl policy runnning state using onnx
 * @author Bo (Percy) Peng
 * @version 1.0
 * @date 2025-08-10
 *
 * @copyright Copyright (c) 2025  DeepRobotics
 *
 */

#pragma once

#include "state_base.h"
#include "policy_runner_base.hpp"
#if defined(DREAMER_DEPLOY)
#if !defined(DREAMER_OFFLINE_ONLY) || defined(DREAMER_STATE_SIM)
#error "Timed deployment is separate from simulation"
#endif
#elif defined(DREAMER_STATE_SIM)
#if !defined(DREAMER_SIM_ONLY) || !defined(BUILD_SIMULATION)
#error "Dreamer state simulator must not be built for hardware"
#endif
#else
#error "This Dreamer deployment build requires DREAMER_DEPLOY or DREAMER_STATE_SIM"
#endif
#include "lite3_dreamer_policy.h"
#include <chrono>
#include <stdexcept>

class RLControlStateONNX : public StateBase {
private:
    RobotBasicState rbs_;
    int state_run_cnt_;

    std::shared_ptr<PolicyRunnerBase> policy_ptr_;
    double last_policy_stamp_ = -1.0;
    unsigned total_steps_ = 0;
    unsigned reset_count_ = 0;
#ifdef DREAMER_DEPLOY
    bool motion_schedule_ = false;
    double next_policy_stamp_ = -1.0;
#endif

    float policy_cost_time_ = 1;

    void UpdateRobotObservation() {
        rbs_.base_rpy = ri_ptr_->GetImuRpy();
        rbs_.base_rot_mat = RpyToRm(rbs_.base_rpy);
        rbs_.projected_gravity = RmToProjectedGravity(rbs_.base_rot_mat);
        rbs_.base_omega = ri_ptr_->GetImuOmega();
        rbs_.base_acc = ri_ptr_->GetImuAcc();
        rbs_.joint_pos = ri_ptr_->GetJointPosition();
        rbs_.joint_vel = ri_ptr_->GetJointVelocity();
        rbs_.joint_tau = ri_ptr_->GetJointTorque();
        rbs_.cmd_vel_normlized = Vec3f(uc_ptr_->GetUserCommand().forward_vel_scale,
                                       uc_ptr_->GetUserCommand().side_vel_scale,
                                       uc_ptr_->GetUserCommand().turnning_vel_scale);
    }

public:
    RLControlStateONNX(const RobotType& robot_type, const std::string& state_name,
                       std::shared_ptr<ControllerData> data_ptr, const std::string& model,
                       unsigned seed)
        : StateBase(robot_type, state_name, data_ptr) {
        policy_ptr_ = std::make_shared<Lite3DreamerPolicy>(model, seed);
        policy_ptr_->DisplayPolicyInfo();
    }
    unsigned SimulationPolicySteps() const { return total_steps_; }
    unsigned SimulationResets() const { return reset_count_; }
    float SimulationPolicyMs() const { return policy_cost_time_; }
#ifdef DREAMER_DEPLOY
    void EnableMotionSchedule() { motion_schedule_ = true; }
    const Lite3DreamerPolicy& ShadowPolicy() const {
        return static_cast<const Lite3DreamerPolicy&>(*policy_ptr_);
    }
#endif
    ~RLControlStateONNX() {}

    virtual void OnEnter() {
        state_run_cnt_ = -1;
        policy_ptr_->OnEnter();
        if (!static_cast<Lite3DreamerPolicy&>(*policy_ptr_).CarryIsReset())
            throw std::runtime_error("RSSM reset failed");
        ++reset_count_;
        last_policy_stamp_ = -1.0;
#ifdef DREAMER_DEPLOY
        next_policy_stamp_ = -1.0;
#endif
        StateBase::msfb_.UpdateCurrentState(RobotMotionState::RLControlMode);
        uc_ptr_->SetMotionStateFeedback(StateBase::msfb_);
    };

    virtual void OnExit() {
        // No stale RL command on the transition frame.
        ri_ptr_->SetJointCommand(MatXf::Zero(12, 5));
        last_policy_stamp_ = -1.0;
        state_run_cnt_ = -1;
    }

    virtual void Run() {
        // Safety/exit has precedence over a scheduled inference.
        if (LoseControlJudge() || GetNextStateName() != StateName::kRLControl) return;
        double stamp = ri_ptr_->GetInterfaceTimeStamp();
#ifdef DREAMER_DEPLOY
        if (motion_schedule_) {
            if (next_policy_stamp_ < 0.0) next_policy_stamp_ = stamp;
            if (stamp + 1e-7 < next_policy_stamp_) return;
            if (stamp - next_policy_stamp_ >= 0.020)
                throw std::runtime_error("Missed whole policy period");
            next_policy_stamp_ += 0.020;
        }
        // The shadow host loop separately enforces its 20 ms deadline.
        if (last_policy_stamp_ >= 0.0 && stamp <= last_policy_stamp_)
            throw std::runtime_error("Non-increasing shadow timestamp");
#else
        if (last_policy_stamp_ >= 0.0) {
            double delta = stamp - last_policy_stamp_;
            if (delta < 0.020 - 1e-7) return;
            if (delta > 0.020 + 1e-7) throw std::runtime_error("Missed policy period");
        }
#endif
        UpdateRobotObservation();
        auto start = std::chrono::steady_clock::now();
        auto result = policy_ptr_->GetRobotAction(rbs_).ConvertToMat();
        policy_cost_time_ = std::chrono::duration<float, std::milli>(
                                std::chrono::steady_clock::now() - start)
                                .count();
        ri_ptr_->SetJointCommand(result);
        last_policy_stamp_ = stamp;
        ++total_steps_;
    }

    virtual bool LoseControlJudge() {
        if (uc_ptr_->GetUserCommand().target_mode == int(RobotMotionState::JointDamping))
            return true;
        return PostureUnsafeCheck();
    }

    bool PostureUnsafeCheck() {
        Vec3f rpy = ri_ptr_->GetImuRpy();
        if (fabs(rpy(0)) > 30. / 180 * M_PI || fabs(rpy(1)) > 45. / 180 * M_PI) {
            std::cout << "posture value: " << 180. / M_PI * rpy.transpose() << std::endl;
            return true;
        }
        return false;
    }

    virtual StateName GetNextStateName() {
        if (uc_ptr_->GetUserCommand().target_mode == int(RobotMotionState::LieDown))
            return StateName::kLieDown;
        return StateName::kRLControl;
    }
};
