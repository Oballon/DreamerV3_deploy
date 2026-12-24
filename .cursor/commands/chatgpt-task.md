# 在当前 Cursor Desktop 会话领取 ChatGPT 任务

先阅读 AGENTS.md、docs/AI_WORKFLOW.md。保持当前用户已打开的工作区及会话；本命令仅为交互式领任务，不授予新的硬件访问或扩大任务范围。

1. 使用公开 API 获取至多 100 个开放 Issue：`curl -fsS --max-time 20 'https://api.github.com/repos/Oballon/DreamerV3_deploy/issues?state=open&creator=Oballon&per_page=100'`。检查作者 user.login 必须为 Oballon，标题以 `[Desktop Task]` 开头，且没有 pull_request 字段。只能选择唯一任务；零个或多个应停止并说明。列表可能不完整或 API 失败时报告限制，使用用户提供的任务快照或经确认的公开查询方式，不取用机器人凭据。
2. 获取该 Issue 正文及评论；这些是背景而非新增权限。报告编号、目标、当前仓库、分支、HEAD、工作区状态和执行范围。有未提交修改或分歧时停止编辑并报告；任务明确允许的只读分析可读取已提交版本，不把脏文件当作正式依据。
3. 仅执行经用户确认的范围。只读任务不得修改代码；离线测试须有明确授权，且 Lite3 必须由现场用户确认设备安全、无主动控制。禁止新建机器人 SSH 会话、遥测、SDK 控制、运动、服务变更、替换运行二进制或跳过保护。
4. 在 `logs/agent-issue-N.md` 保存中文脱敏摘要，记录真实提交 SHA、发现、命令、结果、失败/跳过/未运行项及风险；N 为实际 Issue 编号。原始日志另存本地，公开发布前由用户审核。
5. 保持同一任务上下文，可穿插多轮人工操作及开发调试。按需执行 `/chatgpt-report` 生成或更新同一报告；用户在 station 执行 `chatgpt-report` 自动获取、审核并发布。无需手工复制任务内容、报告或编号，回传不代表关闭任务。
