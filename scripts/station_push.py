#!/usr/bin/env python3
"""Station 发布已审核的远程任务分支，保留凭据在本机，不发布远程历史。"""
import argparse
import os
from pathlib import Path
import re
import subprocess
import tempfile
import unicodedata

from station_report import OWNER, REPOSITORIES, active_issue, gh

MAX_DIFF = 2_000_000
MAX_FILES = 100
GIT_AUTH = ["-c", "credential.helper=", "-c", "credential.helper=!gh auth git-credential"]


def git(root, *args, auth=False, binary=False):
    return subprocess.run(
        ["git", "-C", str(root), *(GIT_AUTH if auth else []), *args],
        check=True, stdout=subprocess.PIPE, timeout=180,
        text=not binary).stdout


def review_diff(root, base, source):
    if subprocess.run(["git", "-C", str(root), "merge-base", "--is-ancestor", base, source],
                      timeout=30).returncode != 0:
        raise RuntimeError("候选快照不包含当前 main；停止发布。")
    files = git(root, "diff", "--no-renames", "--name-only", "-z", base, source).split("\0")[:-1]
    if not files or len(files) > MAX_FILES:
        raise RuntimeError("差异为空或文件过多，停止发布。")
    for name in files:
        path = Path(name)
        if (any(part.lower() in {"logs", "checkpoints", "checkpoints_old", "runs", "build", ".ssh"} for part in path.parts)
                or any(part.lower().startswith(".env") for part in path.parts)
                or path.suffix.lower() in {".onnx", ".pkl", ".pt", ".pth", ".ckpt", ".npz", ".npy",
                                          ".pem", ".key", ".bin", ".zip", ".gz", ".tar", ".so", ".a", ".o"}
                or path.name == ".gitmodules" or any(ord(x) < 32 for x in name)):
            raise RuntimeError("包含受限文件类型或目录；请先整理公开范围。")
    stats = git(root, "diff", "--no-renames", "--numstat", base, source)
    if any(line.startswith("-\t") for line in stats.splitlines()):
        raise RuntimeError("包含二进制变更；此工具只发布可逐行审核的文本。")
    for rev in (base, source):
        for entry in git(root, "ls-tree", "-r", "-z", rev).split("\0"):
            if entry and entry.split("\t", 1)[1] in files and entry.split(" ", 1)[0] in {"120000", "160000"}:
                raise RuntimeError("包含符号链接或子模块变更；停止发布。")
    diff = git(root, "diff", "--no-renames", "--no-ext-diff", "--no-textconv",
               "--no-color", "--full-index", base, source, binary=True)
    if len(diff) > MAX_DIFF:
        raise RuntimeError("差异过大，请分拆任务。")
    content = diff.decode("utf-8")
    if any(ord(c) < 32 and c not in "\n\t" or ord(c) == 127 or unicodedata.category(c) == "Cf" for c in content):
        raise RuntimeError("差异含不可安全展示的控制字符。")
    git(root, "diff", "--check", base, source)
    return files, content


def create_public_commit(root, base, source, number, owner, uid):
    common = git(root, "merge-base", "--all", base, source).splitlines()
    if len(common) != 1:
        raise RuntimeError("无法确定唯一共同基线；停止发布。")
    # 临时仓库中三方合并树；不检出、不运行源代码、不改远程工作区。
    if common[0] == base:
        tree = git(root, "rev-parse", f"{source}^{{tree}}").strip()
    else:
        git(root, "read-tree", "-m", "-i", common[0], base, source)
        tree = git(root, "write-tree").strip()
    return git(root, "-c", f"user.name={owner}", "-c", f"user.email={uid}+{owner}@users.noreply.github.com",
               "commit-tree", tree, "-p", base,
               "-m", f"整理 Issue #{number} 已审核变更",
               "-m", f"Refs #{number}\nSource snapshot: {source}").strip()


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--repo", required=True, choices=REPOSITORIES)
    p.add_argument("--host", required=True)
    p.add_argument("--remote-repo", required=True)
    p.add_argument("--branch", required=True, help="远程已提交的任务分支，不允许 main。")
    args = p.parse_args()
    if not re.fullmatch(r"[A-Za-z0-9][A-Za-z0-9_.-]*", args.host):
        p.error("无效 SSH 别名。")
    if (not re.fullmatch(r"[A-Za-z0-9_./-]+", args.remote_repo)
            or ".." in args.remote_repo.split("/") or args.remote_repo.startswith("-")):
        p.error("无效远程路径。")
    if (not re.fullmatch(r"[A-Za-z0-9][A-Za-z0-9_./-]*", args.branch)
            or args.branch in {"main", "master"} or ".." in args.branch):
        p.error("需要明确的非主分支名称。")
    os.umask(0o077)
    repo = args.repo
    number = active_issue(repo)
    uid = gh("api", "user", "--jq", ".id").strip()
    if not uid.isdigit():
        raise RuntimeError("无法核实 GitHub 账号编号。")
    public_branch = f"review/issue-{number}"
    origin = f"https://github.com/{repo}.git"
    remote = f"{args.host}:{args.remote_repo.rstrip('/')}"
    with tempfile.TemporaryDirectory(prefix="desktop-agent-push-") as tmp:
        root = Path(tmp)
        git(root, "init", "--quiet")
        git(root, "check-ref-format", f"refs/heads/{args.branch}")
        git(root, "fetch", "--no-tags", origin, "refs/heads/main:refs/remotes/origin/main", auth=True)
        base = git(root, "rev-parse", "refs/remotes/origin/main").strip()
        git(root, "fetch", "--no-tags", remote, f"refs/heads/{args.branch}:refs/remotes/source/task")
        source = git(root, "rev-parse", "refs/remotes/source/task").strip()
        commit = create_public_commit(root, base, source, number, OWNER, uid)
        files, diff = review_diff(root, base, commit)
        print(f"公开目标：{repo}#{number}\n源分支：{args.branch} @ {source}\nmain：{base}\nPR 分支：{public_branch}\n")
        print("\n".join(files))
        print("\n以下为完整待公开差异（不包含远程提交历史或未提交工作）：\n")
        print(diff, end="\n")
        if input(f"核实差异不含敏感数据、未授权资产并确认发布，输入 PUSH {number}：").strip() != f"PUSH {number}":
            print("已取消；未推送、未创建 PR。")
            return 0
        if active_issue(repo) != number:
            raise RuntimeError("审查期间活动任务已变化，停止。")
        head = git(root, "ls-remote", origin, "refs/heads/main", auth=True).split()
        if not head or head[0] != base:
            raise RuntimeError("审查期间 main 已变化，停止。")
        if git(root, "ls-remote", origin, f"refs/heads/{public_branch}", auth=True).strip():
            raise RuntimeError(f"远程 {public_branch} 已存在；不覆盖，先检查原 PR。")
        # 空 lease 表示目标引用必须不存在；绝不覆盖已有分支。
        git(root, "push", "--no-follow-tags", f"--force-with-lease=refs/heads/{public_branch}:",
            origin, f"{commit}:refs/heads/{public_branch}", auth=True)
        print(f"已推送审核快照 {commit}。开始创建 PR（不合并）。")
        print(gh("pr", "create", "--repo", repo, "--base", "main", "--head", public_branch,
                 "--title", f"整理 Issue #{number} 已审核变更",
                 "--body", f"Refs #{number}\n\n由 station 审核并发布最终代码快照，源提交：{source}。\n未自动合并。").strip())
    return 0


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except (subprocess.CalledProcessError, subprocess.TimeoutExpired, RuntimeError, ValueError, OSError, EOFError) as e:
        print(f"已停止：{e}。如推送已成功而 PR 创建失败，请先检查 GitHub 分支，不要重复推送。")
        raise SystemExit(1)
