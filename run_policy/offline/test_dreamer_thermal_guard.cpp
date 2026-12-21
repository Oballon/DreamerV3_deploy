// Host-only thermal classification regression. No SDK or robot dependency.
#include "dreamer_thermal_guard.hpp"

#include <array>
#include <chrono>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <string>
#include <unistd.h>

namespace {
void require(bool ok, const char* message) {
    if (!ok) {
        std::cerr << message << '\n';
        std::exit(1);
    }
}
}  // namespace

int main() {
    using namespace dreamer_thermal;
    float zeros[12] = {};
    auto unavailable = ClassifyMotorTemps(zeros, 12, "sdk");
    require(unavailable.status == Status::Unavailable,
            "all-zero SDK temperatures were not treated as unavailable");

    float cool[12];
    for (float& value : cool) value = 28.5f;
    auto ok = ClassifyMotorTemps(cool, 12, "sdk");
    require(ok.status == Status::Ok, "cool motor temperatures rejected");

    cool[3] = 76.f;
    auto warn = ClassifyMotorTemps(cool, 12, "sdk");
    require(warn.status == Status::Warn, "warn threshold missed");

    cool[3] = 90.f;
    auto trip = ClassifyMotorTemps(cool, 12, "sdk");
    require(trip.status == Status::Trip, "trip threshold missed");

    cool[3] = 28.5f;
    cool[0] = 0.f;
    auto partial = ClassifyMotorTemps(cool, 12, "sdk");
    require(partial.status == Status::Invalid, "partial temperature set accepted");

    std::array<float, 12> parsed{};
    const std::string line =
        "[2026-12-21 20:35:55.498.350] [INFO  ] [Controller] [Joints] FL: +28.504, "
        "+26.772, +23.307 ,FR: +28.504, +26.772, +25.039, HL: 26.772, +25.039, "
        "+23.307, HR: +26.772, +25.039, +23.307 Max FL-HipX = +28.504 Min FL-Knee "
        "= +23.307 ";
    require(ParseVendorJointLine(line, parsed), "vendor joint line parse failed");
    require(parsed[0] > 28.f && parsed[2] > 23.f, "vendor joint values mismatched");
    auto vendor = ClassifyMotorTemps(parsed.data(), 12, "vendor_log");
    require(vendor.status == Status::Ok, "live vendor-like temperatures rejected");

    Report sdk = unavailable;
    Report host_ok;
    host_ok.status = Status::Ok;
    require(!ReadyToArm(sdk, host_ok), "arm allowed without motor temperatures");
    require(ReadyToArm(vendor, host_ok), "arm blocked with cool vendor temperatures");
    host_ok.status = Status::Warn;
    require(!ReadyToArm(vendor, host_ok), "arm allowed with hot host");
    require(BlocksMotion(trip, host_ok), "overtemp did not block motion");

    const std::string path = "/tmp/dreamer_thermal_tail.log";
    {
        std::ofstream out(path);
        require(static_cast<bool>(out), "cannot write thermal tail fixture");
        for (int i = 0; i < 4000; ++i)
            out << "[2026-12-21 20:00:00.000.000] [INFO  ] filler line " << i << '\n';
        out << line << '\n';
    }
    const auto t0 = std::chrono::steady_clock::now();
    const std::string last = LastVendorJointsLine(path);
    const double read_ms = std::chrono::duration<double, std::milli>(
                               std::chrono::steady_clock::now() - t0)
                               .count();
    require(last.find("[Joints]") != std::string::npos, "tail scan missed last joints line");
    std::array<float, 12> tail_parsed{};
    require(ParseVendorJointLine(last, tail_parsed), "tail joints parse failed");
    require(read_ms < 20.0, "vendor tail scan exceeded 20 ms");
    unlink(path.c_str());

    std::cout << "PASS: thermal guard cases; no robot control\n";
}
