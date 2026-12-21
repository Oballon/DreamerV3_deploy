// Real telemetry + normal Dreamer inference. Outputs only CSV, never motion commands.
#ifndef DREAMER_SHADOW_ONLY
#error "Read-only shadow target only"
#endif
#include <functional>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <memory>
#include <thread>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <iomanip>
#include <limits>
#include <algorithm>
#include <stdexcept>
#include <vector>
#include <string>
#include "receiver.h"
#include "lite3_dreamer_policy.h"
#ifdef DREAMER_DEPLOY_PREPARE
#include <limits.h>
#include <unistd.h>
#include "state_machine.hpp"
#include "sender.h"
#include "dreamer_motion_config.h"
#include "dreamer_fault_diagnostics.hpp"
#include "dreamer_timing_guard.hpp"
#include <poll.h>
#include <csignal>
#include <cerrno>
MotionStateFeedback StateBase::msfb_;
#endif

namespace {
using Clock=std::chrono::steady_clock;
double ms(Clock::duration d) { return std::chrono::duration<double,std::milli>(d).count(); }
struct Sample {
    RobotData data{};
    Clock::time_point received{};
    bool valid=false;
};
struct Latest {
    std::mutex mu;
    std::condition_variable cv;
    Sample last;
    void accept(const RobotData& d) {
        std::lock_guard<std::mutex> lock(mu);
        last={d,Clock::now(),true};
        cv.notify_one();
    }
    Sample first() {
        std::unique_lock<std::mutex> lock(mu);
        if(!cv.wait_for(lock,std::chrono::seconds(3),[&]{return last.valid;}))
            throw std::runtime_error("No SDK telemetry; check port/stream, do not request control");
        return last;
    }
    Sample get() {
        std::lock_guard<std::mutex> lock(mu);
        return last;
    }
};
constexpr float rad=0.017453292519943295f;
const char* joint_names[]={"FL_HipX","FL_HipY","FL_Knee","FR_HipX","FR_HipY","FR_Knee",
    "HL_HipX","HL_HipY","HL_Knee","HR_HipX","HR_HipY","HR_Knee"};

RobotBasicState observation(const RobotData& d,bool gyro_deg) {
    for(float x:d.imu.buffer_float)
        if(!std::isfinite(x)) throw std::runtime_error("Nonfinite IMU");
    RobotBasicState ro{};
    ro.base_rpy=rad*Vec3f(d.imu.angle_roll,d.imu.angle_pitch,d.imu.angle_yaw);
    ro.base_omega=(gyro_deg?rad:1.f)*Vec3f(d.imu.angular_velocity_roll,
        d.imu.angular_velocity_pitch,d.imu.angular_velocity_yaw);
    ro.base_acc=Vec3f(d.imu.acc_x,d.imu.acc_y,d.imu.acc_z);
    ro.base_rot_mat=(Eigen::AngleAxisf(ro.base_rpy(2),Vec3f::UnitZ())*
                     Eigen::AngleAxisf(ro.base_rpy(1),Vec3f::UnitY())*
                     Eigen::AngleAxisf(ro.base_rpy(0),Vec3f::UnitX())).matrix();
    ro.joint_pos.resize(12); ro.joint_vel.resize(12); ro.joint_tau.resize(12);
    for(int i=0;i<12;++i) {
        const auto& j=d.joint_data.joint_data[i];
        if(!std::isfinite(j.position)||!std::isfinite(j.velocity)||
           !std::isfinite(j.torque)||!std::isfinite(j.temperature))
            throw std::runtime_error("Nonfinite joint telemetry");
        ro.joint_pos(i)=j.position; ro.joint_vel(i)=j.velocity; ro.joint_tau(i)=j.torque;
    }
    return ro;
}

#ifdef DREAMER_DEPLOY_PREPARE
// All candidate commands terminate in memory. Neither this class nor the
// preparation executable constructs a HardwareInterface or SDK Sender.
class ShadowRobot final : public RobotInterface {
public:
    RobotBasicState observation{};
    double stamp=0;
    ShadowRobot():RobotInterface("Lite3_read_only",12) {
        joint_cmd_=MatXf::Zero(12,5);
    }
    void Start() override {}
    void Stop() override {}
    double GetInterfaceTimeStamp() override {return stamp;}
    VecXf GetJointPosition() override {return observation.joint_pos;}
    VecXf GetJointVelocity() override {return observation.joint_vel;}
    VecXf GetJointTorque() override {return observation.joint_tau;}
    Vec3f GetImuRpy() override {return observation.base_rpy;}
    Vec3f GetImuOmega() override {return observation.base_omega;}
    Vec3f GetImuAcc() override {return observation.base_acc;}
    VecXf GetContactForce() override {return VecXf::Zero(4);}
    void SetJointCommand(Eigen::Matrix<float,Eigen::Dynamic,5> input) override {
        joint_cmd_=input;
    }
};
class ShadowCommand final : public UserCommandInterface {
public:
    void Start() override {}
    void Stop() override {}
    UserCommand GetUserCommand() override {
        UserCommand cmd{};
        cmd.target_mode=int(RobotMotionState::RLControlMode);
        return cmd;
    }
    void SetMotionStateFeedback(const MotionStateFeedback& feedback) override {
        msfb_=feedback;
    }
};
class PreparedPolicy {
    std::shared_ptr<ShadowRobot> robot_=std::make_shared<ShadowRobot>();
    StateMachine machine_;
public:
    PreparedPolicy(const std::string& model,unsigned seed):
        machine_(RobotType::Lite3,robot_,std::make_shared<ShadowCommand>(),model,seed) {}
    void OnEnter(){machine_.BeginPolicyShadow();}
    void OnExit(){machine_.EndPolicyShadow();}
    bool CarryIsReset() const {return machine_.ShadowRL().ShadowPolicy().CarryIsReset();}
    const auto& RawAction() const {return machine_.ShadowRL().ShadowPolicy().RawAction();}
    const auto& ClippedAction() const {return machine_.ShadowRL().ShadowPolicy().ClippedAction();}
    RobotAction GetRobotAction(const RobotBasicState& ro,double stamp) {
        robot_->observation=ro;
        robot_->stamp=stamp;
        machine_.StepPolicyShadow();
        RobotAction action{};
        action.kp=robot_->joint_cmd_.col(0);
        action.goal_joint_pos=robot_->joint_cmd_.col(1);
        action.kd=robot_->joint_cmd_.col(2);
        action.goal_joint_vel=robot_->joint_cmd_.col(3);
        action.tau_ff=robot_->joint_cmd_.col(4);
        return action;
    }
};
#include "dreamer_motion.hpp"
#endif

void header(std::ostream& out) {
    out<<"frame,tick,imu_timestamp,host_ms,tick_dt_ms,age_ms,wake_late_ms,inference_ms";
    for(auto prefix:{"rpy_raw","gyro_raw","gyro_rad_s","acc","gravity"})
        for(auto axis:{"x","y","z"}) out<<','<<prefix<<'_'<<axis;
    for(auto prefix:{"q","dq","tau","temp","raw_action","action","q_target"})
        for(auto name:joint_names) out<<','<<prefix<<'_'<<name;
    out<<'\n';
}
template<class V> void write3(std::ostream& out,const V& v) {
    for(int i=0;i<3;++i) out<<','<<v(i);
}
double quantile(std::vector<double> v,double p) {
    std::sort(v.begin(),v.end());
    return v[std::min(v.size()-1,size_t(std::ceil(p*v.size()))-1)];
}
void stats(const char* label,const std::vector<double>& v) {
    std::cout<<label<<" p50/p95/max (ms): "<<quantile(v,.5)<<' '<<quantile(v,.95)<<' '
             <<*std::max_element(v.begin(),v.end())<<'\n';
}
}

int main(int argc,char** argv) {
    int status=1;
    try {
#ifdef DREAMER_DEPLOY_PREPARE
        if(argc==2 && std::string(argv[1])=="--help") {
            std::cout<<"dreamer_deploy MODEL CSV FRAMES deg/s|rad/s\n"
                     <<"dreamer_deploy --check-config (no SDK or motor commands)\n"
                     <<"Official RLControl; read-only commands unchanged.\n"
                     <<"dreamer_deploy --motion MODEL MAX_SECONDS (site-selected 15..60)\n"
                     <<"Timed trial only; thermal protection under SDK is unverified.\n";
            return 0;
        }
        if(argc==2 && std::string(argv[1])=="--check-config") {
            const auto cfg=ConfiguredLimits();
            CheckMotionLimits(cfg);
            std::cout<<"PASS: numeric configuration only; no SDK or motor commands.\n";
            std::cout<<"Torque ceilings (Nm): "<<cfg.limits[0].max_tau<<' '
                     <<cfg.limits[1].max_tau<<' '<<cfg.limits[2].max_tau<<"\n";
            std::cout<<"Thermal safety: UNVERIFIED; SDK temperature unavailable.\n"
                     <<"Timed trial only, duration required; numeric check is not physical motion clearance.\n";
            return 0;
        }
        if(argc>=2 && std::string(argv[1])=="--motion") {
            if(argc!=4) throw std::runtime_error("Explicit site-approved MAX_SECONDS required; no unlimited mode");
            const std::string input=argv[3];
            if (input.empty() || input.size()>2 ||
                input.find_first_not_of("0123456789")!=std::string::npos)
                throw std::runtime_error("MAX_SECONDS must be an integer 15..60");
            const auto seconds=std::stoul(input);
            if (seconds<kMinTrialSeconds || seconds>kMaxTrialSeconds)
                throw std::runtime_error("MAX_SECONDS must be an integer 15..60");
            status=RunMotion(argv[2],static_cast<uint32_t>(seconds)); // checked before SDK construction
            std::cout.flush(); std::cerr.flush();
            std::_Exit(status);
        }
#endif
        if(argc!=5) throw std::runtime_error("usage: MODEL CSV FRAMES deg/s|rad/s");
        const auto count=std::stoul(argv[3]);
        if(count<2||count>3000) throw std::runtime_error("FRAMES must be 2..3000");
        std::string unit=argv[4];
        if(unit!="deg/s"&&unit!="rad/s") throw std::runtime_error("Explicit gyro unit required");
        {std::ifstream old(argv[2]); if(old.good()) throw std::runtime_error("CSV exists");}
#ifdef DREAMER_DEPLOY_PREPARE
        PreparedPolicy policy(argv[1],0);
        std::cout<<"DEPLOY PREPARATION ONLY: official RLControl, no physical state transition.\n";
#else
        Lite3DreamerPolicy policy(argv[1],0);
#endif
        policy.OnEnter();
        if(!policy.CarryIsReset()) throw std::runtime_error("Carry reset failed");
        std::ofstream out(argv[2]);
        if(!out) throw std::runtime_error("Cannot create CSV");
        out<<std::setprecision(9);
        header(out);
        // Receiver callback is the only reader of its state reference.
        // No Sender, no ControlGet, no HardwareInterface. SDK has no StopWork API.
        auto latest=std::make_shared<Latest>();
        auto receiver=new Receiver();
        receiver->RegisterCallBack([receiver,latest](int code){
            if(code==0x0906) latest->accept(receiver->GetState());
        });
        receiver->StartWork();
        auto first=latest->first();
        auto start=Clock::now();
        auto deadline=start;
        uint32_t previous=first.data.tick;
        std::vector<double> inference,age,cycle,scheduling;
        inference.reserve(count); age.reserve(count); cycle.reserve(count); scheduling.reserve(count);
        std::cout<<"SHADOW ONLY; no motion commands. Gyro unit assumption: "<<unit<<'\n';
        for(size_t i=0;i<count;++i) {
            std::this_thread::sleep_until(deadline);
            auto t=Clock::now();
            auto sample=latest->get();
            auto now=Clock::now();
            if(!sample.valid) throw std::runtime_error("Missing telemetry");
            double age_ms=ms(now-sample.received), late=ms(t-deadline);
            if(age_ms>20.0||late>20.0) throw std::runtime_error("Stale telemetry or missed scheduling deadline");
            uint32_t dt=sample.data.tick-previous;
            if(i>0&&(dt==0||dt>40)) throw std::runtime_error("Duplicate or gapped robot tick");
            previous=sample.data.tick;
            auto ro=observation(sample.data,unit=="deg/s");
            auto before=Clock::now();
#ifdef DREAMER_DEPLOY_PREPARE
            auto action=policy.GetRobotAction(ro,static_cast<double>(sample.data.tick)*0.001);
#else
            auto action=policy.GetRobotAction(ro);
#endif
            auto cost=ms(Clock::now()-before);
            if(!action.goal_joint_pos.allFinite()) throw std::runtime_error("Invalid candidate target");
            auto& d=sample.data;
            out<<i<<','<<d.tick<<','<<d.imu.timestamp<<','<<ms(t-start)<<','<<(i==0?0:dt)
               <<','<<age_ms<<','<<late<<','<<cost;
            write3(out,Vec3f(d.imu.angle_roll,d.imu.angle_pitch,d.imu.angle_yaw));
            write3(out,Vec3f(d.imu.angular_velocity_roll,d.imu.angular_velocity_pitch,d.imu.angular_velocity_yaw));
            write3(out,ro.base_omega); write3(out,ro.base_acc);
            Vec3f gravity=ro.base_rot_mat.transpose()*Vec3f(0,0,-1);
            write3(out,gravity);
            for(int j=0;j<12;++j) out<<','<<ro.joint_pos(j);
            for(int j=0;j<12;++j) out<<','<<ro.joint_vel(j);
            for(int j=0;j<12;++j) out<<','<<ro.joint_tau(j);
            for(auto& j:d.joint_data.joint_data) out<<','<<j.temperature;
            for(float x:policy.RawAction()) out<<','<<x;
            for(float x:policy.ClippedAction()) out<<','<<x;
            for(int j=0;j<12;++j) out<<','<<action.goal_joint_pos(j);
            out<<'\n';
            if(!out) throw std::runtime_error("CSV write failed");
            auto elapsed=ms(Clock::now()-t);
            inference.push_back(cost); age.push_back(age_ms); cycle.push_back(elapsed); scheduling.push_back(late);
            if(i==0) {
                std::cout<<"Initial RPY (deg): "<<(ro.base_rpy/rad).transpose()<<"\n"
                         <<"Initial gyro (converted rad/s): "<<ro.base_omega.transpose()<<"\n"
                         <<"Initial q (rad): "<<ro.joint_pos.transpose()<<"\n"
                         <<"Initial target (not sent): "<<action.goal_joint_pos.transpose()<<'\n';
            }
            deadline+=std::chrono::milliseconds(20);
            if(Clock::now()>=deadline) throw std::runtime_error("20 ms shadow cycle missed; partial CSV retained");
        }
#ifdef DREAMER_DEPLOY_PREPARE
        policy.OnExit();
#endif
        out.close();
        if(!out) throw std::runtime_error("CSV close failed");
        std::cout<<"Frames: "<<inference.size()<<"\n";
        stats("Inference",inference); stats("Telemetry age",age);
        stats("Shadow processing (excludes sleep)",cycle); stats("Wake lateness",scheduling);
        std::cout<<"PASS: live shadow inference only; NOT unit/axis or motion clearance.\n";
        status=0;
    } catch(const std::exception& e) {std::cerr<<"Shadow stopped: "<<e.what()<<'\n';}
    std::cout.flush(); std::cerr.flush();
    // SDK receive thread lifetime is the process lifetime. No control acquired.
    std::_Exit(status);
}
