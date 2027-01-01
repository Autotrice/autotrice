#!/usr/bin/env python3
"""The commit status "Tests passed": a full local test run instead of the one on GitHub, and what CI needs for it.

For a PR into develop, from a checkout of its head merged with the newest develop:

  full_suite.py run --pr 123 --by NAME [--build-dir build] [-- COMMAND]
      announce, build and test, report. If it can't report a result, GitHub starts its own run again.
      COMMAND replaces the build and test commands. It has to run with SIM_SUITE3=1 and write CTest's results to
      <build-dir>/full-suite.xml.
  full_suite.py announce --pr 123 --by NAME    say that a local run is coming and cancel the runs on GitHub
  full_suite.py report --pr 123                check the finished local run and set the status green or red
  full_suite.py release --pr 123               give up: GitHub starts its run again

Exit codes: 0 passed, 1 tests failed, 2 refused or unfinished.

Used by .github/workflows/server-tests.yml (gate, conclude) and server-tests-sweep.yml (sweep). A PR into main never
gets this status, and nothing here skips or cancels its run.
"""

import argparse
import collections
import json
import os
import re
import signal
import subprocess
import sys
import time
import xml.etree.ElementTree as ET
from datetime import datetime
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / ".ci"))
import server_test_shards as shards  # noqa: E402

CONTEXT = "Tests passed"
CHECK = "Headless server tests"  # the result job's name everywhere but on PRs into develop
API = "repos/{owner}/{repo}"  # gh fills these in
RUNS = f"{API}/actions/workflows/server-tests.yml/runs"
EXPIRES = 90 * 60
MAX_BASE_AGE = 3 * 60 * 60  # how long ago the develop commit under test may have been replaced by a newer one
LOCAL = re.compile(r"local tests by ([\w ./-]{1,40}?)(?::|$)")
WAITING = "GitHub has to start its run again; if nothing happens, close and reopen the PR"
RESTARTED = "GitHub started its run again"
RESULTS = "full-suite.xml"
REVERTS = re.compile(r"^This reverts commit ([0-9a-f]{40})\b", re.MULTILINE)  # the line `git revert` writes
PURE_REVERT = "a pure revert of "

PULLS = """query($owner: String!, $name: String!, $endCursor: String) {
  repository(owner: $owner, name: $name) {
    pullRequests(states: OPEN, baseRefName: "develop", first: 100, after: $endCursor) {
      pageInfo { hasNextPage endCursor }
      nodes { number isDraft mergeable headRefOid commits(last: 1) { nodes { commit {
        oid status { context(name: "Tests passed") { state description createdAt } } } } } }
    }
  }
}"""


class Refused(Exception):
    """There is no result that could count."""


def gh(*args):
    done = subprocess.run(["gh", *args], stdin=subprocess.DEVNULL, capture_output=True, text=True)
    if done.returncode:
        raise RuntimeError(f"gh {args[0]} {args[1]}: {done.stderr.strip()}")
    return done.stdout


def api(path, *options):
    return json.loads(gh("api", f"{API}/{path}" if not path.startswith(API) else path, *options) or "null")


def git(*args):
    return subprocess.run(["git", *args], check=True, capture_output=True, text=True).stdout.strip()


def seconds(timestamp):
    return datetime.fromisoformat(timestamp).timestamp()


# --- The status ------------------------------------------------------------------------------------------------


def statuses(sha):
    """Every "Tests passed" of a commit, newest first."""
    return [s for s in api(f"commits/{sha}/statuses?per_page=100") if s["context"] == CONTEXT]


def set_status(sha, state, description, url=""):
    print(f"{sha[:10]}: {CONTEXT} = {state} ({description})")
    link = ["-f", f"target_url={url}"] if url else []
    gh("api", f"{API}/statuses/{sha}", "-f", f"state={state}", "-f", f"context={CONTEXT}",
       "-f", f"description={description[:140]}", *link)  # fmt: skip


def announcer(status):
    """Who announced a local run with this status, if it is an announcement."""
    match = LOCAL.match((status or {}).get("description") or "")
    return match[1] if match and status["state"].lower() == "pending" else None


def is_live(status):
    return announcer(status) is not None and time.time() - seconds(status["created_at"]) < EXPIRES


# --- Runs on GitHub --------------------------------------------------------------------------------------------


def run_pr(run):
    """The PR into develop that a run belongs to. The number comes from `run-name` in server-tests.yml."""
    match = re.match(r"#(\d+) into develop: ", run["display_title"])
    return int(match[1]) if match and run["event"] == "pull_request" else None


def runs_of(sha, number):
    found = api(f"{RUNS}?event=pull_request&head_sha={sha}&per_page=100")["workflow_runs"]
    return sorted((r for r in found if run_pr(r) == number), key=lambda r: r["id"], reverse=True)


def cancel(run, why):
    print(f"Cancelling run {run['id']}: {why}")
    try:
        gh("api", "-X", "POST", f"{API}/actions/runs/{run['id']}/cancel")
    except RuntimeError as error:  # it may just have finished
        print(f"  not cancelled: {error}")


def cancel_runs(sha, number, why):
    for run in runs_of(sha, number):
        if run["status"] != "completed":
            cancel(run, why)


def newest_run(number, branch):
    """The PR's newest run that isn't one of a draft. Those are skipped, also when they run again."""
    found = api(RUNS, "--method", "GET", "-f", "event=pull_request", "-f", f"branch={branch}", "-f", "per_page=100")
    runs = [r for r in found["workflow_runs"] if run_pr(r) == number and r.get("conclusion") != "skipped"]
    return max(runs, key=lambda r: r["id"], default=None)


def rerun(run):
    try:
        gh("api", "-X", "POST", f"{API}/actions/runs/{run['id']}/rerun")
    except RuntimeError as error:
        print(f"::warning::Run {run['id']} did not start again: {error}")
        return False
    return True


def restart(sha, number, tries=13):
    """Runs the PR's newest run again, if it is for this commit and the PR still wants it.

    A re-run and not a new run, because it tests the merge with develop, and pull_request runs can't be made by hand.
    """
    branch = api(f"pulls/{number}")["head"]["ref"]
    for attempt in range(tries):
        if attempt:
            time.sleep(10)  # a cancelled run takes a moment to stop
        run = newest_run(number, branch)
        pr = api(f"pulls/{number}")  # last, so that as little as possible can happen between this and the re-run
        if pr["state"] != "open" or pr["base"]["ref"] != "develop" or pr["draft"] or pr["head"]["sha"] != sha:
            print(f"#{number} is closed, a draft or has a newer commit; not starting a run for {sha[:10]}.")
            return False
        if not run or run["status"] == "completed" or run["head_sha"] != sha:
            break
    if not run or run["status"] != "completed" or run["head_sha"] != sha:
        print(f"::warning::#{number}: no finished run for {sha[:10]} to start again; close and reopen the PR.")
        return False
    if not rerun(run):
        return False
    set_status(sha, "pending", RESTARTED, run["html_url"])

    # A commit pushed just now has a run of its own. The re-run is in another concurrency group and its gate stops it,
    # so it shouldn't do any harm. If the new run was cancelled all the same, nobody else would start it again.
    pr = api(f"pulls/{number}")
    if pr["head"]["sha"] == sha:
        return True
    cancel(run, f"#{number} has a newer commit")
    for _ in range(4):
        time.sleep(10)
        newer = newest_run(number, branch)
        if newer["status"] == "completed":
            break
    if newer["head_sha"] == pr["head"]["sha"] and newer.get("conclusion") == "cancelled":
        if pr["state"] == "open" and not pr["draft"] and not statuses(newer["head_sha"]):
            rerun(newer)
    return False


def give_up(sha, number):
    # First the status: as long as it is an announcement, the new run would skip its tests. If the run can't be
    # started now, the next sweep sees WAITING and tries again. It doesn't set it again: GitHub takes only 1,000
    # statuses for a commit.
    last = next(iter(statuses(sha)), None)
    if not last or (last["state"], last["description"]) != ("pending", WAITING):
        set_status(sha, "pending", WAITING)
    restart(sha, number)


# --- The local run ---------------------------------------------------------------------------------------------


def pull(number):
    pr = api(f"pulls/{number}")
    if pr["state"] != "open" or pr["base"]["ref"] != "develop":
        raise Refused(f"#{number} isn't an open PR into develop; only the run on GitHub counts for other branches")
    return pr


def tested_base(number, head):
    """The develop commit that the checkout merges the PR's head with. Refuses any other tree."""
    git("fetch", "-q", "origin", "+refs/heads/develop:refs/remotes/origin/develop", f"refs/pull/{number}/head")
    if git("status", "--porcelain"):
        raise Refused("the checkout has changes or files that aren't committed")
    commit, *parents = git("rev-list", "--parents", "-n1", "HEAD").split()
    if commit == head:
        base = git("merge-base", head, "origin/develop")
    elif len(parents) == 2 and head in parents:
        base = parents[1 - parents.index(head)]
    else:
        raise Refused(f"HEAD isn't #{number}'s head {head[:10]} merged with develop (did the PR get new commits?)")
    if git("merge-base", base, "origin/develop") != base:
        raise Refused(f"{base[:10]} isn't a commit on develop")
    if commit != head and git("rev-parse", "HEAD^{tree}") != git("merge-tree", "--write-tree", base, head):
        raise Refused("the merge commit has changes that are in neither the PR nor develop")
    newer = git("rev-list", "--first-parent", "--reverse", "--format=%ct", f"{base}..origin/develop").split("\n")
    if len(newer) > 1 and time.time() - int(newer[1]) > MAX_BASE_AGE:
        raise Refused(f"{base[:10]} is an old develop commit; merge the newest one and test that")
    return base


def check_build(build_dir):
    cache = Path(build_dir) / "CMakeCache.txt"
    if not cache.exists():
        raise Refused(f"{build_dir} isn't configured; tools/claude/check.sh prints the command")
    values = dict(re.findall(r"^(\w+):\w+=(.*)$", cache.read_text(), re.M))
    if Path(values["CMAKE_HOME_DIRECTORY"]).resolve() != Path(git("rev-parse", "--show-toplevel")).resolve():
        raise Refused(f"{build_dir} builds another checkout")
    for option in ("TEST", "WITH_SERVER"):
        if values.get(option, "").upper() not in ("1", "ON", "TRUE", "YES"):
            raise Refused(f"{build_dir} is configured without {option}")


def read_results(build_dir, since):
    """Passes, skips and failures of a complete CTest run that started after `since`."""
    path = Path(build_dir) / RESULTS
    if not path.exists() or path.stat().st_mtime < since:
        raise Refused(f"there are no results from after the announcement in {path}")
    # The last part of the build has to be done already. If it isn't, this builds it and the results don't count.
    build = subprocess.run(["ninja", "-C", str(build_dir)], capture_output=True, text=True)
    if build.returncode or "ninja: no work to do." not in build.stdout:
        raise Refused("the build wasn't complete and up to date when the tests ran")

    tests = shards.list_tests(str(build_dir))
    programs = {Path(t["command"][0]) for t in tests if t.get("command")}
    if any(p.exists() and p.stat().st_mtime > path.stat().st_mtime for p in programs):
        raise Refused("test programs were built again after the tests ran")
    known = collections.Counter(t["name"] for t in tests)
    unbuilt = sorted(name for name in known if name.endswith(shards.NOT_BUILT))
    if unbuilt:
        raise Refused(f"{len(unbuilt)} test programs weren't built, such as {unbuilt[0]}")
    wanted = collections.Counter(t["name"] for t in shards.list_tests(str(build_dir), "-LE", "bench"))
    ran, failed, skipped = collections.Counter(), [], []
    for case in ET.parse(path).getroot().iter("testcase"):
        name, status, note = case.get("name"), case.get("status"), case.find("skipped")
        if status == "fail":
            failed.append(name)
        elif status != "run":
            # A test that skips itself did run, and one that its source disables never does. One without a program
            # should have run but didn't.
            if status != "disabled" and (note is None or not note.get("message", "").startswith("SKIP_")):
                continue
            skipped.append(name)
        ran[name] += 1
    if wanted - ran:
        raise Refused(f"{sum((wanted - ran).values())} tests didn't run, such as {min(wanted - ran)}")
    if ran - known or not ran:
        raise Refused("the results aren't from this build")
    missing_gate = [part for part in shards.GATE_TESTS if not any(part in name for name in ran)]
    skipped_gate = sorted(name for name in skipped if shards.in_gate(name))
    if missing_gate or skipped_gate:
        details = []
        if missing_gate:
            details.append(f"missing {', '.join(missing_gate)}")
        if skipped_gate:
            details.append(f"skipped {', '.join(skipped_gate)}")
        raise Refused(f"the sim gate didn't run ({'; '.join(details)})")
    return ran, failed, skipped


def announce(number, by, head=None):
    if not LOCAL.fullmatch(f"local tests by {by}"):
        raise Refused("--by takes at most 40 letters, digits, spaces and . / _ -")
    sha = pull(number)["head"]["sha"]
    if head and head != sha:
        raise Refused(f"#{number} got new commits just now")
    last = next(iter(statuses(sha)), None)
    if last and last["state"] == "success":
        raise Refused(f"{sha[:10]} has passed already: {last['description']}")
    if is_live(last) and announcer(last) != by:
        raise Refused(f"{announcer(last)} is testing {sha[:10]} already")
    set_status(sha, "pending", f"local tests by {by}")
    cancel_runs(sha, number, f"local tests by {by}")
    return sha


def report(number, build_dir, exit_code=0):
    head = pull(number)["head"]["sha"]
    history = statuses(head)
    announced = next((s for s in history if announcer(s)), None)
    if not announced or history[0]["state"] != "pending":
        raise Refused(f"no local run is announced for {head[:10]}, the head of #{number}, or it has a result already")
    base = tested_base(number, head)
    check_build(build_dir)
    started = seconds(announced["created_at"])
    ran, failed, skipped = read_results(build_dir, started)
    if exit_code and not failed:
        raise Refused(f"every test passed, but the test command ended with exit code {exit_code}")
    if pull(number)["head"]["sha"] != head:
        raise Refused(f"#{number} got new commits in the meantime")

    total, minutes = sum(ran.values()), round((time.time() - started) / 60)
    result = f"{len(failed)} of {total} tests failed" if failed else f"{total} tests passed, {len(skipped)} skipped"
    set_status(head, "failure" if failed else "success",
               f"local tests by {announcer(announced)}: {result}, on develop {base[:10]}, {minutes} min")  # fmt: skip
    for name in sorted(failed)[:40]:
        print(f"  failed: {name}")
    cancel_runs(head, number, "the local run is finished")  # there is one if the announcement had expired
    return 1 if failed else 0


def release(number):
    pr = pull(number)
    if not announcer(next(iter(statuses(pr["head"]["sha"])), None)):
        raise Refused(f"no local run is announced for the head of #{number}")
    give_up(pr["head"]["sha"], number)


def build_and_test(build_dir, command):
    """Runs the test command; without one, builds everything and runs every test. Returns the exit code."""
    results, log = Path(build_dir) / RESULTS, Path(build_dir) / "full-suite.log"
    results.unlink(missing_ok=True)
    if command:
        return subprocess.run(command, timeout=EXPIRES).returncode
    jobs = [] if "CTEST_PARALLEL_LEVEL" in os.environ else ["-j", str(os.cpu_count())]
    steps = [
        ["cmake", "--build", str(build_dir)],
        ["ctest", "--test-dir", str(build_dir), "-LE", "bench", "--output-on-failure", *jobs,
         "--output-junit", str(results.resolve())],
    ]  # fmt: skip
    env = {**os.environ, "SIM_SUITE3": "1"}
    print(f"Building and testing; the output goes to {log}")
    deadline = time.time() + EXPIRES
    with open(log, "w") as output:
        for step in steps:
            left = deadline - time.time()
            step_env = env if step[0] == "ctest" else None
            code = subprocess.run(step, stdout=output, stderr=subprocess.STDOUT, timeout=left, env=step_env).returncode
            if code and step[0] == "cmake":
                raise Refused(f"the build failed; see {log}")
    return code


def run(number, by, build_dir, command):
    # Look for reasons to refuse before anything on GitHub is cancelled.
    head = pull(number)["head"]["sha"]
    tested_base(number, head)
    check_build(build_dir)
    tree = git("rev-parse", "HEAD")

    def stop(signum, _frame):
        raise KeyboardInterrupt(signal.Signals(signum).name)

    for signum in (signal.SIGTERM, signal.SIGHUP):
        signal.signal(signum, stop)
    try:
        announce(number, by, head)
        code = build_and_test(build_dir, command)
        if git("rev-parse", "HEAD") != tree:
            raise Refused("another commit was checked out during the run")
        return report(number, build_dir, code)
    except BaseException:
        # A new head has a run of its own, and a head with a result needs none.
        if pull(number)["head"]["sha"] == head and announcer(next(iter(statuses(head)), None)) == by:
            release(number)
        raise


# --- CI --------------------------------------------------------------------------------------------------------


def needs_tests():
    """Whether server-tests.yml has to build and test, and why."""
    if os.environ["GITHUB_EVENT_NAME"] == "schedule":
        checks = api(f"commits/{os.environ['GITHUB_SHA']}/check-runs", "--method", "GET", "-f", f"check_name={CHECK}")
        passed = [c for c in checks["check_runs"]
                  if c["app"]["slug"] == "github-actions" and c["conclusion"] == "success"]  # fmt: skip
        return (False, "this commit has passed already") if passed else (True, "nightly run")
    if os.environ["GITHUB_EVENT_NAME"] != "pull_request" or os.environ["GITHUB_BASE_REF"] != "develop":
        return True, "only the run on GitHub counts here"
    if int(os.environ["GITHUB_RUN_ATTEMPT"]) > 1:  # a first attempt is for the newest commit, or gets cancelled
        pr = api(f"pulls/{os.environ['PR_NUMBER']}")
        if pr["state"] != "open" or pr["head"]["sha"] != os.environ["HEAD_SHA"]:
            return False, "the PR is closed or has a newer commit"
    last = next(iter(statuses(os.environ["HEAD_SHA"])), None)
    if is_live(last) or (last and last["state"] == "success" and LOCAL.match(last["description"] or "")):
        return False, last["description"]
    reverted = pure_revert(os.environ["PR_NUMBER"], os.environ["HEAD_SHA"])
    if reverted:
        return False, f"{PURE_REVERT}{reverted[:10]}: develop is back to code that passed before it"
    return True, "no local run"


def changed(base, head):
    """The files that differ between two commits, with their old names, or None when GitHub can't list them all.

    Uses GitHub's three-dot compare (merge-base to head), so returns None unless `base` is an ancestor of `head`.
    """
    data = api(f"compare/{base}...{head}?per_page=100")
    if data.get("status") not in ("ahead", "identical"):
        return None
    files = data.get("files", [])
    if len(files) >= 300:
        return None
    return {name for f in files for name in (f["filename"], f.get("previous_filename")) if name}


def pure_revert(number, head):
    """The commit that the PR only reverts, or None.

    A pure revert is one commit made by `git revert` of a commit that is not itself a revert. It sits on the current
    tip of the base branch, changes only the reverted commit's files, and leaves the whole tree as it was before the
    reverted commit, so its code passed before.
    """
    commits = api(f"pulls/{number}/commits?per_page=100")
    if len(commits) != 1 or commits[0]["sha"] != head or len(commits[0]["parents"]) != 1:
        return None
    parent = commits[0]["parents"][0]["sha"]
    if parent != api(f"pulls/{number}")["base"]["sha"]:
        return None
    match = REVERTS.search(commits[0]["commit"]["message"])
    if not match:
        return None
    reverted = match[1]
    original = api(f"commits/{reverted}")
    if REVERTS.search(original.get("commit", {}).get("message", "")):
        return None  # reverting a revert brings the reverted code back, which never passed
    before = original["parents"]
    if len(before) != 1:
        return None
    change = changed(before[0]["sha"], reverted)
    revert = changed(parent, head)
    left = changed(before[0]["sha"], head)
    if not change or revert is None or left is None or not revert <= change or left:
        return None
    return reverted


def gate():
    try:
        wanted, why = needs_tests()
    except (RuntimeError, KeyError, ValueError) as error:
        wanted, why = True, f"could not find out whether they are needed: {error}"
    print(f"::notice::{'Running' if wanted else 'Not running'} the tests: {why}")
    if not wanted and why.startswith(PURE_REVERT):
        # The result job is skipped, so nothing else sets the status the PR waits for.
        run = f"{os.environ['GITHUB_REPOSITORY']}/actions/runs/{os.environ['GITHUB_RUN_ID']}"
        try:
            set_status(os.environ["HEAD_SHA"], "success", why, f"{os.environ['GITHUB_SERVER_URL']}/{run}")
        except (RuntimeError, KeyError, ValueError) as error:
            wanted = True  # no status could be set (a fork's token is read-only): run the tests
            print(f"::notice::Running the tests: could not set the status: {error}")
    with open(os.environ["GITHUB_OUTPUT"], "a") as output:
        output.write(f"run={str(wanted).lower()}\n")


def conclude():
    """Sets the status after a run on GitHub. The workflow doesn't get here when the run was cancelled."""
    sha, url = os.environ["HEAD_SHA"], os.environ["RUN_URL"]
    results = {job["result"] for job in json.loads(os.environ["NEEDS"]).values()}
    if os.environ["VERIFIED"] == "success" and results == {"success"}:
        set_status(sha, "success", "run on GitHub: every test passed", url)
    elif results & {"failure", "cancelled"} or results == {"success"}:  # GitHub cancels a job that hits its time limit
        if is_live(next(iter(statuses(sha)), None)):
            print("A local run is announced; it decides.")
        else:
            set_status(sha, "failure", "run on GitHub: failed or out of time", url)
    else:
        print(f"Not a complete run ({', '.join(sorted(results))}); the status stays as it is.")


def open_pulls():
    """The open PRs into develop by number, with the status of their heads."""
    pages = gh("api", "graphql", "--paginate", "-F", "owner={owner}", "-F", "name={repo}", "-f", f"query={PULLS}",
               "--jq", ".data.repository.pullRequests.nodes[]")  # fmt: skip
    found = {}
    for line in pages.splitlines():
        pr = json.loads(line)
        commit = pr["commits"]["nodes"][0]["commit"]
        status = (commit["status"] or {}).get("context") if commit["oid"] == pr["headRefOid"] else None
        pr["status"] = status and {**status, "created_at": status["createdAt"]}
        found[pr["number"]] = pr
    return found


def left_behind(status):
    """Whether a local run died without a result, or the run on GitHub could not be started again after one."""
    if announcer(status):
        return not is_live(status)
    return bool(status) and status["state"].lower() == "pending" and status["description"] == WAITING


def sweep(tries=7):
    """Stops runs that can't matter any more and restarts what a dead local run left.

    Two sweeps at once do no harm: GitHub refuses to cancel or re-run a run twice, and the status is read again first.
    """
    # The runs before the PRs: then a PR that isn't among the open ones was closed, not just opened.
    active = {}
    for status in ("queued", "in_progress", "pending", "waiting", "requested"):
        for item in api(f"{RUNS}?event=pull_request&status={status}&per_page=100")["workflow_runs"]:
            if run_pr(item):
                active[item["id"]] = item
    numbers = {run_pr(r) for r in active.values()}
    for attempt in range(tries):
        pulls = open_pulls()
        # Asking makes GitHub work out whether a PR still merges. That takes it a few seconds after each push.
        unknown = [n for n in numbers if n in pulls and pulls[n]["mergeable"] == "UNKNOWN"]
        if not unknown or attempt + 1 == tries:
            break
        time.sleep(10)
    for number in unknown:
        print(f"#{number}: GitHub doesn't know yet whether it merges; its run goes on until the next sweep.")

    for item in active.values():
        pr = pulls.get(run_pr(item))
        if not pr:
            cancel(item, f"#{run_pr(item)} is merged or closed")
        elif pr["mergeable"] == "CONFLICTING" and pr["headRefOid"] == item["head_sha"]:
            cancel(item, f"#{pr['number']} conflicts with develop and needs new commits")
        elif item["run_attempt"] > 1 and pr["headRefOid"] != item["head_sha"]:  # a push cancels only first attempts
            cancel(item, f"#{pr['number']} has a newer commit")

    failed = []
    for number, pr in pulls.items():
        if pr["isDraft"] or pr["mergeable"] == "CONFLICTING" or number in numbers or not left_behind(pr["status"]):
            continue
        sha = pr["headRefOid"]
        try:
            if left_behind(next(iter(statuses(sha)), None)):
                print(f"#{number}: the local run never reported, or its run is still to be started again")
                give_up(sha, number)
        except Exception as error:  # the other PRs still get their turn
            print(f"::error::#{number}: {error!r}")
            failed.append(f"#{number}")
    if failed:
        raise RuntimeError(f"could not restart {', '.join(failed)}")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    commands = parser.add_subparsers(dest="command", required=True)
    for name in ("run", "announce", "report", "release", "gate", "conclude", "sweep"):
        command = commands.add_parser(name)
        if name in ("run", "announce", "report", "release"):
            command.add_argument("--pr", type=int, required=True)
        if name in ("run", "announce"):
            command.add_argument("--by", required=True, help="who runs the tests")
        if name in ("run", "report"):
            command.add_argument("--build-dir", default="build")
        if name == "run":
            command.add_argument("test_command", nargs="*", metavar="COMMAND")
    args = parser.parse_args()
    try:
        if args.command == "run":
            return run(args.pr, args.by, args.build_dir, args.test_command)
        if args.command == "report":
            return report(args.pr, args.build_dir)
        if args.command == "announce":
            announce(args.pr, args.by)
        elif args.command == "release":
            release(args.pr)
        else:
            {"gate": gate, "conclude": conclude, "sweep": sweep}[args.command]()
    except (Refused, RuntimeError, subprocess.SubprocessError, KeyboardInterrupt) as error:
        print(f"{args.command}: {error or type(error).__name__}", file=sys.stderr)
        return 2
    return 0


if __name__ == "__main__":
    sys.exit(main())
