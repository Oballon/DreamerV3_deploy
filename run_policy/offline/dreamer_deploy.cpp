// Read-only inspection plus the timed Lite3 deployment path.
#ifndef DREAMER_DEPLOY
#error "Timed deployment target only"
#endif

#include "dreamer_command_limit.hpp"
#include "dreamer_fault_diagnostics.hpp"
#include "dreamer_motion_config.h"
#include "dreamer_runtime.hpp"
#include "dreamer_thermal_guard.hpp"
#include "dreamer_timing_guard.hpp"
#include "lite3_posture.hpp"
#include "sender.h"
#include "state_machine.hpp"

#include <cerrno>
#include <csignal>
#include <cstdlib>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <limits.h>
#include <memory>
#include <poll.h>
#include <stdexcept>
#include <string>
#include <thread>
#include <unistd.h>
#include <vector>

MotionStateFeedback StateBase::msfb_;

using dreamer_rt::Clock;
using dreamer_rt::Latest;
using dreamer_rt::PreparedPolicy;
using dreamer_rt::Sample;
using dreamer_rt::ShadowRobot;
using dreamer_rt::header;
using dreamer_rt::joint_names;
using dreamer_rt::ms;
using dreamer_rt::observation;
using dreamer_rt::rad;
using dreamer_rt::stats;
using dreamer_rt::write3;

namespace {
#include "dreamer_motion.hpp"
}

int main(int argc, char** argv) {
    int status = 1;
    try {
        if (argc == 2 && std::string(argv[1]) == "--help") {
            std::cout << "dreamer_deploy MODEL CSV FRAMES deg/s|rad/s\n"
                      << "dreamer_deploy --check-config (no SDK or motor commands)\n"
                      << "dreamer_deploy --check-thermal (read-only telemetry and logs)\n"
                      << "Official RLControl; read-only commands unchanged.\n"
                      << "dreamer_deploy --motion MODEL MAX_SECONDS (site-selected 15..60)\n"
                      << "Timed trial only; firmware thermal protection under SDK is unverified.\n";
            return 0;
        }
        if (argc == 2 && std::string(argv[1]) == "--check-config") {
            const auto cfg = ConfiguredLimits();
            CheckMotionLimits(cfg);
            std::cout << "PASS: numeric configuration only; no SDK or motor commands.\n";
            std::cout << "Torque ceilings (Nm): " << cfg.limits[0].max_tau << ' '
                      << cfg.limits[1].max_tau << ' ' << cfg.limits[2].max_tau << "\n";
            std::cout << "Thermal safety: host trip enabled when temperatures are plausible.\n"
                      << "SDK all-zero joint temperatures are treated as unavailable.\n"
                      << "Timed trial only, duration required; numeric check is not physical motion clearance.\n";
            return 0;
        }
        if (argc == 2 && std::string(argv[1]) == "--check-thermal") {
            auto latest = std::make_shared<Latest>();
            auto receiver = new Receiver();
            receiver->RegisterCallBack([receiver, latest](int code) {
                if (code == 0x0906) latest->accept(receiver->GetState());
            });
            const auto sample = latest->first();
            float sdk_temps[12];
            for (int i = 0; i < 12; ++i)
                sdk_temps[i] = sample.data.joint_data.joint_data[i].temperature;
            const auto sdk = dreamer_thermal::ClassifyMotorTemps(sdk_temps, 12, "sdk");
            const auto vendor = dreamer_thermal::ReadVendorMotorTemps();
            const auto motors = dreamer_thermal::CombineMotorReports(sdk, vendor);
            const auto host = dreamer_thermal::ReadHostTempC();
            std::cout << dreamer_thermal::FormatReport(sdk) << '\n'
                      << dreamer_thermal::FormatReport(vendor) << '\n'
                      << dreamer_thermal::FormatReport(motors) << '\n'
                      << dreamer_thermal::FormatReport(host) << '\n';
            if (!dreamer_thermal::ReadyToArm(motors, host) ||
                dreamer_thermal::BlocksMotion(motors, host)) {
                std::cout << "FAIL: thermal precheck; no SDK ownership or motor commands.\n";
                std::cout.flush();
                std::cerr.flush();
                std::_Exit(5);
            }
            std::cout << "PASS: thermal precheck only; no SDK ownership or motor commands.\n";
            std::cout.flush();
            std::cerr.flush();
            std::_Exit(0);
        }
        if (argc >= 2 && std::string(argv[1]) == "--motion") {
            if (argc != 4)
                throw std::runtime_error(
                    "Explicit site-approved MAX_SECONDS required; no unlimited mode");
            const std::string input = argv[3];
            if (input.empty() || input.size() > 2 ||
                input.find_first_not_of("0123456789") != std::string::npos)
                throw std::runtime_error("MAX_SECONDS must be an integer 15..60");
            const auto seconds = std::stoul(input);
            if (seconds < kMinTrialSeconds || seconds > kMaxTrialSeconds)
                throw std::runtime_error("MAX_SECONDS must be an integer 15..60");
            status = RunMotion(argv[2], static_cast<uint32_t>(seconds));
            std::cout.flush();
            std::cerr.flush();
            std::_Exit(status);
        }
        if (argc != 5) throw std::runtime_error("usage: MODEL CSV FRAMES deg/s|rad/s");
        const auto count = std::stoul(argv[3]);
        if (count < 2 || count > 3000) throw std::runtime_error("FRAMES must be 2..3000");
        std::string unit = argv[4];
        if (unit != "deg/s" && unit != "rad/s")
            throw std::runtime_error("Explicit gyro unit required");
        {
            std::ifstream old(argv[2]);
            if (old.good()) throw std::runtime_error("CSV exists");
        }
        PreparedPolicy policy(argv[1], 0);
        std::cout << "DEPLOY SHADOW ONLY: official RLControl, no physical state transition.\n";
        policy.OnEnter();
        if (!policy.CarryIsReset()) throw std::runtime_error("Carry reset failed");
        std::ofstream out(argv[2]);
        if (!out) throw std::runtime_error("Cannot create CSV");
        out << std::setprecision(9);
        header(out);
        auto latest = std::make_shared<Latest>();
        auto receiver = new Receiver();
        receiver->RegisterCallBack([receiver, latest](int code) {
            if (code == 0x0906) latest->accept(receiver->GetState());
        });
        auto first = latest->first();
        auto start = Clock::now();
        auto deadline = start;
        uint32_t previous = first.data.tick;
        std::vector<double> inference, age, cycle, scheduling;
        inference.reserve(count);
        age.reserve(count);
        cycle.reserve(count);
        scheduling.reserve(count);
        std::cout << "SHADOW ONLY; no motion commands. Gyro unit assumption: " << unit
                  << '\n';
        for (size_t i = 0; i < count; ++i) {
            std::this_thread::sleep_until(deadline);
            auto t = Clock::now();
            auto sample = latest->get();
            auto now = Clock::now();
            if (!sample.valid) throw std::runtime_error("Missing telemetry");
            double age_ms = ms(now - sample.received), late = ms(t - deadline);
            if (age_ms > 20.0 || late > 20.0)
                throw std::runtime_error("Stale telemetry or missed scheduling deadline");
            uint32_t dt = sample.data.tick - previous;
            if (i > 0 && (dt == 0 || dt > 40))
                throw std::runtime_error("Duplicate or gapped robot tick");
            previous = sample.data.tick;
            auto ro = observation(sample.data, unit == "deg/s");
            auto before = Clock::now();
            auto action =
                policy.GetRobotAction(ro, static_cast<double>(sample.data.tick) * 0.001);
            auto cost = ms(Clock::now() - before);
            if (!action.goal_joint_pos.allFinite())
                throw std::runtime_error("Invalid candidate target");
            auto& d = sample.data;
            out << i << ',' << d.tick << ',' << d.imu.timestamp << ',' << ms(t - start)
                << ',' << (i == 0 ? 0 : dt) << ',' << age_ms << ',' << late << ','
                << cost;
            write3(out, Vec3f(d.imu.angle_roll, d.imu.angle_pitch, d.imu.angle_yaw));
            write3(out, Vec3f(d.imu.angular_velocity_roll, d.imu.angular_velocity_pitch,
                              d.imu.angular_velocity_yaw));
            write3(out, ro.base_omega);
            write3(out, ro.base_acc);
            Vec3f gravity = ro.base_rot_mat.transpose() * Vec3f(0, 0, -1);
            write3(out, gravity);
            for (int j = 0; j < 12; ++j) out << ',' << ro.joint_pos(j);
            for (int j = 0; j < 12; ++j) out << ',' << ro.joint_vel(j);
            for (int j = 0; j < 12; ++j) out << ',' << ro.joint_tau(j);
            for (auto& j : d.joint_data.joint_data) out << ',' << j.temperature;
            for (float x : policy.RawAction()) out << ',' << x;
            for (float x : policy.ClippedAction()) out << ',' << x;
            for (int j = 0; j < 12; ++j) out << ',' << action.goal_joint_pos(j);
            out << '\n';
            if (!out) throw std::runtime_error("CSV write failed");
            auto elapsed = ms(Clock::now() - t);
            inference.push_back(cost);
            age.push_back(age_ms);
            cycle.push_back(elapsed);
            scheduling.push_back(late);
            if (i == 0) {
                std::cout << "Initial RPY (deg): " << (ro.base_rpy / rad).transpose()
                          << "\n"
                          << "Initial gyro (converted rad/s): " << ro.base_omega.transpose()
                          << "\n"
                          << "Initial q (rad): " << ro.joint_pos.transpose() << "\n"
                          << "Initial target (not sent): "
                          << action.goal_joint_pos.transpose() << '\n';
                float sdk_temps[12];
                for (int j = 0; j < 12; ++j)
                    sdk_temps[j] = d.joint_data.joint_data[j].temperature;
                std::cout << dreamer_thermal::FormatReport(
                                 dreamer_thermal::ClassifyMotorTemps(sdk_temps, 12, "sdk"))
                          << '\n'
                          << dreamer_thermal::FormatReport(
                                 dreamer_thermal::ReadVendorMotorTemps())
                          << '\n'
                          << dreamer_thermal::FormatReport(dreamer_thermal::ReadHostTempC())
                          << '\n';
            }
            deadline += std::chrono::milliseconds(20);
            if (Clock::now() >= deadline)
                throw std::runtime_error("20 ms shadow cycle missed; partial CSV retained");
        }
        policy.OnExit();
        out.close();
        if (!out) throw std::runtime_error("CSV close failed");
        std::cout << "Frames: " << inference.size() << "\n";
        stats("Inference", inference);
        stats("Telemetry age", age);
        stats("Shadow processing (excludes sleep)", cycle);
        stats("Wake lateness", scheduling);
        std::cout << "PASS: live shadow inference only; NOT unit/axis or motion clearance.\n";
        status = 0;
    } catch (const std::exception& e) {
        std::cerr << "Shadow stopped: " << e.what() << '\n';
    }
    std::cout.flush();
    std::cerr.flush();
    std::_Exit(status);
}
