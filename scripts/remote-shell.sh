#!/usr/bin/env bash
# Pull commands from an issue comment and post their output back.
#
# The workflow sets REMOTE_SHELL_ISSUE and GITHUB_REPOSITORY.  A command
# comment starts with "##CMD" and puts one shell line per following line.
# Output comments start with "##OUT for <comment id>", which the agent uses
# to match a reply to its command.
set -uo pipefail

issue=${REMOTE_SHELL_ISSUE:?REMOTE_SHELL_ISSUE is required}
repo=${GITHUB_REPOSITORY:?GITHUB_REPOSITORY is required}
api="repos/$repo/issues/$issue/comments"

last_id=$(gh api "$api" --jq '.[-1].id // 0' 2>/dev/null || echo 0)
echo "remote shell: waiting from comment $last_id"

for ((tick = 0; tick < 1080; tick++)); do
  newest=$(gh api "$api" --jq '.[-1].id // 0' 2>/dev/null || echo "$last_id")
  if [ "$newest" = "$last_id" ] || [ -z "$newest" ]; then
    sleep 5
    continue
  fi

  body=$(gh api "$api" --jq '.[-1].body // ""' 2>/dev/null || true)
  case "$body" in
    '##CMD'*)
      ;;
    *)
      last_id=$newest
      continue
      ;;
  esac

  command_text=$(printf '%s\n' "$body" | tail -n +2)
  echo "remote shell: running comment $newest"
  printf '%s\n' "$command_text" > /tmp/ghshell-command.txt

  if printf '%s\n' "$command_text" | grep -q '^##EXIT$'; then
    echo "remote shell: exit requested"
    break
  fi

  bash /tmp/ghshell-command.txt > /tmp/ghshell-output.txt 2>&1
  status=$?

  {
    printf '##OUT for %s (exit %s)\n```\n' "$newest" "$status"
    head -c 50000 /tmp/ghshell-output.txt
    printf '\n```\n'
  } > /tmp/ghshell-body.txt
  gh api "$api" -f body="$(cat /tmp/ghshell-body.txt)" >/dev/null 2>&1 \
    || echo "remote shell: failed to post output for $newest"
  last_id=$newest
done

echo "remote shell: done"
