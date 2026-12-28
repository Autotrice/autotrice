#!/usr/bin/env bash
# Runs the scenario files against the real game code and Forge scripts. Output: failures only, at most 15 lines.
#   verify.sh server <worktree>      build scenario_runner in <worktree>/build (through build-slot.sh), then run
#   verify.sh scenarios <worktree>   run the already built scenario_runner on <worktree>/tests/scenarios (no build)
# Env: FORGE_CARDSFOLDER (default C:/Users/Dan/projects/forge-cards/forge-gui/res/cardsfolder).
# A missing cards folder is a failure here (VERIFY_STRICT=1), so a skip is never reported as a pass.
# Prints one line for the PR body:  verify: scenarios 7/9 @<sha> (2 expected-fail) forge-cards@<sha>
set -u
mode=${1:-}
wt=${2:-$PWD}
cards=${FORGE_CARDSFOLDER:-C:/Users/Dan/projects/forge-cards/forge-gui/res/cardsfolder}
plans=C:/Users/Dan/projects/cockatrice-plans
out=$(mktemp)
trap 'rm -f "$out"' EXIT

[ -d "$cards" ] || { echo "verify: FAILED, no cards folder at $cards"; exit 2; }
case "$mode" in
server)
  cmdfile="$wt/build/verify-build.cmd"
  mkdir -p "$wt/build"
  cat > "$cmdfile" <<CMD
@echo off
call "C:\Program Files (x86)\Microsoft Visual Studio\18\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul
set PATH=C:\Qt\6.10.3\msvc2022_64\bin;%PATH%
cd /d "$(cygpath -w "$wt")" || exit /b 1
cmake --build build -j 4 --target scenario_runner
CMD
  if ! bash "$plans/build-slot.sh" cmd //c "$(cygpath -w "$cmdfile")" > "$out" 2>&1; then
    echo "verify: FAILED, scenario_runner did not build"
    grep -E "error|FAILED" "$out" | head -12
    exit 2
  fi
  ;;
scenarios) ;;
*) echo "usage: verify.sh server|scenarios <worktree>"; exit 2 ;;
esac

exe=$(find "$wt/build" -name scenario_runner.exe -o -name scenario_runner -type f 2>/dev/null | head -1)
[ -n "$exe" ] || { echo "verify: FAILED, no scenario_runner binary under $wt/build (run: verify.sh server)"; exit 2; }
export PATH="/c/Qt/6.10.3/msvc2022_64/bin:$PATH"
export VERIFY_STRICT=1
transcripts="$wt/build/scenario-transcripts"
rm -rf "$transcripts"
"$exe" --dir "$wt/tests/scenarios" --cards "$cards" --transcripts "$transcripts" > "$out" 2>&1
code=$?
passed=$(grep '^\[       OK \]' "$out" | grep -vc ' ScenarioFiles\.')
xfail=$(grep -c '^\[  XFAIL   \]' "$out")
failed=$(grep -c '^\[  FAILED  \] .*\.' "$out")
passed=$((passed - xfail))
sha=$(git -C "$wt" rev-parse --short HEAD 2>/dev/null)
forge=$(git -C "$cards" rev-parse --short HEAD 2>/dev/null || echo unknown)
if [ "$code" -ne 0 ]; then
  { grep -E '^\[  FAILED  \]|Failure|expected|step [0-9]+' "$out" | sort -u | head -12
    [ -d "$transcripts" ] && echo "transcripts: $transcripts"
  } | head -14
  echo "verify: scenarios FAILED $failed, passed $passed, expected-fail $xfail @$sha forge-cards@$forge"
  exit 1
fi
echo "verify: scenarios $passed ok, $xfail expected-fail @$sha forge-cards@$forge"
