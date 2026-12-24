# Agent collaboration rules

Applies to ChatGPT, Cursor, Codex and human contributors working on this repository.

## Start a task
- Read the assigned GitHub issue and comments, README.md, and the relevant code. Use docs/AI_WORKFLOW.md for handoff steps.
- Check `git status --short`, current branch, and commit SHA. Do not overwrite uncommitted work; report a conflict instead.
- Use a separate task branch from the agreed base; one task, one PR. Do not edit main directly, force-push, auto-merge, or merge without owner approval.
- Prefer existing checks and minimal changes. Do not invent test results or assume the local repo is identical to GitHub.

## Test and evidence
- station is the interactive development terminal. For this ARM64 deployment repository, the owner may explicitly open an existing Lite3 workspace using Cursor Remote SSH. Code review, editing in a task branch, compilation into an isolated build directory, and offline tests in that owner-opened session are allowed only within the assigned issue and when the device is in a locally confirmed safe state. Do not replace running binaries or services.
- On Linux, start with `bash scripts/deploy_preflight.sh --unit-only`. It does not start inference or use the SDK.
- Record exact commit, change summary, command, exit code, test failures/skips and outstanding checks. Distinguish unit checks, native offline parity, shadow/telemetry, and physical acceptance.
- Preserve existing numerical references and reviewed SDK checks. Do not change benchmarks or disable guards merely to pass tests.
- For unsupported dependencies or architectures, report the check as not run, not passed. Never treat CI success as motion clearance.

## Hardware and data
- Do not autonomously open a new SSH session to a robot, request SDK control, run arm/stand/walk/lie, change a running robot's configuration, stop its vendor process, or run any motion/telemetry code. Physical work requires owner authorization and onsite supervision.
- Do not bypass torque, thermal, timing, handback, firmware, SDK hash or other safety checks. Changes touching such code require explicit review.
- Keep GitHub CLI authentication on station where possible. A public issue can be read using the public API from an owner-opened remote workspace; if network access is unavailable, relay a task snapshot from station. Do not copy GitHub credentials or enable broad credential/SSH-agent forwarding to the robot.
- This repository is public. Do not post raw hardware logs, host/IP addresses, secrets, credentials, personal identifiers, proprietary data or unapproved weights. Keep full evidence locally; share only owner-reviewed, sanitized summaries.
- Preserve existing historical results. Never upload build directories or overwrite evidence.

## Handoff
GitHub issue = task and acceptance criteria; branch/PR = proposed implementation; PR summary/CI = evidence; human = final decision. Keep work scoped, link the issue, and state what has not been verified. No extra status file unless the owner specifically needs one.
