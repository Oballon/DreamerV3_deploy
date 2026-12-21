#pragma once

// Host thermal checks. No SDK objects or motor commands.
// SDK joint temperatures of 0 C are treated as unavailable, not as cool motors.
// Firmware changelog documents 120 C drive overtemp protection; host trips earlier
// when a plausible reading is present. Vendor logs are auxiliary evidence only.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <dirent.h>
#include <fstream>
#include <sstream>
#include <string>
#include <sys/stat.h>
#include <vector>

namespace dreamer_thermal {

inline constexpr float kUnavailableAbsC = 0.5f;
inline constexpr float kMinPlausibleC = 1.0f;
inline constexpr float kMaxPlausibleC = 150.0f;
inline constexpr float kMotorWarnC = 75.0f;
inline constexpr float kMotorTripC = 90.0f;
inline constexpr float kHostInhibitC = 55.0f;
inline constexpr float kHostTripC = 70.0f;
inline constexpr double kVendorLogMaxAgeS = 8.0;

enum class Status { Unavailable, Ok, Warn, Trip, Invalid };

struct Report {
    Status status = Status::Unavailable;
    const char* source = "none";
    float max_c = 0.f;
    float min_c = 0.f;
    int valid_count = 0;
    std::string detail;
};

inline bool FiniteTemp(float value) { return std::isfinite(value); }

inline bool PlausibleMotorTemp(float value) {
    return FiniteTemp(value) && value >= kMinPlausibleC && value <= kMaxPlausibleC;
}

inline Report ClassifyMotorTemps(const float* temps, int count, const char* source) {
    Report report;
    report.source = source;
    if (!temps || count <= 0) {
        report.status = Status::Invalid;
        report.detail = "missing temperature buffer";
        return report;
    }
    float min_c = 0.f, max_c = 0.f;
    int valid = 0, unavailable = 0, invalid = 0;
    for (int i = 0; i < count; ++i) {
        const float value = temps[i];
        if (!FiniteTemp(value) || value < -20.f || value > kMaxPlausibleC) {
            ++invalid;
            continue;
        }
        if (std::fabs(value) <= kUnavailableAbsC) {
            ++unavailable;
            continue;
        }
        if (!PlausibleMotorTemp(value)) {
            ++invalid;
            continue;
        }
        if (valid == 0) min_c = max_c = value;
        min_c = std::min(min_c, value);
        max_c = std::max(max_c, value);
        ++valid;
    }
    report.valid_count = valid;
    report.min_c = min_c;
    report.max_c = max_c;
    if (invalid > 0) {
        report.status = Status::Invalid;
        report.detail = "nonfinite or implausible motor temperature";
        return report;
    }
    if (valid == 0 && unavailable == count) {
        report.status = Status::Unavailable;
        report.detail = "all motor temperatures read as 0 C; treating as unavailable";
        return report;
    }
    if (valid != count) {
        report.status = Status::Invalid;
        report.detail = "partial motor temperature set";
        return report;
    }
    if (max_c >= kMotorTripC) {
        report.status = Status::Trip;
        report.detail = "motor temperature at or above host trip";
        return report;
    }
    if (max_c >= kMotorWarnC) {
        report.status = Status::Warn;
        report.detail = "motor temperature at or above host warn";
        return report;
    }
    report.status = Status::Ok;
    report.detail = "plausible motor temperatures below host warn";
    return report;
}

inline bool ParseVendorJointLine(const std::string& line, std::array<float, 12>& temps) {
    const auto pos = line.find("[Joints]");
    if (pos == std::string::npos) return false;
    float values[12] = {};
    const int n = std::sscanf(
        line.c_str() + pos,
        "[Joints] FL: %f, %f, %f ,FR: %f, %f, %f, HL: %f, %f, %f, HR: %f, %f, %f",
        &values[0], &values[1], &values[2], &values[3], &values[4], &values[5],
        &values[6], &values[7], &values[8], &values[9], &values[10], &values[11]);
    if (n != 12) return false;
    for (int i = 0; i < 12; ++i) temps[i] = values[i];
    return true;
}

inline bool ParseVendorLogTime(const std::string& line, std::tm& out) {
    int year = 0, month = 0, day = 0, hour = 0, minute = 0, second = 0;
    if (std::sscanf(line.c_str(), "[%d-%d-%d %d:%d:%d", &year, &month, &day, &hour,
                    &minute, &second) != 6)
        return false;
    out = {};
    out.tm_year = year - 1900;
    out.tm_mon = month - 1;
    out.tm_mday = day;
    out.tm_hour = hour;
    out.tm_min = minute;
    out.tm_sec = second;
    out.tm_isdst = -1;
    return true;
}

inline std::string LatestVendorLogPath(
    const std::string& root = "/home/ysc/jy_exe/log") {
    DIR* dir = opendir(root.c_str());
    if (!dir) return {};
    std::string best;
    time_t best_mtime = 0;
    while (dirent* entry = readdir(dir)) {
        const std::string name = entry->d_name;
        if (name == "." || name == "..") continue;
        const std::string path = root + "/" + name;
        struct stat st {};
        if (stat(path.c_str(), &st) != 0) continue;
        if (S_ISDIR(st.st_mode)) {
            DIR* sub = opendir(path.c_str());
            if (!sub) continue;
            while (dirent* child = readdir(sub)) {
                const std::string child_name = child->d_name;
                if (child_name.find("deeprcs.") != 0) continue;
                const std::string child_path = path + "/" + child_name;
                struct stat child_st {};
                if (stat(child_path.c_str(), &child_st) == 0 &&
                    child_st.st_mtime >= best_mtime) {
                    best_mtime = child_st.st_mtime;
                    best = child_path;
                }
            }
            closedir(sub);
        } else if (name.find("deeprcs.") == 0 && st.st_mtime >= best_mtime) {
            best_mtime = st.st_mtime;
            best = path;
        }
    }
    closedir(dir);
    return best;
}

inline constexpr std::size_t kVendorLogTailBytes = 128 * 1024;

inline std::string LastVendorJointsLine(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return {};
    in.seekg(0, std::ios::end);
    const std::streamoff end = in.tellg();
    if (end <= 0) return {};
    const std::size_t size = static_cast<std::size_t>(end);
    const std::size_t take =
        size < kVendorLogTailBytes ? size : kVendorLogTailBytes;
    in.seekg(static_cast<std::streamoff>(size - take), std::ios::beg);
    std::string buf(take, '\0');
    in.read(&buf[0], static_cast<std::streamsize>(take));
    buf.resize(static_cast<std::size_t>(in.gcount()));
    std::string last;
    std::size_t start = 0;
    // A mid-file tail can begin inside a line; skip that partial first line.
    if (take < size) {
        const auto nl = buf.find('\n');
        start = nl == std::string::npos ? buf.size() : nl + 1;
    }
    while (start < buf.size()) {
        const auto nl = buf.find('\n', start);
        const std::string line =
            buf.substr(start, nl == std::string::npos ? std::string::npos : nl - start);
        if (line.find("[Joints]") != std::string::npos) last = line;
        if (nl == std::string::npos) break;
        start = nl + 1;
    }
    return last;
}

inline Report ReadVendorMotorTemps(double max_age_s = kVendorLogMaxAgeS) {
    Report report;
    report.source = "vendor_log";
    const std::string path = LatestVendorLogPath();
    if (path.empty()) {
        report.status = Status::Unavailable;
        report.detail = "vendor joint-temperature log not found";
        return report;
    }
    const std::string last = LastVendorJointsLine(path);
    if (last.empty()) {
        std::ifstream in(path);
        if (!in) {
            report.status = Status::Unavailable;
            report.detail = "cannot open vendor joint-temperature log";
            return report;
        }
    }
    std::array<float, 12> temps{};
    std::tm stamp {};
    if (last.empty() || !ParseVendorJointLine(last, temps) ||
        !ParseVendorLogTime(last, stamp)) {
        report.status = Status::Unavailable;
        report.detail = "vendor joint-temperature line missing or unreadable";
        return report;
    }
    const std::time_t logged = std::mktime(&stamp);
    const std::time_t now = std::time(nullptr);
    if (logged <= 0 || now < logged ||
        difftime(now, logged) > max_age_s) {
        report.status = Status::Unavailable;
        report.detail = "vendor joint-temperature log is stale";
        return report;
    }
    report = ClassifyMotorTemps(temps.data(), 12, "vendor_log");
    if (report.status == Status::Ok || report.status == Status::Warn ||
        report.status == Status::Trip)
        report.detail += "; log=" + path;
    return report;
}

inline Report ReadHostTempC() {
    Report report;
    report.source = "host_soc";
    std::ifstream in("/sys/class/thermal/thermal_zone0/temp");
    long milli = 0;
    if (!in || !(in >> milli)) {
        report.status = Status::Unavailable;
        report.detail = "host thermal zone unavailable";
        return report;
    }
    const float temp_c = static_cast<float>(milli) / 1000.f;
    report.max_c = report.min_c = temp_c;
    report.valid_count = 1;
    if (!FiniteTemp(temp_c) || temp_c < 0.f || temp_c > 125.f) {
        report.status = Status::Invalid;
        report.detail = "host temperature implausible";
        return report;
    }
    if (temp_c >= kHostTripC) {
        report.status = Status::Trip;
        report.detail = "host temperature at or above host trip";
        return report;
    }
    if (temp_c >= kHostInhibitC) {
        report.status = Status::Warn;
        report.detail = "host temperature at or above vendor wait threshold";
        return report;
    }
    report.status = Status::Ok;
    report.detail = "host temperature below vendor wait threshold";
    return report;
}

inline const char* StatusName(Status status) {
    switch (status) {
        case Status::Unavailable: return "unavailable";
        case Status::Ok: return "ok";
        case Status::Warn: return "warn";
        case Status::Trip: return "trip";
        case Status::Invalid: return "invalid";
    }
    return "invalid";
}

inline std::string FormatReport(const Report& report) {
    std::ostringstream out;
    out << report.source << " status=" << StatusName(report.status)
        << " max_c=" << report.max_c << " min_c=" << report.min_c
        << " valid=" << report.valid_count << " " << report.detail;
    return out.str();
}

inline Report CombineMotorReports(const Report& sdk, const Report& vendor) {
    if (sdk.status == Status::Trip || vendor.status == Status::Trip)
        return sdk.status == Status::Trip ? sdk : vendor;
    if (sdk.status == Status::Invalid) return sdk;
    if (sdk.status == Status::Ok || sdk.status == Status::Warn) return sdk;
    if (vendor.status == Status::Ok || vendor.status == Status::Warn ||
        vendor.status == Status::Invalid)
        return vendor;
    Report none;
    none.status = Status::Unavailable;
    none.source = "none";
    none.detail = "SDK and vendor motor temperatures unavailable";
    return none;
}

inline bool BlocksMotion(const Report& motors, const Report& host) {
    return motors.status == Status::Trip || motors.status == Status::Invalid ||
           host.status == Status::Trip || host.status == Status::Invalid ||
           host.status == Status::Warn;
}

inline bool ReadyToArm(const Report& motors, const Report& host) {
    return (motors.status == Status::Ok || motors.status == Status::Warn) &&
           host.status == Status::Ok;
}

}  // namespace dreamer_thermal
