#include "lite3_dreamer_policy.h"
#include <onnxruntime_cxx_api.h>
#include <algorithm>
#include <cmath>
#include <random>
#include <stdexcept>
#include <vector>

namespace {
constexpr size_t D = 512, S = 32, C = 4, A = 12;
constexpr float q0[3] = {0.f, -.65f, 1.3f};
constexpr float scale[3] = {.125f, .25f, .25f};
const char* in_names[] = {"proprio", "deter", "stoch", "prevact",
                          "is_first", "gumbel", "normal"};
const char* out_names[] = {"next_deter", "next_stoch", "raw_action", "action"};
const std::vector<std::vector<int64_t>> in_shapes = {
    {1,45}, {1,D}, {1,S,C}, {1,A}, {1,1}, {1,S,C}, {1,A}};
const std::vector<std::vector<int64_t>> out_shapes = {
    {1,D}, {1,S,C}, {1,A}, {1,A}};
}

struct Lite3DreamerPolicy::Impl {
    Ort::Env env{ORT_LOGGING_LEVEL_WARNING, "DreamerSim"};
    Ort::SessionOptions options;
    Ort::Session session{nullptr};
    Ort::MemoryInfo memory = Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault);
    std::array<float, D> deter{};
    std::array<float, S*C> stoch{}, gumbel{};
    std::array<float, A> raw{}, clipped{}, normal{};
    std::array<float, 45> obs{};
    std::array<bool, 1> first{{true}};
    std::mt19937 rng;
    std::normal_distribution<float> gaussian{0.f, 1.f};
    explicit Impl(const std::string& model, unsigned seed): rng(seed) {
        options.SetIntraOpNumThreads(1);
        options.SetInterOpNumThreads(1);
        options.SetGraphOptimizationLevel(GraphOptimizationLevel::ORT_ENABLE_ALL);
        session = Ort::Session(env, model.c_str(), options);
        if (session.GetInputCount()!=7 || session.GetOutputCount()!=4)
            throw std::runtime_error("Expected DreamerV3 7-input/4-output model");
        Ort::AllocatorWithDefaultOptions allocator;
        for (size_t i=0; i<7; ++i) {
            auto name = session.GetInputNameAllocated(i, allocator);
            auto type = session.GetInputTypeInfo(i);
            auto tensor = type.GetTensorTypeAndShapeInfo();
            auto dtype = i==4 ? ONNX_TENSOR_ELEMENT_DATA_TYPE_BOOL : ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT;
            if (std::string(name.get()) != in_names[i] ||
                tensor.GetShape()!=in_shapes[i] || tensor.GetElementType()!=dtype)
                throw std::runtime_error("Unexpected model input at index "+std::to_string(i));
        }
        for (size_t i=0; i<4; ++i) {
            auto name = session.GetOutputNameAllocated(i, allocator);
            auto type = session.GetOutputTypeInfo(i);
            auto tensor = type.GetTensorTypeAndShapeInfo();
            if (std::string(name.get()) != out_names[i] ||
                tensor.GetShape()!=out_shapes[i] ||
                tensor.GetElementType()!=ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT)
                throw std::runtime_error("Unexpected model output at index "+std::to_string(i));
        }
    }
    void reset() {
        deter.fill(0); stoch.fill(0); raw.fill(0); clipped.fill(0);
        first[0] = true;
        gaussian.reset();
    }
    template<class T, size_t N>
    Ort::Value tensor(std::array<T,N>& x, size_t i) {
        const auto& shape = in_shapes[i];
        return Ort::Value::CreateTensor<T>(memory,x.data(),x.size(),shape.data(),shape.size());
    }
    void step(bool supplied_noise) {
        if (!supplied_noise) {
            for (auto &x:gumbel) {
                const double u = (double(rng()) + .5) / 4294967296.0;
                x = float(-std::log(-std::log(u)));
            }
            for (auto &x:normal) x = gaussian(rng);
        }
        std::vector<Ort::Value> inputs;
        inputs.reserve(7);
        inputs.emplace_back(tensor(obs,0));
        inputs.emplace_back(tensor(deter,1));
        inputs.emplace_back(tensor(stoch,2));
        inputs.emplace_back(tensor(raw,3));
        inputs.emplace_back(tensor(first,4));
        inputs.emplace_back(tensor(gumbel,5));
        inputs.emplace_back(tensor(normal,6));
        auto out = session.Run(Ort::RunOptions{nullptr}, in_names, inputs.data(),
                               inputs.size(), out_names, 4);
        auto copy = [&](size_t i, auto& a) {
            auto info = out[i].GetTensorTypeAndShapeInfo();
            if (info.GetShape()!=out_shapes[i] || info.GetElementCount()!=a.size())
                throw std::runtime_error("Unexpected inference output shape");
            const float* p = out[i].GetTensorData<float>();
            for(size_t k=0;k<a.size();++k) {
                if(!std::isfinite(p[k])) throw std::runtime_error("Nonfinite output");
                a[k]=p[k];
            }
        };
        copy(0,deter); copy(1,stoch); copy(2,raw); copy(3,clipped);
        for(size_t i=0;i<A;++i)
            if(std::abs(clipped[i]-std::clamp(raw[i],-1.f,1.f))>1e-6f)
                throw std::runtime_error("Invalid action clipping");
        for(size_t i=0;i<S;++i) {
            int count=0;
            for(size_t j=0;j<C;++j) {
                float v=stoch[i*C+j];
                if(v!=0.f && v!=1.f) throw std::runtime_error("Invalid categorical state");
                count+=(v==1.f);
            }
            if(count!=1) throw std::runtime_error("Invalid one-hot state");
        }
        first[0]=false;
    }
};

Lite3DreamerPolicy::Lite3DreamerPolicy(const std::string& model,unsigned seed)
    :PolicyRunnerBase("dreamer_sim"),impl_(std::make_unique<Impl>(model,seed)) {
    decimation_=20;
    OnEnter();
}
Lite3DreamerPolicy::~Lite3DreamerPolicy()=default;
void Lite3DreamerPolicy::OnEnter() { impl_->reset(); run_cnt_=0; }
bool Lite3DreamerPolicy::CarryIsReset() const {
    const auto& p = *impl_;
    auto zero = [](const auto& a) { return std::all_of(a.begin(), a.end(), [](float v){ return v == 0.f; }); };
    return p.first[0] && run_cnt_ == 0 && zero(p.deter) && zero(p.stoch) && zero(p.raw) && zero(p.clipped);
}
void Lite3DreamerPolicy::DisplayPolicyInfo() {
    std::cerr<<"[Dreamer] simulation-only: fixed 0.5 m/s, 20 ms, 45 -> 12\n";
}
const std::array<float,12>& Lite3DreamerPolicy::ClippedAction() const { return impl_->clipped; }
const std::array<float,12>& Lite3DreamerPolicy::RawAction() const { return impl_->raw; }
RobotAction Lite3DreamerPolicy::GetRobotAction(const RobotBasicState& ro) {
    return ComputeAction(ro, false);
}
#ifdef DREAMER_OFFLINE_ONLY
RobotAction Lite3DreamerPolicy::GetVerifiedAction(const RobotBasicState& ro,
    const std::array<float,128>& gumbel, const std::array<float,12>& normal) {
    auto finite = [](const auto& a) {
        return std::all_of(a.begin(), a.end(), [](float v){ return std::isfinite(v); });
    };
    if (!finite(gumbel) || !finite(normal)) throw std::runtime_error("Invalid verification noise");
    impl_->gumbel = gumbel;
    impl_->normal = normal;
    return ComputeAction(ro, true);
}
const std::array<float,512>& Lite3DreamerPolicy::DeterState() const { return impl_->deter; }
const std::array<float,128>& Lite3DreamerPolicy::StochState() const { return impl_->stoch; }
#endif
RobotAction Lite3DreamerPolicy::ComputeAction(const RobotBasicState& ro, bool supplied_noise) {
    if(ro.joint_pos.size()!=12 || ro.joint_vel.size()!=12 ||
       !ro.base_omega.allFinite() || !ro.base_rot_mat.allFinite() ||
       !ro.joint_pos.allFinite() || !ro.joint_vel.allFinite())
        throw std::runtime_error("Invalid simulation robot observation");
    auto& p=*impl_;
    Vec3f gravity=ro.base_rot_mat.transpose()*Vec3f(0,0,-1);
    for(int i=0;i<3;++i) {p.obs[i]=.25f*ro.base_omega(i); p.obs[3+i]=gravity(i);}
    p.obs[6]=.5f; p.obs[7]=p.obs[8]=0.f;
    // FL, FR, HL, HR; HipX, HipY, Knee. Identity order verified by Python.
    for(int i=0;i<12;++i) {
        p.obs[9+i]=ro.joint_pos(i)-q0[i%3];
        p.obs[21+i]=.05f*ro.joint_vel(i);
        p.obs[33+i]=p.clipped[i];
    }
    p.step(supplied_noise);
    RobotAction result;
    result.goal_joint_pos.resize(12);
    for(int i=0;i<12;++i) result.goal_joint_pos(i)=q0[i%3]+scale[i%3]*p.clipped[i];
    result.goal_joint_vel=VecXf::Zero(12);
    result.tau_ff=VecXf::Zero(12);
    result.kp=30.f*VecXf::Ones(12);
    result.kd=VecXf::Ones(12);
    ++run_cnt_;
    return result;
}
