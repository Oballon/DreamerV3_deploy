# 运行命令

在仓库根目录执行。二进制：`build/dreamer_deploy`。模型：`policy/dreamerv3/lite3_walk_r256.onnx`。

```bash
BIN=build/dreamer_deploy
MODEL=policy/dreamerv3/lite3_walk_r256.onnx
```

需要更新二进制时：

```bash
cmake --build build --target dreamer_deploy -- -j2
```

## 状态与停止

```bash
ps -eo pid,cmd | grep -E 'dreamer_deploy|jy_exe' | grep -v grep
pkill -INT -f '/dreamer_deploy' || true
```

不要停止厂商 `jy_exe`。

## 运行前检查

```bash
$BIN --check-thermal
mkdir -p logs
$BIN "$MODEL" logs/shadow-$(date +%Y%m%d-%H%M%S).csv 25 deg/s
```

热检查和影子推理只读，不取得控制权。

## 实机控制

需要本地交互终端。时长 15–60 秒，从 SDK 请求返回后开始计时。

```bash
$BIN --motion "$MODEL" 30
```

一次只输入一条命令：

| 命令 | 作用 |
|---|---|
| `arm` | 本地就绪 |
| `stand` | 回零并站立 |
| `walk` | 站稳后行走 |
| `lie` | 趴下 |
| `damp` | 阻尼 |
| `quit` | 退出 |

站立、行走一米、趴下：`arm` → `stand` → 站稳后 `walk` 约 2 秒 → `lie`。
