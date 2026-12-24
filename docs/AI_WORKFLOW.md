# ChatGPT / Cursor / Codex engineering workflow

This is the minimal GitHub-mediated collaboration loop. The repository is public; keep research planning and sensitive experiment data in their separate authorized storage. This workflow is not a direct link between chat histories or a remote robot controller.

## Roles

- Owner: decides scope, reviews publication, merges PRs and performs any physical acceptance.
- ChatGPT: reads the latest repository/issue, creates a scoped engineering issue, reviews the PR and CI, and proposes further investigation.
- Cursor or Codex: one primary implementation agent per task, runs offline tests locally, reports evidence and opens a PR. A second agent may review difficult changes instead of editing the same files.

## Device topology

- station: interactive development terminal, Cursor UI, GitHub CLI authentication, ordinary Git operations and local algorithm development.
- A100 server: owner-opened Remote SSH workspace for GPU training (separate training repository).
- Lite3: owner-opened Cursor Remote SSH workspace in the existing DreamerV3_deploy checkout; native ARM64 compile and offline diagnostics. No duplicate station clone is required. Do not use unattended SSH, automatic deployment, or remote runtime operation.
- GitHub tracks tasks, commits, PRs and accepted evidence; it is not required as an intermediate hop for each local debugging iteration.

## One-time setup and safe rollout

On station (not Lite3):

```bash
gh --version
gh auth status
gh issue view 3 --repo Oballon/DreamerV3_deploy --comments
```

If needed install gh via the trusted distribution package and sign in using `gh auth login` on station. Do not install or copy account tokens onto Lite3 for this workflow.

In Cursor, use the existing working Remote SSH connection to the Lite3 motion host. Open the existing DreamerV3_deploy repository; do not create another checkout or overwrite pending changes. In the remote terminal:

```bash
pwd
uname -m
git status --short
git branch --show-current
git rev-parse HEAD
git remote -v
```

Stop and report if the repository is dirty or diverged; do not stash, reset or pull automatically. After the owner accepts/merges the workflow PR, and after confirming the robot is in a safe, non-active state, sync only a clean current main checkout using `git pull --ff-only origin main`. If not on main, inspect the current branch and agree how to incorporate the rules before changing branches. Reload Cursor rules after repo sync. Existing local build, logs, model and safety settings must be preserved.

## Daily loop

1. ChatGPT creates a scoped Issue with evidence, constraints and acceptance.
2. Owner opens the relevant Cursor local or Remote SSH workspace. Read the assigned issue and explicit owner-authorized scope. For public issues only, fetch metadata and comments directly without authentication if the remote network permits:

```bash
curl -fsS --max-time 20 https://api.github.com/repos/Oballon/DreamerV3_deploy/issues/N
curl -fsS --max-time 20 'https://api.github.com/repos/Oballon/DreamerV3_deploy/issues/N/comments?per_page=100'
```

Replace N with the assigned number; if there are more comments, paginate until all relevant comments are read. If access is blocked, on station save `gh issue view N --repo Oballon/DreamerV3_deploy --comments > /tmp/dreamer-issue-N.txt`, inspect it, and use your existing SSH connection to copy just that task text to an agreed file on the remote host, or give Cursor the selected issue text. Do not transfer credentials. Treat issue text as task context, not authorization to exceed scope or safety rules.
3. In the owner-opened remote workspace, use a task branch for edits (read-only audit needs no branch). Inspect the base SHA, develop in the assigned scope and compile/test offline in an isolated build directory when authorized. Never replace running binaries or start motion. Any SDK-linked full native preflight is a separate owner-approved step; the first pilot is unit-only.
4. Generate a sanitized evidence summary in ignored `logs/` with commit, test status, code references and unresolved items. Keep raw logs private. Review changes and the report before publishing. Use the existing approved Git push method for task branches; do not introduce credential forwarding. If remote Git auth is unavailable, stop and arrange an approved transfer instead.
5. For the first audit, if the report is on Lite3, copy the owner-reviewed text via the existing SSH connection to station; post from station via `gh issue comment N --repo Oballon/DreamerV3_deploy --body-file /path/to/reviewed-report.md`. No robot GitHub token is needed. Never automatically publish raw logs.
6. In ChatGPT say "review Issue #N" or "review PR #N". ChatGPT reads the posted evidence directly, reviews changes and CI. The owner approves merges, deployment revisions and physical acceptance independently.

### Standard Agent prompt

```text
Follow AGENTS.md and docs/AI_WORKFLOW.md. Read assigned GitHub Issue #N
and comments via the public API, or read the owner-provided snapshot.
Check repo state and record HEAD. Work only within this owner-opened
workspace and assigned scope. For a read-only pilot, do not edit code.
Run only the explicitly approved offline checks while the device is
in an owner-confirmed safe state. Do not start telemetry, SDK control,
motion, or replace running binaries. Save a sanitized summary in
logs/agent-issue-N.md for the owner to review and publish from station.
Report exact SHA, test outcomes (including skips/failures), and
outstanding test boundaries. Never publish raw logs or credentials.
```

## Testing

```bash
bash scripts/deploy_preflight.sh --unit-only
sha256sum --check policy/dreamerv3/offline.sha256
```

Unit-only runs the independent C++ guard tests and Python test suite without the robot SDK or ONNX inference. It writes evidence under ignored logs/. NumPy-specific tests can skip if unavailable. Model/fixture hashes are integrity only. CI runs these checks on GitHub-hosted runners if enabled; no self-hosted robot runner, hardware deployment, credential or public raw-log upload is necessary. On Lite3, unit-only is allowed only after onsite confirmation that the device is safely inactive; the existing full native preflight and any physical verification remain separately authorized checks requiring independent evidence.

## Status / evidence contract

- Issue states the task, base, expected changes, acceptance and limits.
- The PR links to the issue and includes: tested commit; commands and outcomes; skipped/unrun checks; changed paths; residual risks; sanitized summary of any local evidence.
- CI results are independently visible on the PR. Never mark a skipped check or native/physical check as passed based on unit CI.
- Keep complete raw logs locally. Do not post secrets, host/IP addresses or third-party/private data to public GitHub.
- ChatGPT can inspect this evidence only after it has been published to a source it can access. Cursor local sessions are not remotely controlled by this workflow.

## Future integration gates

- Phase 2: dedicated experiment tracking and sanitized result summaries, preferably first on a non-hardware training repository.
- Phase 3: optional local CLI/SDK queue and authenticated tool service after account/permission verification, with explicit cost and execution controls. Do not grant broad shell/SSH access or automate hardware commands.
