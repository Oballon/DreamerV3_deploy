/**
 * @file state_machine.hpp
 * @brief for robot to switch control state by user command input
 * @author mazunwang
 * @version 1.0
 * @date 2024-05-29
 *
 * @copyright Copyright (c) 2024  DeepRobotics
 *
 */
#pragma once

#include "state_base.h"
#include "idle_state.hpp"
#include "standup_state.hpp"
#include "joint_damping_state.hpp"
#include "liedown_state.hpp"
#include "rl_control_state_onnx.hpp"
#include "data_streaming.hpp"

#if !defined(DREAMER_STATE_SIM) && !defined(DREAMER_DEPLOY)
#error "Lite3 Dreamer state machine requires DREAMER_DEPLOY or DREAMER_STATE_SIM"
#endif

class StateMachine {
private:
    std::shared_ptr<StateBase> current_controller_;
    std::shared_ptr<StateBase> idle_controller_;
    std::shared_ptr<StateBase> standup_controller_;
    std::shared_ptr<StateBase> rl_controller_;
    std::shared_ptr<StateBase> joint_damping_controller_;
    std::shared_ptr<StateBase> liedown_controller_;

    StateName current_state_name_, next_state_name_;

    std::shared_ptr<UserCommandInterface> uc_ptr_;
    std::shared_ptr<RobotInterface> ri_ptr_;
    std::shared_ptr<ControlParameters> cp_ptr_;

    std::shared_ptr<DataStreaming> ds_ptr_;

    void GetDataStreaming() {
        if (!ri_ptr_) return;
        VecXf pos = ri_ptr_->GetJointPosition();
        VecXf vel = ri_ptr_->GetJointVelocity();
        VecXf tau = ri_ptr_->GetJointTorque();
        Vec3f rpy = ri_ptr_->GetImuRpy();
        Vec3f acc = ri_ptr_->GetImuAcc();
        Vec3f omg = ri_ptr_->GetImuOmega();
        MatXf jc = ri_ptr_->GetJointCommand();

        ds_ptr_->InsertInterfaceTime(ri_ptr_->GetInterfaceTimeStamp());
        ds_ptr_->InsertJointData("q", pos);
        ds_ptr_->InsertJointData("dq", vel);
        ds_ptr_->InsertJointData("tau", tau);
        ds_ptr_->InsertJointData("q_cmd", jc.col(1));
        ds_ptr_->InsertJointData("tau_ff", jc.col(4));

        ds_ptr_->InsertImuData("rpy", rpy);
        ds_ptr_->InsertImuData("acc", acc);
        ds_ptr_->InsertImuData("omg", omg);

        if (!uc_ptr_) return;
        auto cmd = uc_ptr_->GetUserCommand();
        ds_ptr_->InsertCommandData("target_mode", float(cmd.target_mode));

        ds_ptr_->InsertStateData("current_state", StateBase::msfb_.current_state);

        ds_ptr_->SendData();
    }

    std::shared_ptr<StateBase> GetNextStatePtr(StateName state_name) {
        switch (state_name) {
            case StateName::kInvalid: {
                return nullptr;
            }
            case StateName::kIdle: {
                return idle_controller_;
            }
            case StateName::kStandUp: {
                return standup_controller_;
            }
            case StateName::kRLControl: {
                return rl_controller_;
            }
            case StateName::kJointDamping: {
                return joint_damping_controller_;
            }
            case StateName::kLieDown: {
                return liedown_controller_;
            }
            default: {
                std::cerr << "error state name" << std::endl;
            }
        }
        return nullptr;
    }

public:
    StateMachine(RobotType robot_type, std::shared_ptr<RobotInterface> robot,
                 std::shared_ptr<UserCommandInterface> commands, const std::string& model,
                 unsigned seed) {
        ri_ptr_ = robot;
        uc_ptr_ = commands;
        cp_ptr_ = std::make_shared<ControlParameters>(robot_type);

        std::shared_ptr<ControllerData> data_ptr = std::make_shared<ControllerData>();
        data_ptr->ri_ptr = ri_ptr_;
        data_ptr->uc_ptr = uc_ptr_;
        data_ptr->cp_ptr = cp_ptr_;
        ds_ptr_ = std::make_shared<DataStreaming>(false, false);
        data_ptr->ds_ptr = ds_ptr_;

        idle_controller_ = std::make_shared<IdleState>(robot_type, "idle_state", data_ptr);
        standup_controller_ =
            std::make_shared<StandUpState>(robot_type, "standup_state", data_ptr);
        rl_controller_ = std::make_shared<RLControlStateONNX>(robot_type, "rl_control",
                                                              data_ptr, model, seed);

        joint_damping_controller_ =
            std::make_shared<JointDampingState>(robot_type, "joint_damping", data_ptr);
        liedown_controller_ =
            std::make_shared<LieDownState>(robot_type, "liedown_state", data_ptr);

        current_controller_ = idle_controller_;
        current_state_name_ = kIdle;
        next_state_name_ = kIdle;

        ri_ptr_->Start();
        std::cout << "Robot interface started" << std::endl;
        uc_ptr_->Start();

        current_controller_->OnEnter();
    }
    ~StateMachine() {}

private:
    void ProcessFrame() {
        current_controller_->Run();

        if (current_controller_->LoseControlJudge())
            next_state_name_ = StateName::kJointDamping;
        else
            next_state_name_ = current_controller_->GetNextStateName();

        if (next_state_name_ != current_state_name_) {
            current_controller_->OnExit();
            std::cout << current_controller_->state_name_ << " ------------> ";
            current_controller_ = GetNextStatePtr(next_state_name_);
            std::cout << current_controller_->state_name_ << std::endl;
            current_controller_->OnEnter();
            current_state_name_ = next_state_name_;
        }
    }

public:
#ifdef DREAMER_STATE_SIM
    StateName RunOneSimulationFrame() {
        ProcessFrame();
        return current_state_name_;
    }
    const RLControlStateONNX& SimulationRL() const {
        return static_cast<const RLControlStateONNX&>(*rl_controller_);
    }
#endif

#ifdef DREAMER_DEPLOY
    // Exercise the actual RLControl state's observation and inference path,
    // without simulating or claiming a physical StandUp / RL transition.
    void BeginPolicyShadow() {
        if (current_state_name_ != kIdle || shadow_started_)
            throw std::runtime_error("Shadow requires fresh idle controller");
        rl_controller_->OnEnter();
        shadow_started_ = true;
    }
    void StepPolicyShadow() {
        if (!shadow_started_) throw std::runtime_error("Shadow not started");
        const unsigned before = ShadowRL().SimulationPolicySteps();
        rl_controller_->Run();
        if (ShadowRL().SimulationPolicySteps() != before + 1)
            throw std::runtime_error("RLControl rejected shadow observation");
    }
    void EndPolicyShadow() {
        if (!shadow_started_) return;
        rl_controller_->OnExit();
        idle_controller_->OnEnter();
        shadow_started_ = false;
    }
    const RLControlStateONNX& ShadowRL() const {
        return static_cast<const RLControlStateONNX&>(*rl_controller_);
    }
    void BeginMotionSession() {
        if (shadow_started_ || current_state_name_ != kIdle)
            throw std::runtime_error("Motion session requires idle");
        static_cast<RLControlStateONNX&>(*rl_controller_).EnableMotionSchedule();
        current_controller_->OnEnter();  // record fresh post-acquisition time
    }
    void RestartStandupAfterAcquisition() {
        if (shadow_started_ || current_state_name_ != kStandUp)
            throw std::runtime_error("Expected buffered StandUp before acquisition");
        current_controller_->OnEnter();  // re-record post-initialization joints/time
    }
    StateName CurrentState() const { return current_state_name_; }
    StateName StepMotionFrame() {
        if (shadow_started_) throw std::runtime_error("Shadow and motion are exclusive");
        // Preempt the usual Run() before producing another command on a fault.
        if (current_state_name_ != kIdle && current_state_name_ != kJointDamping &&
            (current_controller_->LoseControlJudge() ||
             uc_ptr_->GetUserCommand().target_mode ==
                 int(RobotMotionState::JointDamping))) {
            current_controller_->OnExit();
            current_state_name_ = next_state_name_ = kJointDamping;
            current_controller_ = joint_damping_controller_;
            current_controller_->OnEnter();
        } else {
            ProcessFrame();
        }
        return current_state_name_;
    }
    void Run() = delete;  // Native loop owns command staging and transmission.

private:
    bool shadow_started_ = false;
#endif
};
