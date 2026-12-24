#!/usr/bin/env bash
# After a failure on GitHub: shows the reason in the summary of the run, also to people who are not signed in.
# The output of the failed command is in /tmp/log.
lines="$(grep -E 'FAIL|(^|[^a-z])[Ee]rror|ERROR|Traceback|not found|^e: |went wrong|^> [^T]|Test.*>' /tmp/log | tail -n 25)"
lines+=$'\n--- the end\n'"$(tail -n 12 /tmp/log)"
lines="${lines//%/%25}"
lines="${lines//$'\r'/}"
echo "::error title=What failed::${lines//$'\n'/%0A}"
