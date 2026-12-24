# ChatGPT / Cursor / Codex engineering workflow

This is the minimal GitHub-mediated collaboration loop. The repository is public; keep research planning and sensitive experiment data in their separate authorized storage. This workflow is not a direct link between chat histories or a remote robot controller.

## Roles

- Owner: decides scope, reviews publication, merges PRs and performs any physical acceptance.
- ChatGPT: reads the latest repository/issue, creates a scoped engineering issue, reviews the PR and CI, and proposes further investigation.
- Cursor or Codex: one primary implementation agent per task, runs offline tests locally, reports evidence and opens a PR. A second agent may review difficult changes instead of editing the same files.

## One-time local setup

From the existing clone (no changes to uncommitted files):

```bash
git status --short
git remote -v
gh --version
gh auth status
```

If GitHub CLI is not installed, install it using your distribution's trusted package source (Ubuntu: `sudo apt install gh`). If not signed in, run `gh auth login` locally and follow its prompts. Never paste GitHub credentials into an AI prompt. No new API key or cloud agent is required for this phase.

After the owner approves and merges the workflow PR, sync the clean default branch with `git pull --ff-only`. Review root AGENTS.md. Cursor loads the project rule; Codex reads AGENTS.md. Use a local development clone, NOT a robot environment.

## Daily loop

1. In ChatGPT: request a scoped engineering task. ChatGPT creates an Issue with context, constraints, evidence and acceptance criteria.
2. In Cursor/Codex: use the prompt below, replacing N with that issue number. The agent retrieves the actual issue and uses it to plan. Use a clean working tree and a new task branch.
3. Agent implements only the assigned scope and runs the stated offline checks.
4. Review the diff and the PR body for accidental sensitive information before any push. With owner approval, push the task branch and open a draft PR referencing the issue (do not auto-merge).
5. In ChatGPT: say "review PR #N". ChatGPT reads PR diff, comments and CI results directly. Further work is recorded in the existing issue/PR, not another copied patch.
6. Owner accepts/merges only after appropriate review. Physical acceptance is a separate process and is never delegated.

### Standard local agent prompt

```text
Follow AGENTS.md and docs/AI_WORKFLOW.md. Read GitHub Issue #N and comments with
gh issue view N --repo Oballon/DreamerV3_deploy --comments.
Check the working tree/base revision before editing. Work on a separate task
branch. Implement only the approved scope, run required offline checks, and
report exact SHA, test outcomes (including failures/skips), unverified items
and a draft PR summary. Do not use robot SDK/telemetry/motion or automatically
push confidential data. Ask for owner approval before publishing any changes.
```

Use the GitHub issue URL in Cursor if gh is unavailable; authenticate only through the normal local workflow. The issue number is the only routine handoff token.

## Testing

```bash
bash scripts/deploy_preflight.sh --unit-only
sha256sum --check policy/dreamerv3/offline.sha256
```

Unit-only runs the independent C++ guard tests and Python test suite without the robot SDK or ONNX inference. It writes evidence under ignored logs/. NumPy-specific tests can skip if unavailable. Model/fixture hashes are integrity only. CI runs these checks on GitHub-hosted runners if enabled; no self-hosted robot runner, hardware deployment, credential or public raw-log upload is necessary. Native numerical parity and physical verification remain separate and require explicit evidence.

## Status / evidence contract

- Issue states the task, base, expected changes, acceptance and limits.
- The PR links to the issue and includes: tested commit; commands and outcomes; skipped/unrun checks; changed paths; residual risks; sanitized summary of any local evidence.
- CI results are independently visible on the PR. Never mark a skipped check or native/physical check as passed based on unit CI.
- Keep complete raw logs locally. Do not post secrets, host/IP addresses or third-party/private data to public GitHub.
- ChatGPT can inspect this evidence only after it has been published to a source it can access. Cursor local sessions are not remotely controlled by this workflow.

## Future integration gates

- Phase 2: dedicated experiment tracking and sanitized result summaries, preferably first on a non-hardware training repository.
- Phase 3: optional local CLI/SDK queue and authenticated tool service after account/permission verification, with explicit cost and execution controls. Do not grant broad shell/SSH access or automate hardware commands.
