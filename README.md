# DreamerV3 Lite3 部署

本仓库实现 Lite3 上 DreamerV3 行走策略的原生 C++/ONNX Runtime 推理与部署。模型固定前进速度 \(0.5\,\mathrm{m/s}\)，观测 45 维，动作 12 维关节目标，控制周期 \(20\,\mathrm{ms}\)。

现场命令见 `CMD.md`。编译、离线回归、配置检查或影子推理通过，都不等于实机放行。

## 目录与职责

```text
run_policy/                 策略推理与离线工程
  lite3_dreamer_policy.*    观测构造、RNN 状态、ONNX 推理、关节映射
  policy_runner_base.hpp    策略运行器基类
  offline/                  CMake 工程、验证工具、影子/部署入口、安全检查
state_machine/              待机、站立、RL 控制、阻尼、趴下
interface/                  机器人与用户命令接口
types/  utils/              公共类型与基础工具
policy/dreamerv3/           ONNX 模型、固定输入、ARM 参考输出、SHA256
third_party/                Eigen、ARM ONNX Runtime 1.22.0、Lite3 MotionSDK
scripts/deploy_preflight.sh 部署前离线预检
CMD.md                      机器人侧操作命令
```

`run_policy/offline/` 是构建与运行入口：

| 文件 | 作用 |
|---|---|
| `CMakeLists.txt` | 编 `dreamer_offline_check`；ARM 且打开影子选项后再编 `dreamer_shadow`、`dreamer_deploy` |
| `dreamer_offline_check.cpp` | 固定输入离线推理 |
| `dreamer_offline_fixture.py` | 校验哈希、跑离线二进制、对比参考输出 |
| `dreamer_shadow.cpp` | 只读遥测推理，写 CSV |
| `dreamer_deploy.cpp` | 配置/热检查、影子推理、限时控制 |
| `dreamer_motion.hpp` 等 | 限时控制循环，以及力矩、时序、热保护 |
| `test_*.cpp` / `test_*.py` | 独立单元测试 |

观测拼接与关节映射：

\[
o = \bigl[0.25\,\omega,\; g_{\mathrm{proj}},\; (0.5,0,0),\; q-q_0,\; 0.05\,\dot{q},\; a_{\mathrm{prev}}\bigr]
\]

\[
q_{\mathrm{des},i} = q_{0,i} + s_i a_i,\qquad
q_0=(0,-0.65,1.3),\qquad
s=(0.125,0.25,0.25)
\]

关节顺序为 FL/FR/HL/HR，每腿 HipX/HipY/Knee。

## 验证

仓库根目录执行。离线检查不连接机器人。

```bash
mkdir -p build-offline logs
(cd build-offline && cmake ../run_policy/offline -DDREAMER_ENABLE_SHADOW=OFF)
cmake --build build-offline --target dreamer_offline_check -- -j2
python3 run_policy/offline/dreamer_offline_fixture.py verify \
  --binary build-offline/dreamer_offline_check \
  --actual logs/offline_actual.txt
```

x86_64 需自行准备同版本 ONNX Runtime，并设置 `ONNX_RUNTIME_ROOT`。回归使用仓库已有夹具和 `offline_arm.txt`，实际输出路径必须是新文件。

部署前预检：

```bash
bash scripts/deploy_preflight.sh
```

非 ARM 机器用 `--unit-only`。预检不打开 Receiver/Sender，不请求运动。

## 依赖与边界

- 离线构建需要 C++17、CMake 3.10+。数值对比用 Python 标准库。
- 影子和部署目标只在原生 ARM 上构建，且必须使用已审查 SDK。CMake 校验的 SDK SHA256 为 `a5fe3affebb5841840f012da19ebbb21da70d5b0daf47747ee60deebca085c7e`。仓库随附 SDK 哈希不同，不能直接用于部署；通过 `SDK_ROOT` 指向审查过的本机安装，不要跳过哈希检查。
- 力矩上限为 24/24/36 Nm。超限 PD 指令会投影回包络。进入行走前要求接近站立姿态。
- 限时试验 15–60 秒。电机 90 °C 或主机 70 °C 拒绝继续运动；主机 55 °C 不允许 arm。SDK 温度全 0 °C 视为不可用。固件 120 °C 保护在 SDK 模式下仍未验证。
- 复现时记录 Git 提交、模型/夹具哈希、ONNX Runtime 版本、SDK 哈希和架构。
- 第三方 SDK 与模型资产公开分发前需确认授权。
