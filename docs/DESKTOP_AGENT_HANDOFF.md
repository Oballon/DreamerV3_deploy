# Desktop Agent handoff

Use the same Cursor Desktop Agent session (including the currently open Remote SSH workspace). No CLI Agent, duplicate checkout, or new task chat is necessary. Custom commands are stored under .cursor/commands.

1. ChatGPT creates or selects one open owner-authored issue starting with [Desktop Task].
2. In the current Desktop Agent chat, invoke `/chatgpt-task` from the slash-command menu.
3. Agent retrieves the issue automatically, checks scope and performs the approved work.
4. Invoke `/chatgpt-report` to prepare the reviewed, sanitized handoff. If remote, publish the reviewed file from station through its existing authorized SSH + gh method. No raw log disclosure.
5. ChatGPT reads the issue comment. It may propose another task after owner review.

No arbitrary prompt injection, unattended robot access, local CLI session, or automatic physical actions. Desktop commands are user-initiated; they are not an API for automatically invoking an existing desktop agent. Remote issue retrieval depends on network access; fallback uses an owner-provided task snapshot or station bridge.

For the pilot use the existing Issue #3, only after the owner opens the correct workspace. The previous independent CLI pilot is optional and not required for Desktop use.
