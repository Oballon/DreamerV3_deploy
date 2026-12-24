# Prepare the current task result for ChatGPT

Use the issue number already obtained by /chatgpt-task in this conversation. Do not open a new task. Read and review the corresponding logs/agent-issue-N.md for factual correctness and public-data safety; if absent, create it from actually observed evidence. Never include raw logs, personal identifiers, host names/IPs, credentials, unapproved source data or invented test results. State skipped/unrun checks.

Show the result and exact local file path to the owner. If the workspace is remote, do not install GitHub authentication or initiate a new SSH session. On station the owner can copy the approved report using the existing SSH connection and post it with `gh issue comment N --repo Oballon/DreamerV3_deploy --body-file <reviewed-report>`. If already on station and the owner approves publication explicitly, use that command directly with the reviewed file. No automatic issue closure, merge, deployment or motion.
