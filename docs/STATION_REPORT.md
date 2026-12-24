# Station report publisher

Run on the owner's station only. Uses the existing SSH alias and GitHub CLI on station. It finds the unique open [Desktop Task] issue authored by the owner, copies only logs/agent-issue-N.md, displays the complete report, requires the exact confirmation PUBLISH N, rechecks the active issue, and posts it unless the same content is already present. No credentials are copied; no remote commands or robot motion are requested. No automatic publication or issue closure.

```bash
python3 station_report.py --host YOUR_EXISTING_HOST_ALIAS --remote-repo YOUR_REMOTE_REPO_PATH
```

The path is relative to the SSH user's home, or absolute; use the actual existing alias/path. For convenience, create a local shell alias with your own values. No host details belong in this public repository.

Mocked scp/gh testing verified cancellation, one approved status post, and duplicate suppression. Real station invocation requires owner validation. If there are zero or multiple open Desktop tasks, the tool safely stops.
