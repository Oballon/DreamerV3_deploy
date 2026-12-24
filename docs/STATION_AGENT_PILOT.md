# Station Agent queue connectivity pilot

Run on station only, with the owner present. Never run on Lite3 or a production control host.
This pilot does not replace the interactive Remote SSH workflow, and is not an OS sandbox.

- The only accepted operation is an open issue opened by the owner with exact title
  `[station-agent-pilot] read-only README check` in this repository.
- Issue text and comments are NOT used as executable instructions. The worker uses
  a fixed Ask-mode prompt in a temporary workspace containing only the committed README.
- It records one attempt per issue in private `~/.local/state/station-agent-pilot`.
  CLI output remains local; only a fixed success/failure status is posted publicly.
- CLI exit 0 does not establish that a code analysis was correct. This is a connectivity check.
- GitHub CLI must be authenticated on station as repository owner. Cursor CLI must
  already be authenticated; do not add tokens to a shell command or repository.
- The worker has no SSH commands, no model training or autonomous deployment.
  Use of Ask mode is a product-level read-only setting, not an OS-level security boundary.

After obtaining this script from a reviewed commit, run:

```bash
python3 station_agent_pilot.py --repo-path /path/to/existing/local/dreamerv3
```

Optional `--watch` polls every 30 seconds; start only after the one-shot pilot passes.
Stop with Ctrl-C. It won't rerun already attempted tasks automatically. An interrupted
attempt requires manual inspection of the receipt; no blind reset/retry. A failed
publication may be retried without invoking Cursor again.

Test status: syntax and mocked GitHub/Agent integration validated, including rejection
of non-owner/arbitrary-title issues, no raw output in comments, and no duplicate
execution. Real station CLI/auth/network access still pending.
