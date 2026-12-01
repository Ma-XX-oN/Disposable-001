#!/bin/bash
# Stand-in for RWF's remote-command wrapper, for testing its write-back from
# CI with the run's own GITHUB_TOKEN. The mode is the first word of
# .rwf/ci/rwf:
#   writeback      commit to the source branch and push it (retrying on
#                  rejection with fetch + merge), then commit cmd-results.txt
#                  to the CMD branch and push it
#   atomic-orphan  as writeback, but the source branch and the orphan
#                  rwf/UMBRELLA-test are pushed in one git push --atomic
#   stale          first an atomic push of the source branch and
#                  rwf/UMBRELLA-test with a stale lease on the orphan (must be
#                  rejected with nothing updated), then as atomic-orphan
# Prints RWFTEST lines for the test harness.
set -u
cmd_branch=$GITHUB_REF_NAME
key=${cmd_branch#*-*-}                       # CMDW-<n>-<key> -> <key>
mode=$(awk '{print $1; exit}' .rwf/ci/rwf)
git config user.name "rwf-test-ci"
git config user.email "rwf-test-ci@example.invalid"
src=$(git ls-remote --heads origin "refs/heads/$key--*" | awk '{sub("refs/heads/","",$2); print $2; exit}')
echo "RWFTEST mode=$mode cmd=$cmd_branch source=$src run=$GITHUB_RUN_ID started=$(date -u +%H:%M:%S.%3N)"

git fetch -q origin "$src" rwf/UMBRELLA-test
git checkout -q -B "$src" "origin/$src"
echo "$cmd_branch $GITHUB_RUN_ID" > "result-$GITHUB_RUN_ID.txt"
git add "result-$GITHUB_RUN_ID.txt"
git commit -q -m "test write-back from $cmd_branch (run $GITHUB_RUN_ID)"

if [ "$mode" != writeback ]; then
  git worktree add -q -B rwf/UMBRELLA-test ../umbrella origin/rwf/UMBRELLA-test
  echo "$cmd_branch $GITHUB_RUN_ID" > "../umbrella/record-$GITHUB_RUN_ID.txt"
  git -C ../umbrella add -A
  git -C ../umbrella commit -q -m "test record from $cmd_branch (run $GITHUB_RUN_ID)"
fi

if [ "$mode" = stale ]; then
  old_src=$(git rev-parse "origin/$src")
  wrong=$(git rev-parse "origin/$src")       # a sha the orphan never had
  if git push -q --atomic origin "$src" \
       --force-with-lease="rwf/UMBRELLA-test:$wrong" rwf/UMBRELLA-test 2>stale.err; then
    echo "RWFTEST stale-push=ACCEPTED (unexpected)"
  else
    git fetch -q origin "$src"
    echo "RWFTEST stale-push=rejected source-unchanged=$([ "$(git rev-parse "origin/$src")" = "$old_src" ] && echo yes || echo NO) err=$(tr '\n' ' ' < stale.err | cut -c1-160)"
  fi
fi

tries=0
while :; do
  tries=$((tries + 1))
  if [ "$mode" = writeback ]; then
    git push -q origin "$src" 2>push.err && break
  else
    git push -q --atomic origin "$src" rwf/UMBRELLA-test 2>push.err && break
  fi
  echo "RWFTEST rejected try=$tries err=$(tr '\n' ' ' < push.err | cut -c1-120)"
  [ $tries -ge 10 ] && { echo "RWFTEST gave-up"; exit 1; }
  git fetch -q origin "$src" rwf/UMBRELLA-test
  git merge -q --no-edit "origin/$src"
  if [ "$mode" != writeback ]; then
    git -C ../umbrella merge -q --no-edit origin/rwf/UMBRELLA-test
  fi
done
echo "RWFTEST pushed tries=$tries source-now=$(git rev-parse --short HEAD) finished=$(date -u +%H:%M:%S.%3N)"

git checkout -q -f "$GITHUB_SHA"
git checkout -q -B "$cmd_branch"
echo "run $GITHUB_RUN_ID: $mode done after $tries push(es)" > .rwf/ci/cmd-results.txt
# Also touch .rwf/ci/rwf, so the path filter matches: any new run would then
# come only from GITHUB_TOKEN pushes triggering workflows.
echo "# handled by run $GITHUB_RUN_ID" >> .rwf/ci/rwf
git add .rwf/ci/cmd-results.txt .rwf/ci/rwf
git commit -q -m "test cmd-results for run $GITHUB_RUN_ID"
if git push -q origin "$cmd_branch" 2>res.err; then
  echo "RWFTEST cmd-results-pushed=$(git rev-parse --short HEAD)"
else
  echo "RWFTEST cmd-results-push-FAILED err=$(tr '\n' ' ' < res.err | cut -c1-160)"
fi
