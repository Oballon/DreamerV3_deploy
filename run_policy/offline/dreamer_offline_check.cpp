// Native inference only. No simulation, SDK, sockets or real robot access.
#ifndef DREAMER_OFFLINE_ONLY
#error "Offline verification target only"
#endif
#include "lite3_dreamer_policy.h"
#include <algorithm>
#include <chrono>
#include <fstream>
#include <iomanip>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <vector>

namespace {
template<typename T> void read_values(std::istream& in, T& a) {
    for (auto& x : a)
        if (!(in >> x) || !std::isfinite(x)) throw std::runtime_error("Invalid fixture value");
}
template<typename T> void write_values(const T& a) {
    for (auto x : a) std::cout << ' ' << x;
}
void read_eigen(std::istream& in, VecXf& a) {
    for (int i=0;i<a.size();++i)
        if (!(in >> a(i)) || !std::isfinite(a(i))) throw std::runtime_error("Invalid joint data");
}
double percentile(const std::vector<double>& sorted, double p) {
    double pos = p*(sorted.size()-1), t = pos-std::floor(pos);
    size_t i = size_t(pos);
    return sorted[i]*(1-t)+sorted[std::min(i+1,sorted.size()-1)]*t;
}
}
int main(int argc, char** argv) {
    if (argc<3 || argc>4 || (argc==4 && std::string(argv[3])!="--random")) {
        std::cerr << "usage: dreamer_offline_check MODEL FIXTURE [--random]\n"; return 2;
    }
    try {
        bool random = argc==4;
        std::ifstream fixture(argv[2]);
        if (!fixture) throw std::runtime_error("Cannot open fixture");
        Lite3DreamerPolicy policy(argv[1],0);
        std::string line;
        size_t frame=0, resets=0;
        std::vector<double> timings;
        std::cout << std::setprecision(std::numeric_limits<float>::max_digits10);
        while (std::getline(fixture,line)) {
            if(line.empty()) throw std::runtime_error("Empty fixture row");
            std::istringstream in(line);
            int reset;
            if (!(in>>reset) || (reset!=0 && reset!=1) || (frame==0 && reset!=1))
                throw std::runtime_error("Invalid reset flag");
            RobotBasicState ro{};
            ro.joint_pos.resize(12); ro.joint_vel.resize(12);
            std::array<float,3> omega;
            std::array<float,9> rotation;
            std::array<float,128> gumbel;
            std::array<float,12> normal;
            read_values(in,omega); read_values(in,rotation);
            for(int i=0;i<3;++i) {
                ro.base_omega(i)=omega[i];
                for(int j=0;j<3;++j) ro.base_rot_mat(i,j)=rotation[i*3+j];
            }
            read_eigen(in,ro.joint_pos); read_eigen(in,ro.joint_vel);
            read_values(in,gumbel); read_values(in,normal);
            std::string extra;
            if(in>>extra) throw std::runtime_error("Unexpected fixture fields");
            if(reset) {
                policy.OnEnter();
                if(!policy.CarryIsReset()) throw std::runtime_error("Carry reset failed");
                ++resets;
            }
            auto start=std::chrono::steady_clock::now();
            auto action=random ? policy.GetRobotAction(ro) : policy.GetVerifiedAction(ro,gumbel,normal);
            double elapsed=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();
            timings.push_back(elapsed);
            if(!action.goal_joint_pos.allFinite()) throw std::runtime_error("Nonfinite target");
            if (!random) {
                std::cout << frame << ' ' << reset << ' ' << elapsed;
                write_values(policy.DeterState()); write_values(policy.StochState());
                write_values(policy.RawAction()); write_values(policy.ClippedAction());
                for(int i=0;i<12;++i) std::cout << ' ' << action.goal_joint_pos(i);
                std::cout << '\n';
                if(!std::cout) throw std::runtime_error("Cannot write verification output");
            }
            ++frame;
        }
        if(fixture.bad() || frame<2 || resets<2) throw std::runtime_error("Incomplete fixture or missing reset");
        std::sort(timings.begin(),timings.end());
        std::cerr << "Mode: " << (random?"normal RNG benchmark":"fixed-input parity") << '\n'
                  << "Frames: " << frame << " Resets: " << resets << '\n'
                  << "Inference p50/p95/max (ms): " << percentile(timings,.5) << ' '
                  << percentile(timings,.95) << ' ' << timings.back() << '\n'
                  << "Inference >=20 ms: " << std::count_if(timings.begin(),timings.end(),[](double x){return x>=20;})
                  << '/' << frame << '\n'
                  << "OFFLINE ONLY. No robot control.\n";
    } catch(const std::exception& e) {
        std::cerr << "Offline inference error: " << e.what() << '\n'; return 1;
    }
    return 0;
}
