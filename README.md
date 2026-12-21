# DreamerV3 deployment for Lite3

本仓库维护 Lite3 四足机器人 DreamerV3 策略的原生 C++/ONNX Runtime 推理、离线一致性验证、只读影子推理，以及实机控制集成代码。当前模型使用固定的速度指令，策略输入为 45 维，输出为 12 维关节目标动作；它不是任意速度指令的通用运动控制器。

## 目录

- `run_policy/lite3_dreamer_policy.*`：模型接口、观测构造、循环状态和动作映射。
- `run_policy/offline/`：独立 CMake 工程、固定输入验证、影子推理及部署集成。
- `state_machine/`、`interface/`、`types/`、`utils/`：状态机及公共控制接口。
- `policy/dreamerv3/`：ONNX 模型、合成输入、ARM 参考输出及模型/输入 SHA256 清单。
- `third_party/`：Eigen、ARM ONNX Runtime 1.22.0 和 Lite3 MotionSDK（见下文版本限制）。

## 1. 不接触机器人硬件的离线验证

要求：原生 Linux C++17 编译器、CMake 3.10+、Python 3.6+（仅生成新合成输入需要 NumPy）。
Lite3 运动主机常见为 CMake 3.10，下面使用该版本也支持的写法。

在仓库根目录编译默认的离线目标。无需 MotionSDK，不连接机器人。

```bash
mkdir -p build-offline
(cd build-offline && cmake ../run_policy/offline -DDREAMER_ENABLE_SHADOW=OFF)
cmake --build build-offline --target dreamer_offline_check -- -j2
```

仓库包含 aarch64/ARM ONNX Runtime 1.22.0，但不包含 x86_64 版本。
若在 x86_64 工作站上构建，请先按 ONNX Runtime 的分发方式准备相同版本的原生 x86_64 头文件和库，再以一个新的构建目录配置：

```bash
# 先设置为工作站上实际的原生 ONNX Runtime 根目录，包含 include/ 和 lib/
export ONNX_RUNTIME_ROOT=/path/to/onnxruntime-linux-x64-1.22.0
mkdir -p build-offline-x86
(cd build-offline-x86 && cmake ../run_policy/offline \
  -DDREAMER_ENABLE_SHADOW=OFF \
  -DONNX_RUNTIME_ROOT="$ONNX_RUNTIME_ROOT")
cmake --build build-offline-x86 --target dreamer_offline_check -- -j2
```

使用已有的固定输入与 ARM 参考数据（不要重新生成输入来替代已有回归基准）：

```bash
# ARM 构建目录示例；x86 改为对应的 build-offline-x86
mkdir -p logs
python3 run_policy/offline/dreamer_offline_fixture.py verify \
  --binary build-offline/dreamer_offline_check \
  --actual logs/offline_actual.txt
```

该命令依次验证模型和固定输入文件的 SHA256、运行离线推理、保留实际输出，
并与仓库中的 `offline_arm.txt` 比较循环状态、原始动作、限幅动作和关节目标。
实际输出路径必须是新文件，重复实验请使用不同文件名；失败时保留已有输出用于排查。
参考输出来源以 Git 历史为准，不包含在当前 SHA256 清单中；该参考不应直接被新实验覆盖。
注意：通过一致性检查只证明给定固定输入下的数值回归符合既有基准，
不代表实机控制、实时性、热保护或安全放行已经通过验证。

也可独立运行 Python 验证工具的测试（只使用合成数据和模拟离线进程，不调用模型或 SDK）：

```bash
python3 -m unittest discover -s run_policy/offline -p 'test_*.py' -v
```

## 2. 一键编译与非运动预检

在机器人没有运行主动控制程序、处于现场确认的安全状态时，运行：

```bash
bash scripts/deploy_preflight.sh
```

脚本运行独立 C++ 边界测试，核验模型/固定输入、编译并运行离线推理，
从现有 CMake 缓存中寻找已审查的 SDK，构建部署目标并执行数值配置检查。
每次使用新的构建和日志目录，记录 Git 版本与完整预检输出，不启动运动或读取现场遥测。
若未发现已审查 SDK，可显式提供 `--sdk-root /path/to/reviewed/sdk`；哈希不匹配时失败。
数值对比使用 Python 标准库，不需要 NumPy。Python 3.6+ 不可用时会保留原生推理输出，数值一致性仍待验证（退出码 3）。脚本使用兼容 CMake 3.10 的构建目录内配置方式。
可用 `--unit-only` 仅运行无需 SDK 的独立测试。

## 3. ARM 部署依赖及安全边界

`DREAMER_ENABLE_SHADOW=ON` 只在原生 ARM 平台允许，构建 `dreamer_shadow`
及 `dreamer_deploy`。后者不仅包含只读模式，也包含有时间限制的实机控制路径。

**SDK 版本不能替换或跳过校验。** 当前仓库随附 MotionSDK 动态库的
SHA256（从初始提交中的二进制核算）为：

`133349ceb6efdae1987f1d7787c7658e7be9cf32467e4ae123ee0d77934f62fb`

这与当前 CMake 中允许的、先前审查过的 SDK SHA256 不一致。随附 SDK 因此不能用于
当前实机部署目标。部署构建需将 CMake 的 `SDK_ROOT` 指向先前审查过的本机 SDK
安装目录，并保持 CMake 哈希校验原样；默认目录不满足要求时构建应失败。
如果已审查的 SDK 不可用，先停止实机部署工作，重新核对厂商版本与安全审查记录。

站立指令仍受 24/24/36 Nm 审查上限约束。超过该包络的主机 PD 指令会被投影回上限后再发送；投影不能抬高力矩上限，也不等于实机已经站稳。进入行走前还要求关节接近站立姿态。故障退出时，若遥测仍通过检查，主机会尝试短时阻尼；这不是独立急停。SDK 交还控制权时内部发送的 kd=5 阻尼指令仍按原力矩上限拒绝，不会被投影放行。

限时试验在 SDK 请求返回后才开始计算 15–60 秒控制/退出窗口。`RobotStateInit()` 单独限制在 12 秒内，因为该调用可能阻塞数秒。SDK 交接时 1–10 个计数的 tick 回退按重新同步处理，不当作无符号回绕后的巨大步长。更大的缺口、复位或过期采样仍立即故障。

SDK 关节温度若全为 0 °C，按不可用处理，不视为电机冷却。主机在读到可信温度后，电机达到 90 °C 或主机达到 70 °C 会拒绝继续运动；主机达到厂商等待阈值 55 °C 时不允许 arm。厂商日志中的关节温度可作为 SDK 温度缺失时的辅助证据，控制环只读取日志末尾，避免整文件扫描占掉 20 ms 采样窗口。`dreamer_deploy --check-thermal` 只读检查温度，不取得控制权。固件 120 °C 过温保护在 SDK 模式下仍未验证；限时试验不能代替温度保护。
不得将编译成功、离线回归通过、数字配置检查通过或只读影子推理通过等同于实机放行。
必须按现场安全规范独立确认控制权交接、独立停止、通信异常处置和其他必要条件。
本 README 不提供启动实机运动的操作步骤，也不授予实机运行权限。

## 4. 版本与第三方资产

- 复现实验应记录 Git 提交 ID、模型/固定输入 SHA256、ONNX Runtime 版本、SDK SHA256、
  目标架构、编译配置以及实际结果文件。
- 不提交编译目录、临时输出和本地凭据。
- 仓库含第三方 SDK 和模型资产；公开分发之前应确认各自的授权和模型来源。
  本仓库说明不对第三方组件授予额外许可。
