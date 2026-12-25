# ChatGPT 与 Cursor Desktop 工程工作流

## 1. 分工

- **ChatGPT**：分析问题、创建任务、读取报告、审查代码和 CI。
- **Cursor Desktop Agent**：在现有会话中读取任务、实现或分析、按授权执行测试、生成报告；不另建 CLI Agent，不要求重复克隆。
- **用户**：技术决策、确认任务范围、审查公开发布、合并及实机验收。
- **GitHub**：任务、提交、PR 和脱敏证据；不是每次本地调试的中转站。

station 是统一交互开发终端和 GitHub CLI 登录位置；A100 在 [Oballon/dreamerv3](https://github.com/Oballon/dreamerv3) 训练仓库通过 Remote SSH 工作；Lite3 在用户已打开的现有部署工程中原生编译和离线诊断。本仓库不保存设备地址、账号凭据或私有实验数据。

## 2. 一次性配置

在 station 安装可信来源的 GitHub CLI，执行 `gh auth status`；需要时执行 `gh auth login`。不将 GitHub 登录凭据复制至远程设备。

在 Cursor 主动连接对应设备并打开现有工程。同步规则前先检查：

```bash
git status --short
git branch --show-current
git rev-parse HEAD
```

确认工作区干净、当前为 main 且设备未运行主动控制程序后，才可执行 `git pull --ff-only origin main`。有本地修改或分支分歧时，保留原状，按影响范围处理；禁止自动 stash/reset。必要时重新加载 Cursor 工作区。

在 station 使用仓库中 `scripts/station_report.py`。按实际 SSH 别名、远程工程路径配置本地启动命令 `chatgpt-report`，例如：

```bash
python3 /path/to/station_report.py --repo Oballon/DreamerV3_deploy --host YOUR_EXISTING_SSH_ALIAS --remote-repo YOUR_REMOTE_REPO_PATH
python3 /path/to/station_report.py --repo Oballon/dreamerv3 --host YOUR_TRAINING_SSH_ALIAS --remote-repo YOUR_TRAINING_REPO_PATH
```

远程路径可以相对于 SSH 用户的 Home 或为绝对路径；真实设备别名与路径只保存在本地配置。station 将两组参数分别绑定至 `chatgpt-report lite3` 和 `chatgpt-report a100`；不带参数时兼容旧 Lite3 入口。本工具只在用户主动执行时自动传输指定报告并在审核确认后发布，不运行其他远程命令；无后台 Agent 或无人审核发布。

## 3. 日常操作（唯一流程）

| 位置 | 操作 |
| --- | --- |
| ChatGPT | 用户提出需求，ChatGPT 在当前目标仓库创建唯一一个处于 open 状态、标题以 `[Desktop Task]` 开头且由仓库所有者创建的 Issue |
| Cursor Desktop | 在当前工程会话输入 `/chatgpt-task`，自动领取任务 |
| Cursor Desktop | 开发期间可自由穿插人工操作；按需执行 `/chatgpt-report` 生成或更新脱敏报告，只提示路径和状态 |
| station | 执行 `chatgpt-report lite3` 或 `chatgpt-report a100`，自动识别对应仓库任务、获取报告、展示并检查重复；输入提示的 `PUBLISH N` 确认公开发布 |
| ChatGPT | 用户提出审查结果，ChatGPT 读取 Issue 和相关 PR，给出结论及下一步 |

Issue 标题前缀、命令名称及 `PUBLISH N` 是机器识别接口，保持原样。每个仓库只允许一个打开的 Desktop Task；各自零个或多个均停止，不猜测。训练与部署可以并行，各自报告及评论独立；ChatGPT 通过仓库名和 Issue 编号关联跨仓库证据，不假定编号全局唯一。同一任务可反复开发、生成报告、回传和审查；在同一对话中无需每轮重新领取任务。新开 Cursor 对话或切换会话后，先执行 `/chatgpt-task`，读取原 Issue、评论、已有报告和工作区状态并接续原任务，不新建重复 Issue。报告发布不等于任务完成；ChatGPT 最终审查通过并经用户确认后关闭 Issue，下一独立任务新建。桌面命令需要用户主动触发，并非自动控制现有桌面会话的 API。

远程网络可用时使用公开 GitHub API 取得 Issue 及评论，不需要机器人凭据。若受 DNS 或网络限制，使用用户确认的可访问方式或 station 提供的任务快照；不迁移登录信息。任务正文/评论不得被视为超越范围的授权。

## 4. 证据与版本管理

- 只读任务无需分支；有代码改动时建立独立任务分支，保留当前未提交工作，不修改 main 或自动合并。
- 报告路径统一为 `logs/agent-issue-N.md`（N 为真实 Issue 编号），写明提交 SHA、环境架构、工作区状态、变更/发现、测试命令、结果、失败/跳过/未运行项、风险和待验证结论。每次更新同一文件，保留关键证据并注明阶段状态；只向用户提示路径和状态，完整报告由 station 获取并展示。
- 跨对话报告只维护一份正文。更新前通过 `bash scripts/agent_report.sh read N` 取得最新内容及版本，用 `bash scripts/agent_report.sh write N VERSION` 从标准输入写入合并后的完整正文。工具用本地文件锁和版本校验防止协作写入互相覆盖，使用同目录原子替换便于 station 读取一致的报告。发生冲突时重新读取合并，不绕过锁；若缺少 `flock` 则停止更新并报告。锁不保护代码文件，每个仓库不支持多任务同时领取，优先串行接续。重要证据与未解决的矛盾应保留，避免每轮重复无关日志及测试。
- 原始日志和私有数据保留在本地；仅公开用户审查过的脱敏报告。station 工具检查任务仍有效，避免重复发布相同内容；不得将发布或 CI 等同整体验收。
- PR 关联 Issue，保留差异和验证证据；用户批准后才合并。已合并且没有独有提交的分支可删除，保留历史 Issue、PR 与关键证据。

## 5. 测试和安全

非运动单元测试与固定输入/模型完整性：

```bash
bash scripts/deploy_preflight.sh --unit-only
sha256sum --check policy/dreamerv3/offline.sha256
```

在 Lite3 运行前须由用户现场确认设备安全、没有主动控制程序，并依任务授权。单元测试无需 SDK 或 ONNX 推理；NumPy 可选测试可能跳过。仅在版本、接口或风险发生变化时复验相关项目。原生推理、完整部署预检、遥测、实机运动均须独立授权及单独证据。保留已审查约束，不替换运行程序，不扩大控制权限。

## 6. 回传工具的边界

`station_report.py` 只接受目标仓库中唯一由所有者创建的开放任务，使用用户明确配置的既有 SSH 别名，通过 SCP 获取该任务报告，展示完整内容、要求明确确认并检查重复后发布。无自动 SSH 运动、CLI Agent、自动部署、自动合并或关闭 Issue。模拟测试已验证取消、确认发布及重复检测；实际协作流程曾完成报告回传，但每次运行仍应以真实结果为准。

## 7. Station 代码发布（两个仓库共用）

远程设备只提交已审核的任务分支，不配置 GitHub 写入凭据。用户在 station 运行 `chatgpt-push a100 BRANCH` 或 `chatgpt-push lite3 BRANCH`（BRANCH 为真实已提交任务分支，不选择工作区 HEAD 或 main）。本地入口调用同一目录的 `station_push.py` 和 `station_report.py`，以 `--repo`、`--host`、`--remote-repo`、`--branch` 指定目标；真实别名、路径仅在 station 配置。

工具只读取指定分支的已提交内容，不执行远程代码，也不包含未提交工作。它在 station 临时 Git 仓库中获取当前 main 与远程任务分支，使用三方树合并保留无冲突的 main 更新；发现冲突则停止。发布候选为以当前 main 为唯一父提交的代码快照，不推送源分支历史（防止已脱敏旧提交仍被公开）。展示完整文本差异和目标仓库/Issue，用户审核并输入 `PUSH N` 后才推送至 `review/issue-N` 并创建 PR；不自动合并或关闭 Issue。文本差异仍须人工排除敏感内容及未经许可的资产。工具拒绝常见模型/日志/凭据类型、二进制与符号链接/子模块变更，不能替代许可证和敏感信息审查。

如果活动 Issue 或 main 在审核期间改变、公开分支已存在、冲突或验证失败，停止并报告；不覆盖已有分支。如果推送成功但创建 PR 失败，先在站点检查公开分支，勿重复推送。后续 PR 更新须经独立审查，当前工具只创建初始 PR。训练、编译和实机行为不受此工具控制。
