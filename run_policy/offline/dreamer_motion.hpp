// Included inside the native deployment TU, after dreamer_rt telemetry types.
// Site configuration is supplied out-of-line.
void CheckMotionLimits(const ReviewedMotionConfig& cfg) {
    if (cfg.ip.empty() || cfg.port == 0 || !std::isfinite(cfg.max_roll) ||
        !std::isfinite(cfg.max_pitch) || cfg.max_roll <= 0 || cfg.max_pitch <= 0)
        throw std::runtime_error("Missing reviewed motion endpoint/posture limits");
    for (const auto& l : cfg.limits) {
        if (!std::isfinite(l.q_min) || !std::isfinite(l.q_max) || l.q_min >= l.q_max ||
            !std::isfinite(l.max_dq) || l.max_dq <= 0 ||
            !std::isfinite(l.max_tau) || l.max_tau <= 0 ||
            !std::isfinite(l.max_kp) || l.max_kp <= 0 ||
            !std::isfinite(l.max_kd) || l.max_kd <= 0)
            throw std::runtime_error("Missing reviewed joint limits");
    }
}
void CheckMotionConfig(const ReviewedMotionConfig& cfg) {
    CheckMotionLimits(cfg);
    if (cfg.thermal!=ThermalProtection::SiteApprovedTimedTrial || cfg.trial_seconds<kMinTrialSeconds ||
        cfg.trial_seconds>kMaxTrialSeconds)
        throw std::runtime_error("No bounded site-approved thermal risk exception");
}
void ExtractSdkTemps(const Sample& s, float temps[12]) {
    for (int i=0; i<12; ++i) temps[i]=s.data.joint_data.joint_data[i].temperature;
}
dreamer_thermal::Report CurrentMotorReport(const Sample& s) {
    float sdk_temps[12];
    ExtractSdkTemps(s, sdk_temps);
    const auto sdk=dreamer_thermal::ClassifyMotorTemps(sdk_temps, 12, "sdk");
    static dreamer_thermal::Report vendor;
    static Clock::time_point vendor_stamp{};
    if (vendor_stamp.time_since_epoch().count()==0 ||
        ms(Clock::now()-vendor_stamp)>=500.0) {
        vendor=dreamer_thermal::ReadVendorMotorTemps();
        vendor_stamp=Clock::now();
    }
    return dreamer_thermal::CombineMotorReports(sdk, vendor);
}
void CheckThermal(const Sample& s, bool require_ready) {
    const auto motors=CurrentMotorReport(s);
    const auto host=dreamer_thermal::ReadHostTempC();
    if (dreamer_thermal::BlocksMotion(motors, host) ||
        (require_ready && !dreamer_thermal::ReadyToArm(motors, host)))
        throw std::runtime_error("Thermal check rejected: "+
            dreamer_thermal::FormatReport(motors)+"; "+
            dreamer_thermal::FormatReport(host));
}
void CheckMotionSample(const Sample& s, const RobotBasicState& ro, const ReviewedMotionConfig& cfg) {
    // Prefer SDK temperatures when they are plausible. All-zero SDK readings
    // are unavailable; a fresh vendor log may still supply motor temperatures.
    // Timed trial remains a bound, not a substitute for an overtemp trip.
    if (cfg.thermal!=ThermalProtection::SiteApprovedTimedTrial || cfg.trial_seconds<kMinTrialSeconds ||
        cfg.trial_seconds>kMaxTrialSeconds)
        throw std::runtime_error("No bounded site-approved thermal risk exception");
    if (!s.valid || ms(Clock::now()-s.received) >= 20.0)
        throw std::runtime_error("Motion telemetry expired: valid="+std::to_string(s.valid)+
            " sample_age_ms="+std::to_string(ms(Clock::now()-s.received)));
    CheckThermal(s, false);
    if (std::abs(ro.base_rpy(0)) > cfg.max_roll || std::abs(ro.base_rpy(1)) > cfg.max_pitch)
        throw std::runtime_error("Motion posture rejected: roll_rad="+std::to_string(ro.base_rpy(0))+
            " max_roll_rad="+std::to_string(cfg.max_roll)+
            " pitch_rad="+std::to_string(ro.base_rpy(1))+" max_pitch_rad="+std::to_string(cfg.max_pitch));
    for (int i=0; i<12; ++i) {
        const auto& l=cfg.limits[i];
        if (ro.joint_pos(i)<l.q_min || ro.joint_pos(i)>l.q_max ||
            std::abs(ro.joint_vel(i))>l.max_dq || std::abs(ro.joint_tau(i))>l.max_tau)
            throw std::runtime_error(dreamer_diagnostics::MeasuredJoint(
                joint_names[i], {ro.joint_pos(i),ro.joint_vel(i),ro.joint_tau(i)},
                l.q_min,l.q_max,l.max_dq,l.max_tau));
    }
}
void CheckMotionCommandBounds(const MatXf& cmd,const RobotBasicState& ro,const ReviewedMotionConfig& cfg,
                              bool reject_estimated_torque) {
    if (cmd.rows()!=12 || cmd.cols()!=5 || !cmd.allFinite())
        throw std::runtime_error("Invalid joint command matrix");
    for (int i=0; i<12; ++i) {
        const auto& l=cfg.limits[i];
        const float kp=cmd(i,0), q=cmd(i,1), kd=cmd(i,2), dq=cmd(i,3), ff=cmd(i,4);
        const float estimated=dreamer_command_limit::EstimatedTorque(
            kp,q,kd,dq,ff,ro.joint_pos(i),ro.joint_vel(i));
        if (kp<0 || kp>l.max_kp || kd<0 || kd>l.max_kd ||
            (kp>0 && (q<l.q_min || q>l.q_max)) || std::abs(dq)>l.max_dq ||
            std::abs(ff)>l.max_tau || !std::isfinite(estimated) ||
            (reject_estimated_torque && std::abs(estimated)>l.max_tau))
            throw std::runtime_error(dreamer_diagnostics::Command(
                joint_names[i], {kp,q,kd,dq,ff,estimated},
                {ro.joint_pos(i),ro.joint_vel(i),ro.joint_tau(i)},
                l.q_min,l.q_max,l.max_dq,l.max_tau,l.max_kp,l.max_kd));
    }
}
RobotCmd EncodeMotionCommand(const MatXf& cmd,const RobotBasicState& ro,const ReviewedMotionConfig& cfg) {
    // Application commands may be projected onto the reviewed envelope.
    // Hidden SDK handback damping is validated separately and must still reject.
    CheckMotionCommandBounds(cmd,ro,cfg,false);
    RobotCmd result{};
    for (int i=0; i<12; ++i) {
        const auto& l=cfg.limits[i];
        float kp=cmd(i,0), q=cmd(i,1), kd=cmd(i,2), dq=cmd(i,3), ff=cmd(i,4);
        if (!dreamer_command_limit::SaturateJointCommand(
                kp,q,kd,dq,ff,ro.joint_pos(i),ro.joint_vel(i),l.q_min,l.q_max,l.max_tau)) {
            const float estimated=dreamer_command_limit::EstimatedTorque(
                kp,q,kd,dq,ff,ro.joint_pos(i),ro.joint_vel(i));
            throw std::runtime_error(dreamer_diagnostics::Command(
                joint_names[i], {kp,q,kd,dq,ff,estimated},
                {ro.joint_pos(i),ro.joint_vel(i),ro.joint_tau(i)},
                l.q_min,l.q_max,l.max_dq,l.max_tau,l.max_kp,l.max_kd));
        }
        auto& joint=result.joint_cmd[i];
        joint.kp=kp; joint.position=q; joint.kd=kd; joint.velocity=dq; joint.torque=ff;
    }
    return result;
}

volatile std::sig_atomic_t motion_interrupt=0;
void MotionSignal(int) {motion_interrupt=1;}

// Normal return and fault termination are separate. The installed SDK's
// ControlGet(ROBOT) internally sends a kd=5 damping command, waits two
// seconds, then requests ROBOT mode. It is not an emergency stop.
class MotionPort {
    Sender* sender_=nullptr;
    bool attempted_=false, requested_=false, blocked_=false, handback_returned_=false;
    Clock::time_point deadline_{};
    // The host deadline cannot interrupt a blocking vendor call or prove
    // drive disable. Physical stop remains the independent fallback.
    void RequireTime(std::chrono::milliseconds remaining=std::chrono::milliseconds(0)) {
        if (!attempted_ || Clock::now()+remaining>=deadline_) {
            blocked_=true;
            throw std::runtime_error("Trial budget exhausted/insufficient; host commands stopped, independent stop required");
        }
    }
public:
    MotionPort()=default;
    MotionPort(const MotionPort&)=delete;
    MotionPort& operator=(const MotionPort&)=delete;
    void CheckDeadline() { if (attempted_) RequireTime(); }
    bool EndingSoon() const {
        return attempted_ && Clock::now()+std::chrono::seconds(8)>=deadline_;
    }
    void Acquire(const ReviewedMotionConfig& cfg) {
        CheckMotionConfig(cfg);
        if (attempted_ || blocked_ || motion_interrupt)
            throw std::runtime_error("Acquisition blocked");
        attempted_=true;
        // RobotStateInit can block for several seconds. Keep a separate init
        // budget so the useful stand/walk window is not consumed by reset.
        deadline_=Clock::now()+std::chrono::seconds(12);
        RequireTime();
        sender_=new Sender(cfg.ip,cfg.port);
        RequireTime();
        if (motion_interrupt) throw std::runtime_error("Interrupted before SDK reset");
        sender_->RobotStateInit(); // Vendor reset can cause physical motion.
        RequireTime();
        if (motion_interrupt) throw std::runtime_error("Interrupted before SDK request");
        sender_->ControlGet(SDK);
        RequireTime();
        requested_=true; // API returned; not a firmware acknowledgement
        deadline_=Clock::now()+std::chrono::seconds(cfg.trial_seconds);
    }
    void Send(RobotCmd& cmd) {
        SendImpl(cmd,true);
    }
    void SendFaultDamping(RobotCmd& cmd) {
        SendImpl(cmd,false);
    }
    void SendImpl(RobotCmd& cmd, bool respect_interrupt) {
        if (!sender_ || !requested_ || blocked_ || (respect_interrupt && motion_interrupt))
            throw std::runtime_error("Motion transmission blocked");
        RequireTime();
        try {sender_->SendCmd(cmd); RequireTime();}
        catch (...) {blocked_=true; throw;}
    }
    // Called only after an intentional LieDown/JointDamping -> Idle exit.
    // The pre-call check is not validation of the following two seconds,
    // firmware ownership, or independent motor stop.
    void CompleteNormalHandback(const Sample& s,const RobotBasicState& ro,
                                const ReviewedMotionConfig& cfg) {
        if (!sender_ || !requested_ || blocked_ || motion_interrupt)
            throw std::runtime_error("Normal handback blocked");
        CheckMotionSample(s,ro,cfg);
        // Validate the installed SDK's hidden damping command too.
        // Site review must confirm this exact installed SDK implementation.
        MatXf hidden=MatXf::Zero(12,5);
        hidden.col(2).setConstant(5.f);
        // Installed SDK sends this damping command itself. Do not saturate it.
        CheckMotionCommandBounds(hidden,ro,cfg,true);
        if (motion_interrupt || ms(Clock::now()-s.received)>=20.0)
            throw std::runtime_error("Normal handback observation expired/interrupted");
        // Installed SDK alone sleeps two seconds during handback. Leave
        // headroom before starting the blocking call; no hard real-time
        // guarantee is claimed for that call or for firmware behavior.
        RequireTime(std::chrono::milliseconds(3000));
        blocked_=true; // single attempt; never resume or retry on failure
        sender_->ControlGet(ROBOT);
        handback_returned_=true;
        RequireTime();
        if (motion_interrupt)
            throw std::runtime_error("Interrupted during SDK handback; ownership unconfirmed");
    }
    ~MotionPort(){
        // No SDK traffic in exception unwinding or destructor. In
        // particular, do not emit unchecked hidden damping on bad telemetry.
        // This only ends host transmission; it does NOT stop the drives.
        if (attempted_ && !handback_returned_)
            std::cerr<<"FAULT EXIT: host transmission ended without completed normal handback request; "
                       "independent stop required; motor state unknown\n";
    }
    // SDK lifetime extends to process exit; no documented shutdown contract
    // for the installed SDK's detached socket thread.
};
class TerminalCommand final : public UserCommandInterface {
    UserCommand cmd_{};
public:
    TerminalCommand(){cmd_.target_mode=RobotMotionState::WaitingForStand;}
    void Start() override {}
    void Stop() override {}
    UserCommand GetUserCommand() override {return cmd_;}
    void SetMotionStateFeedback(const MotionStateFeedback& feedback) override {msfb_=feedback;}
    void Set(int mode){cmd_.target_mode=mode;}
};
// Read only complete terminal lines without blocking the control loop.
class TerminalLines {
    std::string pending_;
public:
    bool Poll(std::vector<std::string>& lines) {
        pollfd p{STDIN_FILENO,POLLIN,0};
        int r=poll(&p,1,0);
        if (r<0) {if (errno==EINTR) return true; return false;}
        if (r==0) return true;
        if (p.revents&(POLLERR|POLLHUP|POLLNVAL)) return false;
        char data[128];
        const auto n=read(STDIN_FILENO,data,sizeof(data));
        if(n<=0) return false;
        pending_.append(data,static_cast<size_t>(n));
        if(pending_.size()>256) return false;
        size_t pos;
        while ((pos=pending_.find('\n'))!=std::string::npos) {
            lines.push_back(pending_.substr(0,pos));
            pending_.erase(0,pos+1);
        }
        return true;
    }
};

// A new time epoch is allowed only before the first application joint
// command. A reset during active control remains a hard fault. The same
// twenty millisecond post-handoff budget is retained.
Sample PostAcquisitionSample(const std::shared_ptr<Latest>& latest,MotionPort& port,
                             Clock::time_point handoff) {
    Sample anchor{};
    while (ms(Clock::now()-handoff)<20.0) {
        port.CheckDeadline();
        if (motion_interrupt) throw std::runtime_error("Interrupted acquisition");
        const auto sample=latest->get();
        if (sample.valid && sample.received>handoff &&
            (!anchor.valid || sample.received>anchor.received)) {
            if (anchor.valid) {
                if (dreamer_timing::TickSmallRegression(sample.data.tick,anchor.data.tick)) {
                    anchor=sample;
                    continue;
                }
                const uint32_t dt=dreamer_timing::TickDelta(sample.data.tick,anchor.data.tick);
                const double arrival=ms(sample.received-anchor.received);
                if (dreamer_timing::PostAcquisitionPair(dt,arrival) &&
                    ms(Clock::now()-sample.received)<20.0 && ms(Clock::now()-handoff)<20.0)
                    return sample;
                // No application joint command has been transmitted yet.
                // Record a new candidate epoch, without extending the budget.
            }
            anchor=sample;
        }
        std::this_thread::sleep_for(std::chrono::microseconds(200));
    }
    throw std::runtime_error("No two advancing post-acquisition samples within 20 ms; last_tick="+
        std::to_string(anchor.data.tick));
}

void TryFaultDamping(MotionPort& port, const std::shared_ptr<Latest>& latest,
                     const ReviewedMotionConfig& cfg);

int RunMotion(const std::string& model,uint32_t trial_seconds) {
    // Must happen before Receiver construction, terminal arming, or Sender.
    const auto cfg=ReviewedConfig(trial_seconds);
    CheckMotionConfig(cfg);
    std::cout<<"SITE-APPROVED TIMED TRIAL; firmware thermal protection under SDK remains UNVERIFIED.\n"
             <<"Host trips on plausible motor/host overtemp; all-zero SDK temperatures are unavailable.\n"
             <<"Init budget: 12 s. Control/exit budget after SDK request: "<<cfg.trial_seconds<<" s.\n"
             <<"Plan normal exit early; independent stop and on-site supervision required.\n";
    if (!isatty(STDIN_FILENO)) throw std::runtime_error("Motion requires a local interactive terminal");
    motion_interrupt=0;
    std::signal(SIGINT,MotionSignal);
    std::signal(SIGTERM,MotionSignal);
    auto latest=std::make_shared<Latest>();
    auto receiver=new Receiver(); // reviewed installed SDK starts automatically
    receiver->RegisterCallBack([receiver,latest](int code){
        if(code==0x0906) latest->accept(receiver->GetState());
    });
    auto robot=std::make_shared<ShadowRobot>(); // staged matrix; never sends itself
    auto user=std::make_shared<TerminalCommand>();
    auto s=latest->first();
    robot->observation=observation(s.data,true);
    robot->stamp=0.0; // session-relative robot time; not absolute uptime
    StateMachine machine(RobotType::Lite3,robot,user,model,0);
    TerminalLines terminal;
    MotionPort port;
    bool armed=false, acquired=false, fault_exit=false, warned=false;
    double state_enter=robot->stamp;
    uint32_t previous=s.data.tick;
    auto last_fresh=Clock::now();
    std::cout<<"Terminal commands: arm, stand, walk, lie, damp, quit. No automatic motion.\n";
    try {
    while (!motion_interrupt) {
        port.CheckDeadline();
        std::vector<std::string> lines;
        if (!terminal.Poll(lines)) {
            if (acquired) throw std::runtime_error("Terminal input lost during control");
            break;
        }
        // Do not queue future transitions or accept pasted command sequences.
        if (lines.size()>1) throw std::runtime_error("One terminal command at a time");
        if (!lines.empty()) {
            const auto& line=lines.front();
            const auto state=machine.CurrentState();
            if (line=="quit") {
                if (!acquired) break;
                if (state==kIdle) throw std::runtime_error("Unexpected acquired Idle");
                user->Set(RobotMotionState::JointDamping);
            } else if (line=="arm" && !armed && state==kIdle) {
                s=latest->get();
                CheckThermal(s, true);
                CheckMotionSample(s,observation(s.data,true),cfg);
                robot->observation=observation(s.data,true);
                robot->stamp=0.0; // fresh local idle epoch
                previous=s.data.tick;
                last_fresh=Clock::now();
                machine.BeginMotionSession();
                state_enter=robot->stamp;
                armed=true;
                std::cout<<"Local arm only; vendor still owns control.\n";
            } else if (armed && !acquired && line=="stand" && state==kIdle)
                user->Set(RobotMotionState::StandingUp);
            else if (acquired && line=="walk" && state==kStandUp &&
                     robot->stamp-state_enter>=2.0*ControlParameters(RobotType::Lite3).stand_duration_ &&
                     Lite3NearHeightPose(robot->observation.joint_pos,
                                         ControlParameters(RobotType::Lite3).stand_height_,
                                         ControlParameters(RobotType::Lite3), 0.20f))
                user->Set(RobotMotionState::RLControlMode);
            else if (acquired && line=="walk" && state==kStandUp)
                std::cerr<<"Walk rejected until stand posture is within 0.20 rad\n";
            else if (acquired && line=="lie" && (state==kStandUp || state==kRLControl))
                user->Set(RobotMotionState::LieDown);
            else if (acquired && line=="damp" && state!=kIdle)
                user->Set(RobotMotionState::JointDamping);
            else std::cerr<<"Command rejected in current state\n";
        }
        // Request the existing guarded damping exit before the hard host
        // deadline. No additional walking may be requested in this window.
        // This is a planned end, not a fault or proof of motor stop.
        if (acquired && port.EndingSoon()) {
            if (!warned) {
                warned=true;
                std::cerr<<"TRIAL END SOON: requesting guarded damping exit.\n";
            }
            const auto state=machine.CurrentState();
            if (state==kStandUp || state==kRLControl)
                user->Set(RobotMotionState::JointDamping);
        }
        if (!armed) {std::this_thread::sleep_for(std::chrono::milliseconds(1)); continue;}
        s=latest->get();
        auto now=Clock::now();
        const double host_gap=ms(now-last_fresh), sample_age=ms(now-s.received);
        if (dreamer_timing::TickSmallRegression(s.data.tick, previous)) {
            std::cout<<"Tick resync previous="<<previous
                     <<" current="<<s.data.tick<<"\n";
            previous=s.data.tick;
            last_fresh=now;
            continue;
        }
        const uint32_t dt=dreamer_timing::TickDelta(s.data.tick,previous);
        if(dreamer_timing::ActiveTimingFault(host_gap,sample_age,dt)) {
            const std::string detail="previous_tick="+std::to_string(previous)+
                " current_tick="+std::to_string(s.data.tick)+" delta_tick="+std::to_string(dt)+
                " host_gap_ms="+std::to_string(host_gap)+" sample_age_ms="+std::to_string(sample_age)+
                " acquired="+std::to_string(acquired);
            // Before we own control, drop readiness and any pending StandUp
            // request. The operator must explicitly arm again on fresh data.
            // After acquisition, only a 1-10 count backward tick is resynced;
            // larger gaps, resets, and stale samples remain hard faults.
            if (!acquired && machine.CurrentState()==kIdle) {
                armed=false;
                user->Set(RobotMotionState::WaitingForStand);
                std::cerr<<"Idle timing fault; disarmed without SDK acquisition: "<<detail<<"\n";
                continue;
            }
            throw std::runtime_error((dreamer_timing::TickGapOrReset(dt) ? "Motion timestamp gap or reset: " :
                "Motion telemetry timeout: ")+detail);
        }
        if(dt==0) {std::this_thread::sleep_for(std::chrono::microseconds(200)); continue;}
        previous=s.data.tick; last_fresh=now;
        robot->observation=observation(s.data,true);
        // Advance by verified robot tick increments. This handles natural
        // uint32 wrap and keeps the state machine's float time near zero.
        robot->stamp+=static_cast<double>(dt)*0.001;
        CheckMotionSample(s,robot->observation,cfg);
        const auto before=machine.CurrentState();
        const int requested=user->GetUserCommand().target_mode;
        const auto after=machine.StepMotionFrame();
        if (after==kJointDamping && before!=kJointDamping &&
            requested!=int(RobotMotionState::JointDamping)) {
            // Keep the existing, guarded damping path, but do not
            // consider an automatic protection exit a normal handback.
            fault_exit=true;
            std::cerr<<"Automatic protection transition; fault latched\n";
        }
        if (after!=before) {
            state_enter=robot->stamp;
            // The previous state's matrix is never transmitted on transition.
            // Leaving RL clears its matrix and timing; next frame sets a fresh command.
            user->Set(after==kStandUp?RobotMotionState::StandingUp:
                      after==kRLControl?RobotMotionState::RLControlMode:
                      after==kLieDown?RobotMotionState::LieDown:
                      after==kJointDamping?RobotMotionState::JointDamping:RobotMotionState::WaitingForStand);
            if(after==kIdle && acquired) {
                if (fault_exit || (before!=kLieDown && before!=kJointDamping))
                    throw std::runtime_error("Fault/unexpected Idle; no automatic handback");
                port.CompleteNormalHandback(s,robot->observation,cfg);
                std::cout<<"Normal handback request returned; firmware ownership and motor stop unconfirmed.\n";
                return 0;
            }
            if(before==kIdle && after==kStandUp && !acquired) {
                // Idle/stand eligibility is checked while not holding control.
                // Acquisition must not wait indefinitely for a further terminal command.
                if(motion_interrupt) break;
                port.Acquire(cfg);
                acquired=true;
                const auto handoff=Clock::now();
                s=PostAcquisitionSample(latest,port,handoff);
                robot->observation=observation(s.data,true);
                CheckMotionSample(s,robot->observation,cfg);
                robot->stamp=0.0; // restart trajectory at the verified new epoch
                previous=s.data.tick;
                last_fresh=Clock::now();
                machine.RestartStandupAfterAcquisition();
                state_enter=robot->stamp;
            }
            continue;
        }
        if(after==kIdle || !acquired) continue; // no idle zero or pre-acquisition transmission
        if(motion_interrupt) break;
        auto cmd=EncodeMotionCommand(robot->joint_cmd_,robot->observation,cfg);
        if(ms(Clock::now()-s.received)>=20.0)
            throw std::runtime_error("Command observation expired during inference");
        port.Send(cmd);
    }
    if (acquired)
        throw std::runtime_error("Interrupted before normal handback; host commands ended, motor state unknown");
    std::cout<<"Motion loop ended before SDK acquisition.\n";
    return 0;
    } catch (...) {
        if (acquired) {
            std::cerr<<"Attempting guarded damping after fault; independent stop still required.\n";
            TryFaultDamping(port, latest, cfg);
        }
        throw;
    }
}

void TryFaultDamping(MotionPort& port, const std::shared_ptr<Latest>& latest,
                     const ReviewedMotionConfig& cfg) {
    const auto deadline=Clock::now()+std::chrono::milliseconds(400);
    MatXf damp=MatXf::Zero(12,5);
    damp.col(2).setConstant(2.5f);
    while (Clock::now()<deadline) {
        try {
            port.CheckDeadline();
            const auto sample=latest->get();
            const auto ro=observation(sample.data,true);
            CheckMotionSample(sample,ro,cfg);
            auto cmd=EncodeMotionCommand(damp,ro,cfg);
            port.SendFaultDamping(cmd);
        } catch (...) {
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
}
