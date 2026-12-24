# 准备当前任务的中文结果报告

使用本次 /chatgpt-task 确定的 Issue 编号，不新建任务。读取并检查 `logs/agent-issue-N.md`；不存在时仅依据实际观察和执行证据创建。包含提交 SHA、发现、命令与结果、失败/跳过/未运行项、未证实假设与风险。不得虚构结果，不公开原始日志、凭据、主机/IP、身份信息、未批准的源码或私有数据。

展示报告供用户审核，并提示在 station 执行 `chatgpt-report`（自动定位任务、读取报告、展示、明确确认后发布）。远程工作区不得自行安装 GitHub 凭据或新建 SSH 会话；无自动关闭 Issue、合并、部署、运动或发布。若自动回传不可用，经用户确认后可在 station 用既有连接传输审核过的报告，并执行 `gh issue comment N --repo Oballon/DreamerV3_deploy --body-file <reviewed-report>`。
