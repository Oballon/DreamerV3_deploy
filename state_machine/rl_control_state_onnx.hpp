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
#if defined(DREAMER_STATE_SIM) || defined(DREAMER_DEPLOY_PREPARE)
#if defined(DREAMER_DEPLOY_PREPARE)
#if !defined(DREAMER_OFFLINE_ONLY) || !defined(DREAMER_SHADOW_ONLY) || defined(DREAMER_STATE_SIM)
#error "Deployment preparation is read-only and separate from simulation"
#endif
#elif !defined(DREAMER_SIM_ONLY) || !defined(BUILD_SIMULATION)
#error "Dreamer state simulator must not be built for hardware"
#endif
#include "lite3_dreamer_policy.h"
#include <stdexcept>
#include <chrono>
#else
#include "lite3_test_policy_runner_onnx.h"
#endif



class RLControlStateONNX : public StateBase
{
private:
    RobotBasicState rbs_;
    int state_run_cnt_;

    std::shared_ptr<PolicyRunnerBase> policy_ptr_;
#if defined(DREAMER_STATE_SIM) || defined(DREAMER_DEPLOY_PREPARE)
    double last_policy_stamp_ = -1.0;
    unsigned total_steps_ = 0;
    unsigned reset_count_ = 0;
#ifdef DREAMER_DEPLOY_PREPARE
    bool motion_schedule_ = false;
    double next_policy_stamp_ = -1.0;
#endif
#else
    std::shared_ptr<Lite3TestPolicyRunnerONNX> test_policy_;


    
    std::thread run_policy_thread_;
    bool start_flag_ = true;
#endif

    float policy_cost_time_ = 1;

    void UpdateRobotObservation(){
        rbs_.base_rpy     = ri_ptr_->GetImuRpy();
        rbs_.base_rot_mat = RpyToRm(rbs_.base_rpy);
        rbs_.projected_gravity = RmToProjectedGravity(rbs_.base_rot_mat);
        rbs_.base_omega   = ri_ptr_->GetImuOmega();
        rbs_.base_acc     = ri_ptr_->GetImuAcc();
        rbs_.joint_pos    = ri_ptr_->GetJointPosition();
        rbs_.joint_vel    = ri_ptr_->GetJointVelocity();
        rbs_.joint_tau    = ri_ptr_->GetJointTorque();
        // static Vec3f cmd_vel;
        // Vec3f cmd_vel_input = Vec3f(uc_ptr_->GetUserCommand().forward_vel_scale, 
        //                             uc_ptr_->GetUserCommand().side_vel_scale, 
        //                             uc_ptr_->GetUserCommand().turnning_vel_scale);

        // Eigen::Vector3f vel_delta = cmd_vel_input - cmd_vel;
        // const Eigen::Vector3f vel_delta_const(0.0015, 0.001, 0.0012);
        // for(int i=0;i<3;++i){
        //     if(fabs(vel_delta(i)) > vel_delta_const(i)) vel_delta(i) = Sign(vel_delta(i))*vel_delta_const(i);
        // }
        // cmd_vel+=vel_delta;           
        // rbs_.cmd_vel_normlized = cmd_vel;
        rbs_.cmd_vel_normlized = Vec3f(uc_ptr_->GetUserCommand().forward_vel_scale, 
                                    uc_ptr_->GetUserCommand().side_vel_scale, 
                                    uc_ptr_->GetUserCommand().turnning_vel_scale);
        
    }

#if !defined(DREAMER_STATE_SIM) && !defined(DREAMER_DEPLOY_PREPARE)
    void PolicyRunner(){
        int run_cnt_record = -1;
        while (start_flag_){
            
            if(state_run_cnt_%policy_ptr_->decimation_ == 0 && state_run_cnt_ != run_cnt_record){
                timespec start_timestamp, end_timestamp;
                clock_gettime(CLOCK_MONOTONIC,&start_timestamp);
                auto ra = policy_ptr_->GetRobotAction(rbs_);
                MatXf res = ra.ConvertToMat();
                ri_ptr_->SetJointCommand(res); // (current torque, not last torque, video content slip of the tongue)
                run_cnt_record = state_run_cnt_;
                clock_gettime(CLOCK_MONOTONIC,&end_timestamp);
                policy_cost_time_ = (end_timestamp.tv_sec-start_timestamp.tv_sec)*1e3 
                                    +(end_timestamp.tv_nsec-start_timestamp.tv_nsec)/1e6;
                // std::cout << "cost_time:  " << policy_cost_time_ << " ms\n";
            }
            std::this_thread::sleep_for(std::chrono::microseconds(100));
        }
    }

#endif
public:
#if defined(DREAMER_STATE_SIM) || defined(DREAMER_DEPLOY_PREPARE)
    RLControlStateONNX(const RobotType& robot_type, const std::string& state_name,
        std::shared_ptr<ControllerData> data_ptr, const std::string& model, unsigned seed)
        : StateBase(robot_type, state_name, data_ptr) {
        policy_ptr_ = std::make_shared<Lite3DreamerPolicy>(model, seed);
        policy_ptr_->DisplayPolicyInfo();
    }
    unsigned SimulationPolicySteps() const { return total_steps_; }
    unsigned SimulationResets() const { return reset_count_; }
    float SimulationPolicyMs() const { return policy_cost_time_; }
#ifdef DREAMER_DEPLOY_PREPARE
    void EnableMotionSchedule() { motion_schedule_ = true; }
    const Lite3DreamerPolicy& ShadowPolicy() const {
        return static_cast<const Lite3DreamerPolicy&>(*policy_ptr_);
    }
#endif
#else
    RLControlStateONNX(const RobotType& robot_type, const std::string& state_name, 
        std::shared_ptr<ControllerData> data_ptr):StateBase(robot_type, state_name, data_ptr){
        std::memset(&rbs_, 0, sizeof(rbs_));
        test_policy_ = std::make_shared<Lite3TestPolicyRunnerONNX>("test_onnx");
        policy_ptr_ = test_policy_;
        if(!policy_ptr_){
            std::cerr << "[ERROR] Failed to initialize ONNX policy runner." << std::endl;
            exit(0);
        }  
        policy_ptr_->DisplayPolicyInfo();
        }
#endif
    ~RLControlStateONNX(){}

    virtual void OnEnter() {
        state_run_cnt_ = -1;
#if defined(DREAMER_STATE_SIM) || defined(DREAMER_DEPLOY_PREPARE)
        policy_ptr_->OnEnter();
        if (!static_cast<Lite3DreamerPolicy&>(*policy_ptr_).CarryIsReset())
            throw std::runtime_error("RSSM reset failed");
        ++reset_count_;
        last_policy_stamp_ = -1.0;
#ifdef DREAMER_DEPLOY_PREPARE
        next_policy_stamp_ = -1.0;
#endif
#else
        start_flag_ = true;
        run_policy_thread_ = std::thread(std::bind(&RLControlStateONNX::PolicyRunner, this));
        policy_ptr_->OnEnter();
#endif
        StateBase::msfb_.UpdateCurrentState(RobotMotionState::RLControlMode);
        uc_ptr_->SetMotionStateFeedback(StateBase::msfb_);
    };

    virtual void OnExit() { 
#if defined(DREAMER_STATE_SIM) || defined(DREAMER_DEPLOY_PREPARE)
        // No stale RL command on the transition frame.
        ri_ptr_->SetJointCommand(MatXf::Zero(12, 5));
        last_policy_stamp_ = -1.0;
#else
        start_flag_ = false;
        run_policy_thread_.join();
#endif
        state_run_cnt_ = -1;
    }

    virtual void Run() {
#if defined(DREAMER_STATE_SIM) || defined(DREAMER_DEPLOY_PREPARE)
        // Safety/exit has precedence over a scheduled inference.
        if (LoseControlJudge() || GetNextStateName() != StateName::kRLControl) return;
        double stamp = ri_ptr_->GetInterfaceTimeStamp();
#ifdef DREAMER_DEPLOY_PREPARE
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
            std::chrono::steady_clock::now() - start).count();
        ri_ptr_->SetJointCommand(result);
        last_policy_stamp_ = stamp;
        ++total_steps_;
#else
        UpdateRobotObservation();
        ds_ptr_->InsertScopeData(0, policy_cost_time_);
        state_run_cnt_++;
#endif
    }

    virtual bool LoseControlJudge() {
        if(uc_ptr_->GetUserCommand().target_mode == int(RobotMotionState::JointDamping)) return true;
        return PostureUnsafeCheck();
    }

    bool PostureUnsafeCheck(){
        Vec3f rpy = ri_ptr_->GetImuRpy();
        if(fabs(rpy(0)) > 30./180*M_PI || fabs(rpy(1)) > 45./180*M_PI){
            std::cout << "posture value: " << 180./M_PI*rpy.transpose() << std::endl;
            return true;
        }
        return false;
    }

    virtual StateName GetNextStateName() {
        if(uc_ptr_->GetUserCommand().target_mode == int(RobotMotionState::LieDown)) return StateName::kLieDown;
        return StateName::kRLControl;
    }
};
