#!/usr/bin/env bash
# Quiet build + test wrapper for AI agents (and humans who want short output).
# Prints only compiler errors and failing tests, so a build/test cycle costs a few
# hundred tokens instead of tens of thousands.
#
#   tools/claude/check.sh                      # build everything in build/
#   tools/claude/check.sh card_effects_test    # build one target, run its tests
#   tools/claude/check.sh card_effects_test -R 'PromptTest.*'   # gtest filter (-R may also come first)
#   tools/claude/check.sh -R 'PromptTest'                      # ctest regex over all built tests
#   BUILD_DIR=build-debug tools/claude/check.sh ...
#
# A grouped test target (tests/CMakeLists.txt, cockatrice_add_grouped_tests) has no program of its own: its tests are
# run from the group's program. The movecard tests are always grouped, unless the build is configured with
# -DCOCKATRICE_GROUP_TESTS=OFF. If a named target or a -R filter runs no test, that is an error.
set -uo pipefail
cd "$(dirname "$0")/../.."
BUILD_DIR=${BUILD_DIR:-build}
REGEX=""
TARGETS=()
while [[ $# -gt 0 ]]; do
  if [[ $1 == -R ]]; then
    [[ -n ${2:-} ]] || { echo "-R needs a filter"; exit 2; }
    REGEX=$2
    shift 2
  else
    TARGETS+=("$1")
    shift
  fi
done
LOG=$(mktemp)
trap 'rm -f "$LOG"' EXIT

if [[ ! -f $BUILD_DIR/build.ninja ]]; then
  echo "no $BUILD_DIR/build.ninja; configure first:"
  echo "  cmake -S . -B $BUILD_DIR -G Ninja -DWITH_SERVER=1 -DWITH_CLIENT=0 -DWITH_ORACLE=0 -DTEST=1"
  exit 2
fi

if ! ninja -C "$BUILD_DIR" "${TARGETS[@]}" >"$LOG" 2>&1; then
  echo "BUILD FAILED ($(grep -c 'error:' "$LOG") errors). First errors:"
  grep -E -A3 'error:|FAILED:|undefined reference' "$LOG" | grep -v '^--$' | head -60
  exit 1
fi
echo "build ok"

# With no targets, don't run the whole suite unless asked: it is slow and noisy.
[[ ${#TARGETS[@]} -eq 0 && -z $REGEX ]] && exit 0
status=0

# The full names of the tests in program $1 that match gtest filter $2, one per line.
list_tests() {
  "$1" --gtest_list_tests --gtest_filter="$2" | sed 's/ *#.*//' |
    awk '/^[^ ].*\.$/ { suite = $1; next } /^  / { print suite $1 }' | sort
}

MAP=$BUILD_DIR/test-suite-map.tsv
for t in "${TARGETS[@]}"; do
  program=$t
  filter=$REGEX
  # test-suite-map.tsv: grouped target, the group's program, the gtest filter for the target's own tests.
  group=$(awk -F'\t' -v t="$t" '$1 == t { print $2 "\t" $3; exit }' "$MAP" 2>/dev/null)
  if [[ -n $group ]]; then
    program=${group%%$'\t'*}
    filter=${group#*$'\t'}
  fi
  # Only look under tests/: a target such as servatrice must not be started.
  bin=$(find "$BUILD_DIR/tests" -type f \( -name "$program" -o -name "$program.exe" \) -perm -u+x 2>/dev/null | head -1)
  if [[ -z $bin && ! -f $MAP ]]; then
    echo "$t: NO TESTS RUN: $MAP is missing, so I don't know which program has its tests. Make it with:"
    echo "  cmake -S . -B $BUILD_DIR"
    status=1
    continue
  fi
  if [[ -z $bin ]]; then
    echo "$t: NO TESTS RUN: it built, but there is no test program for it"
    status=1
    continue
  fi
  if [[ -n $group ]]; then
    "$bin" --gtest_list_tests >"$LOG" 2>&1
    code=$?
    if [[ $code -ne 0 ]]; then
      echo "$t: NO TESTS RUN: $program can't start (exit code $code)"
      head -5 "$LOG"
      status=1
      continue
    fi
    # CMake writes the map when it configures. A suite added since then is in no target's filter, so it would be left out.
    known=$(awk -F'\t' -v p="$program" '$2 == p { print $3 }' "$MAP" | paste -sd:)
    unknown=$(comm -23 <(list_tests "$bin" '*') <(list_tests "$bin" "$known"))
    if [[ -n $unknown ]]; then
      echo "$t: NO TESTS RUN: $MAP is out of date: $program has tests of no target, such as ${unknown%%$'\n'*}. Update it with:"
      echo "  cmake -S . -B $BUILD_DIR"
      status=1
      continue
    fi
  fi
  if [[ -n $group && -n $REGEX ]]; then
    # Only the target's own tests, not others in the group that match -R too.
    filter=$(comm -12 <(list_tests "$bin" "$filter") <(list_tests "$bin" "$REGEX") | paste -sd:)
    if [[ -z $filter ]]; then
      echo "$t: NO TESTS RUN: no test matches -R '$REGEX'"
      status=1
      continue
    fi
  fi
  # gtest_brief prints only failures plus the summary line.
  "$bin" --gtest_brief=1 ${filter:+--gtest_filter="$filter"} >"$LOG" 2>&1
  code=$?
  [[ $code -eq 0 ]] || status=1
  grep -E -A12 '^\[  FAILED|Failure$' "$LOG" | head -100
  grep -E '^\[  (PASSED|FAILED) +\]|^\[  SKIPPED \] [0-9]+ test|tests? ran' "$LOG" | sed "s/^/$t: /"
  if ! grep -qE '^\[=+\] [1-9][0-9]* tests? from .* ran' "$LOG"; then
    if [[ $code -ne 0 ]]; then
      echo "$t: $program didn't start or stopped early (exit code $code)"
      tail -5 "$LOG"
    else
      echo "$t: NO TESTS RUN${REGEX:+: no test matches -R '$REGEX'}"
    fi
    status=1
  fi
done
if [[ ${#TARGETS[@]} -eq 0 ]]; then
  ctest --test-dir "$BUILD_DIR" --no-tests=error -R "$REGEX" -j"$(nproc)" --output-on-failure >"$LOG" 2>&1 || status=1
  grep -E 'tests passed|\(Failed\)|No tests were found' "$LOG" | head -40
fi
exit $status
