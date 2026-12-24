#!/usr/bin/env python3
"""Owner-invoked report publisher on station. No robot commands or Agent invocation."""
import argparse
import json
import os
from pathlib import Path
import re
import subprocess
import tempfile

REPO = "Oballon/DreamerV3_deploy"
OWNER = "Oballon"
PREFIX = "[Desktop Task]"


def gh(*args):
    return subprocess.run(["gh", *args], check=True, text=True,
                          stdout=subprocess.PIPE, timeout=60).stdout


def active_issue():
    if gh("api", "user", "--jq", ".login").strip().lower() != OWNER.lower():
        raise RuntimeError("Sign in to GitHub CLI as the repository owner.")
    issues = json.loads(gh("issue", "list", "--repo", REPO, "--state", "open",
                           "--author", OWNER, "--limit", "100",
                           "--json", "number,title,author"))
    if len(issues) == 100:
        raise RuntimeError("Issue list may be incomplete; stop and review.")
    tasks = [i["number"] for i in issues if i["title"].startswith(PREFIX)
             and (i.get("author") or {}).get("login", "").lower() == OWNER.lower()]
    if len(tasks) != 1:
        raise RuntimeError("Expected exactly one open Desktop Task.")
    return tasks[0]


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--host", required=True, help="Existing local SSH host alias.")
    p.add_argument("--remote-repo", required=True, help="Repo path relative to remote home, or absolute.")
    args = p.parse_args()
    if not re.fullmatch(r"[A-Za-z0-9][A-Za-z0-9_.-]*", args.host):
        p.error("Invalid SSH alias.")
    if (not re.fullmatch(r"[A-Za-z0-9_./-]+", args.remote_repo)
            or ".." in args.remote_repo.split("/") or args.remote_repo.startswith("-")):
        p.error("Use a simple existing path without shell syntax.")
    os.umask(0o077)
    number = active_issue()
    with tempfile.TemporaryDirectory(prefix="desktop-agent-report-") as tmp:
        report = Path(tmp) / "report.md"
        remote = f"{args.host}:{args.remote_repo.rstrip('/')}/logs/agent-issue-{number}.md"
        subprocess.run(["scp", "--", remote, str(report)], check=True, timeout=60)
        if not report.is_file() or report.stat().st_size > 65_536:
            raise RuntimeError("Missing or oversized report; review locally instead.")
        content = report.read_text(encoding="utf-8")
        if not content.strip() or any(ord(c) < 32 and c not in "\n\t" for c in content) or "\x7f" in content:
            raise RuntimeError("Empty report or unsafe control characters.")
        print(f"\nPublic GitHub Issue #{number}; review ALL content below.\n")
        print(content)
        if input(f"\nType PUBLISH {number} to post this exact reviewed report: ").strip() != f"PUBLISH {number}":
            print("Cancelled; no report published.")
            return 0
        if active_issue() != number:
            raise RuntimeError("Active issue changed during review; stopped.")
        existing = json.loads(gh("issue", "view", str(number), "--repo", REPO,
                                 "--json", "comments"))["comments"]
        if any((c.get("body") or "").strip() == content.strip() for c in existing):
            print("This exact report is already present; not posting again.")
            return 0
        print(gh("issue", "comment", str(number), "--repo", REPO, "--body-file", str(report)).strip())
        return 0


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except (subprocess.CalledProcessError, subprocess.TimeoutExpired, RuntimeError, ValueError, OSError, EOFError) as e:
        print(f"Stopped without blind retry: {e.__class__.__name__}")
        raise SystemExit(1)
