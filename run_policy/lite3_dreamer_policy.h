#pragma once
#if !defined(DREAMER_SIM_ONLY) && !defined(DREAMER_OFFLINE_ONLY)
#error "This runner is for isolated simulation or offline verification only."
#endif
#include "policy_runner_base.hpp"
#include <array>
#include <memory>
#include <string>

class Lite3DreamerPolicy final : public PolicyRunnerBase {
public:
    explicit Lite3DreamerPolicy(const std::string& model, unsigned seed);
    ~Lite3DreamerPolicy() override;
    void OnEnter() override;
    void DisplayPolicyInfo() override;
    RobotAction GetRobotAction(const RobotBasicState& ro) override;
    bool CarryIsReset() const;
    const std::array<float, 12>& ClippedAction() const;
    const std::array<float, 12>& RawAction() const;
#ifdef DREAMER_OFFLINE_ONLY
    RobotAction GetVerifiedAction(const RobotBasicState& ro,
        const std::array<float,128>& gumbel, const std::array<float,12>& normal);
    const std::array<float,512>& DeterState() const;
    const std::array<float,128>& StochState() const;
#endif
private:
    RobotAction ComputeAction(const RobotBasicState& ro, bool supplied_noise);
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
