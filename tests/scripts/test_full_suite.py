"""Tests of tools/claude/full_suite.py with a stub of gh, real git repositories and, where installed, a real ctest.

Run with: python3 -m unittest discover -s tests/scripts -p test_full_suite.py
"""

import contextlib
import io
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import time
import unittest
from datetime import datetime, timezone
from pathlib import Path
from unittest import mock

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "tools", "claude"))
import full_suite as fs  # noqa: E402

SHA = "a" * 40


def ago(minutes):
    return datetime.fromtimestamp(time.time() - minutes * 60, timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")


class FakeGitHub:
    """Stands in for gh(): answers from memory and records what would have changed on GitHub."""

    def __init__(self):
        self.pulls, self.statuses, self.runs, self.checks = {}, {}, [], []
        self.pr_commits, self.commits, self.diffs = {}, {}, {}  # a PR's commits, commits by sha, files by "base...head"
        self.diff_statuses = {}  # optional compare status by "base...head", defaulting to "ahead"
        self.unknown_for = 0  # how many looks at the PRs it takes until GitHub knows whether they merge
        self.changes = []
        self.on_rerun = lambda: None  # what else happens on GitHub at that moment

    def pull(self, number=5, sha=SHA, base="develop", draft=False, mergeable="MERGEABLE", state="open",
             base_sha="d" * 40):  # fmt: skip
        self.pulls[number] = {"number": number, "state": state, "draft": draft,
                              "base": {"ref": base, "sha": base_sha},
                              "head": {"sha": sha, "ref": f"branch-{number}"}, "mergeable": mergeable}  # fmt: skip

    def run(self, run_id, status="in_progress", number=5, sha=SHA, base="develop", event="pull_request",
            attempt=1):  # fmt: skip
        self.runs.append({"id": run_id, "status": status, "event": event, "head_sha": sha, "html_url": f"url/{run_id}",
                          "run_attempt": attempt, "branch": f"branch-{number}",
                          "display_title": f"#{number} into {base}: a title"})  # fmt: skip

    def status(self, state, description, minutes=0, sha=SHA):
        self.statuses.setdefault(sha, []).insert(
            0, {"context": fs.CONTEXT, "state": state, "description": description, "created_at": ago(minutes)}
        )

    def __call__(self, *args):
        assert args[0] == "api"
        path = next(a for a in args[1:] if a.startswith("repos/") or a == "graphql")
        fields = dict(a.split("=", 1) for a in args if "=" in a and not a.startswith("repos/"))
        tail = path.removeprefix(fs.API + "/")
        if path == "graphql":
            return self.graphql()
        if tail.startswith("statuses/"):
            self.changes.append(("status", fields["state"], fields["description"]))
            self.status(fields["state"], fields["description"], sha=tail.split("/")[1])
        elif tail.endswith("/cancel") or tail.endswith("/rerun"):
            _, _, run_id, verb = tail.split("/")
            self.changes.append((verb, int(run_id)))
            run = next(r for r in self.runs if r["id"] == int(run_id))
            run["status"] = "completed" if verb == "cancel" else "queued"
            if verb == "rerun":
                self.on_rerun()
        elif tail.startswith("pulls/") and "/commits" in tail:
            return json.dumps(self.pr_commits.get(int(tail.split("/")[1]), []))
        elif tail.startswith("pulls/"):
            return json.dumps(self.pulls[int(tail.split("/")[1])])
        elif tail.startswith("commits/") and "/" not in tail.removeprefix("commits/"):
            return json.dumps(self.commits[tail.split("/")[1]])
        elif tail.startswith("compare/"):
            key = tail.removeprefix("compare/").split("?")[0]
            files = [f if isinstance(f, dict) else {"filename": f} for f in self.diffs.get(key, [])]
            return json.dumps({"status": self.diff_statuses.get(key, "ahead"), "files": files})
        elif "/check-runs" in tail:
            return json.dumps({"check_runs": self.checks})
        elif "/statuses" in tail:
            return json.dumps(self.statuses.get(tail.split("/")[1], []))
        elif tail.endswith("/runs") or "/runs?" in tail:
            query = dict(q.split("=") for q in tail.split("?")[1].split("&")) if "?" in tail else fields
            keys = {"head_sha", "status", "branch"} & set(query)
            found = [r for r in self.runs if all(r[k] == query[k] for k in keys)]
            return json.dumps({"workflow_runs": found})
        else:
            raise AssertionError(f"unexpected call: {args}")
        return ""

    def graphql(self):
        self.unknown_for -= 1
        lines = []
        for pr in self.pulls.values():
            if pr["state"] != "open" or pr["base"]["ref"] != "develop":
                continue
            sha = pr["head"]["sha"]
            last = next(iter(self.statuses.get(sha, [])), None)
            context = last and {"state": last["state"].upper(), "description": last["description"],
                                "createdAt": last["created_at"]}  # fmt: skip
            commit = {"oid": sha, "status": context and {"context": context}}
            mergeable = "UNKNOWN" if self.unknown_for >= 0 else pr["mergeable"]
            lines.append(json.dumps({"number": pr["number"], "isDraft": pr["draft"], "mergeable": mergeable,
                                     "headRefOid": sha, "commits": {"nodes": [{"commit": commit}]}}))  # fmt: skip
        return "\n".join(lines)


class Base(unittest.TestCase):
    def setUp(self):
        self.hub = FakeGitHub()
        for patch in (mock.patch.object(fs, "gh", self.hub), mock.patch.object(fs.time, "sleep")):
            patch.start()
            self.addCleanup(patch.stop)
        self.output = io.StringIO()
        redirect = contextlib.redirect_stdout(self.output)
        redirect.__enter__()
        self.addCleanup(redirect.__exit__, None, None, None)


class AnnounceTest(Base):
    def test_sets_pending_and_cancels_only_this_prs_unfinished_runs(self):
        self.hub.pull()
        self.hub.run(1, "completed")
        self.hub.run(2, "queued")
        self.hub.run(3, "in_progress")
        self.hub.run(4, "in_progress", base="main")
        self.hub.run(5, "in_progress", number=6)
        fs.announce(5, "me")
        self.assertEqual(self.hub.changes[0], ("status", "pending", "local tests by me"))
        self.assertCountEqual(self.hub.changes[1:], [("cancel", 2), ("cancel", 3)])

    def test_refuses_without_changing_anything(self):
        self.hub.pull(1, base="main")
        self.hub.pull(2, state="closed")
        self.hub.pull(3, sha="b" * 40)
        self.hub.status("pending", "local tests by other", 10, "b" * 40)
        self.hub.pull(4, sha="c" * 40)
        self.hub.status("success", "run on GitHub: every test passed", 10, "c" * 40)
        self.hub.pull(5)
        for number, by in ((1, "me"), (2, "me"), (3, "me"), (4, "me"), (5, "me: 1 tests passed"), (5, "")):
            with self.subTest(number=number, by=by), self.assertRaises(fs.Refused):
                fs.announce(number, by)
        self.assertEqual(self.hub.changes, [])

    def test_takes_over_an_expired_announcement(self):
        self.hub.pull()
        self.hub.status("pending", "local tests by other", 91)
        fs.announce(5, "me")
        self.assertEqual(self.hub.changes, [("status", "pending", "local tests by me")])


class ReleaseTest(Base):
    def test_ends_the_announcement_before_it_restarts_the_newest_run(self):
        self.hub.pull()
        self.hub.run(1, "completed")
        self.hub.run(2, "completed")
        self.hub.status("pending", "local tests by me")
        fs.release(5)
        self.assertEqual(self.hub.changes, [("status", "pending", fs.WAITING), ("rerun", 2),
                                            ("status", "pending", fs.RESTARTED)])  # fmt: skip

    def test_leaves_it_to_the_sweep_when_the_run_does_not_stop(self):
        self.hub.pull()
        self.hub.run(1, "in_progress")
        self.hub.status("pending", "local tests by me")
        fs.release(5)
        self.assertEqual(self.hub.changes, [("status", "pending", fs.WAITING)])

    def new_commit(self, status="in_progress", conclusion=None):
        self.hub.pull(sha="b" * 40)
        if not any(r["id"] == 9 for r in self.hub.runs):
            self.hub.run(9, status, sha="b" * 40)
            self.hub.runs[-1]["conclusion"] = conclusion

    def test_no_restart_when_a_commit_came_in_while_waiting(self):
        self.hub.pull()
        self.hub.run(1, "in_progress")
        self.hub.status("pending", "local tests by me")
        with mock.patch.object(fs.time, "sleep", lambda _: self.new_commit()):
            fs.release(5)
        self.assertEqual(self.hub.changes, [("status", "pending", fs.WAITING)])

    def test_no_restart_when_there_is_a_newer_run(self):
        self.hub.pull()  # as if GitHub still named the old head
        self.hub.run(1, "completed")
        self.hub.run(9, "in_progress", sha="b" * 40)
        self.assertFalse(fs.restart(SHA, 5))
        self.assertEqual(self.hub.changes, [])

    def test_commit_during_the_restart_keeps_its_own_run(self):
        self.hub.pull()
        self.hub.run(1, "completed")
        self.hub.on_rerun = self.new_commit
        self.assertFalse(fs.restart(SHA, 5))
        self.assertEqual([c for c in self.hub.changes if c[0] != "status"], [("rerun", 1), ("cancel", 1)])

    def test_commit_during_the_restart_gets_its_run_back_if_it_was_cancelled(self):
        self.hub.pull()
        self.hub.run(1, "completed")
        self.hub.on_rerun = lambda: self.new_commit("completed", "cancelled")
        self.assertFalse(fs.restart(SHA, 5))
        self.assertEqual([c for c in self.hub.changes if c[0] != "status"], [("rerun", 1), ("cancel", 1), ("rerun", 9)])

    def test_restart_ignores_the_skipped_run_of_the_draft(self):
        self.hub.pull()
        self.hub.run(1, "completed")
        self.hub.run(2, "completed")  # `opened` as a draft, but queued after `ready_for_review`
        self.hub.runs[-1]["conclusion"] = "skipped"
        self.assertTrue(fs.restart(SHA, 5))
        self.assertEqual(self.hub.changes[0], ("rerun", 1))

    def test_draft_is_not_restarted(self):
        self.hub.pull(draft=True)
        self.hub.run(1, "completed")
        self.hub.status("pending", "local tests by me")
        fs.release(5)
        self.assertEqual(self.hub.changes, [("status", "pending", fs.WAITING)])


class ConcurrencyTest(unittest.TestCase):
    """Runs in the same group cancel each other. Works out the group in server-tests.yml for the events of a PR."""

    WORKFLOW = Path(__file__).resolve().parents[2] / ".github" / "workflows" / "server-tests.yml"

    def group(self, action, draft=False, run_id=1, attempt=1, base="develop"):
        text = self.WORKFLOW.read_text().split("\nconcurrency:")[1].split("group: >-")[1].split("cancel-in-progress")[0]
        values = {"github.workflow": "Server Tests", "github.ref": "refs/pull/5/merge", "github.base_ref": base,
                  "github.run_attempt": attempt, "github.run_id": run_id, "github.event.action": action,
                  "github.event.pull_request.draft": draft}  # fmt: skip

        def work_out(match):
            code = match[1].replace("&&", " and ").replace("||", " or ")
            code = re.sub(r"github\.[\w.]+", lambda name: repr(values[name[0]]), code)
            return str(eval(" ".join(code.split()), {"format": str.format}))

        return re.sub(r"\$\{\{(.*?)\}\}", work_out, " ".join(text.split()))

    def test_a_push_to_a_ready_pr_cancels_the_older_run(self):
        ready = self.group("ready_for_review", run_id=1)
        self.assertEqual(ready, "Server Tests @ refs/pull/5/merge")
        self.assertEqual(ready, self.group("synchronize", run_id=2))

    def test_the_skipped_run_of_a_draft_cancels_nothing(self):
        for base in ("develop", "main"):
            for action in ("opened", "synchronize", "reopened"):
                with self.subTest(action=action, base=base):
                    self.assertNotEqual(self.group(action, draft=True, run_id=2, base=base),
                                        self.group("ready_for_review", base=base))  # fmt: skip

    def test_going_back_to_draft_cancels_the_run(self):
        self.assertEqual(self.group("converted_to_draft", draft=True, run_id=2), self.group("synchronize"))
        types = re.search(r"types: \[(.*)\]", self.WORKFLOW.read_text())[1].split(", ")
        self.assertIn("converted_to_draft", types)

    def test_a_rerun_cancels_nothing(self):
        self.assertNotEqual(self.group("synchronize", attempt=2), self.group("synchronize", run_id=2))


class GateTest(Base):
    def gate(self, event="pull_request", base="develop", attempt=1):
        with tempfile.TemporaryDirectory() as folder:
            output = os.path.join(folder, "output")
            env = {"GITHUB_EVENT_NAME": event, "GITHUB_BASE_REF": base, "GITHUB_SHA": SHA, "HEAD_SHA": SHA,
                   "PR_NUMBER": "5", "GITHUB_RUN_ATTEMPT": str(attempt), "GITHUB_OUTPUT": output}  # fmt: skip
            with mock.patch.dict(os.environ, env):
                fs.gate()
            return Path(output).read_text()

    def test_rerun_of_an_old_commit_is_not_tested(self):
        self.hub.pull(sha="b" * 40)
        self.assertEqual(self.gate(attempt=2), "run=false\n")
        self.assertEqual(self.gate(attempt=2, base="main"), "run=true\n")
        self.assertEqual(self.gate(), "run=true\n")
        self.hub.pull()
        self.assertEqual(self.gate(attempt=2), "run=true\n")

    def test_what_skips_the_tests(self):
        self.hub.pull()
        cases = [
            (None, "true"),
            (("pending", "local tests by me", 89), "false"),
            (("pending", "local tests by me", 91), "true"),
            (("success", "local tests by me: 9 tests passed", 500), "false"),
            (("failure", "local tests by me: 1 of 9 tests failed", 1), "true"),
            (("pending", fs.WAITING, 1), "true"),
            (("pending", fs.RESTARTED, 1), "true"),
            (("success", "run on GitHub: every test passed", 1), "true"),
        ]
        for status, expected in cases:
            with self.subTest(status=status):
                self.hub.statuses.clear()
                if status:
                    self.hub.status(*status)
                self.assertEqual(self.gate(), f"run={expected}\n")

    def test_main_is_always_tested(self):
        self.hub.status("success", "local tests by me: 9 tests passed")
        self.assertEqual(self.gate(base="main"), "run=true\n")
        self.assertEqual(self.gate("push", ""), "run=true\n")
        self.assertEqual(self.gate("workflow_dispatch", ""), "run=true\n")

    def test_nightly_runs_only_on_a_commit_that_has_not_passed(self):
        self.assertEqual(self.gate("schedule", ""), "run=true\n")
        self.hub.checks = [{"app": {"slug": "github-actions"}, "conclusion": "failure"}]
        self.assertEqual(self.gate("schedule", ""), "run=true\n")
        self.hub.checks.append({"app": {"slug": "github-actions"}, "conclusion": "success"})
        self.assertEqual(self.gate("schedule", ""), "run=false\n")

    def test_tests_run_when_github_does_not_answer(self):
        with mock.patch.object(fs, "gh", side_effect=RuntimeError("503")):
            self.assertEqual(self.gate(), "run=true\n")


class RevertGateTest(Base):
    REVERTED, BEFORE, BASE = "c" * 40, "p" * 40, "d" * 40

    def revert(self, message=None, parents=1, files=("a.cpp", "b_test.cpp"), reverted_files=("a.cpp", "b_test.cpp"),
               left=(), reverted_message="", base_sha=BASE, diff_statuses=None):  # fmt: skip
        self.hub.pull(base_sha=base_sha)
        message = message or f'Revert "x"\n\nThis reverts commit {self.REVERTED}.'
        self.hub.pr_commits[5] = [{"sha": SHA, "commit": {"message": message}, "parents": [{"sha": self.BASE}]}]
        self.hub.commits[self.REVERTED] = {"parents": [{"sha": self.BEFORE}] * parents, "commit": {"message": reverted_message}}
        self.hub.diffs = {f"{self.BEFORE}...{self.REVERTED}": reverted_files, f"{self.BASE}...{SHA}": files,
                          f"{self.BEFORE}...{SHA}": left}  # fmt: skip
        self.hub.diff_statuses = dict(diff_statuses or {})

    def gate(self, *args, **kwargs):
        env = {"GITHUB_SERVER_URL": "https://github.com", "GITHUB_REPOSITORY": "o/r", "GITHUB_RUN_ID": "7"}
        with mock.patch.dict(os.environ, env):
            return GateTest.gate(self, *args, **kwargs)

    def test_a_pure_revert_passes_without_tests(self):
        self.revert()
        self.assertEqual(self.gate(), "run=false\n")
        self.assertEqual(self.hub.changes, [("status", "success", f"{fs.PURE_REVERT}cccccccccc: develop is back to "
                                                                  "code that passed before it")])  # fmt: skip

    def test_a_pure_revert_of_a_rename_passes_without_tests(self):
        self.revert(
            reverted_files=({"filename": "new.cpp", "previous_filename": "old.cpp"},),
            files=({"filename": "old.cpp", "previous_filename": "new.cpp"},),
        )
        self.assertEqual(self.gate(), "run=false\n")
        self.assertEqual(self.hub.changes[0][1], "success")

    def test_anything_else_is_tested(self):
        many = tuple(f"f{i}.cpp" for i in range(300))
        cases = {
            "not made by git revert": {"message": 'Revert "x"'},
            "reverts a merge": {"parents": 2},
            "branched from an older develop": {"base_sha": "f" * 40},
            "changes another file": {"files": ("a.cpp", "c.cpp")},
            "rename touches another previous_filename": {
                "reverted_files": ({"filename": "new.cpp", "previous_filename": "old.cpp"},),
                "files": ({"filename": "old.cpp", "previous_filename": "other.cpp"},),
            },
            "leaves a file changed": {"left": ("a.cpp",)},
            "develop moved on elsewhere": {"left": ("unrelated.cpp",)},
            "reverts a revert": {"reverted_message": 'Revert "y"\n\nThis reverts commit ' + "a" * 40 + "."},
            "300+ files in reverted commit": {"reverted_files": many},
            "300+ files in revert": {"files": many},
            "300+ files left differing": {"left": many},
            "left compare is diverged": {"diff_statuses": {f"{self.BEFORE}...{SHA}": "diverged"}},
            "left compare is behind": {"diff_statuses": {f"{self.BEFORE}...{SHA}": "behind"}},
        }
        for name, case in cases.items():
            with self.subTest(name):
                self.hub.changes.clear()
                self.revert(**case)
                self.assertEqual(self.gate(), "run=true\n")
                self.assertEqual(self.hub.changes, [])

    def test_runs_tests_when_setting_status_fails(self):
        self.revert()
        with mock.patch.object(fs, "set_status", side_effect=RuntimeError("403")):
            self.assertEqual(self.gate(), "run=true\n")
        self.assertEqual(self.hub.changes, [])

    def test_a_second_commit_is_tested(self):
        self.revert()
        self.hub.pr_commits[5].append({"sha": "e" * 40, "commit": {"message": ""}, "parents": [{"sha": SHA}]})
        self.assertEqual(self.gate(), "run=true\n")

    def test_main_is_tested(self):
        self.revert()
        self.assertEqual(self.gate(base="main"), "run=true\n")


class ConcludeTest(Base):
    def conclude(self, verified, **results):
        needs = {job: {"result": result} for job, result in results.items()}
        env = {"HEAD_SHA": SHA, "RUN_URL": "url", "NEEDS": json.dumps(needs), "VERIFIED": verified}
        with mock.patch.dict(os.environ, env):
            fs.conclude()
        return [change[1] for change in self.hub.changes]

    def test_green_only_after_a_complete_pass(self):
        self.assertEqual(self.conclude("success", gate="success", libraries="success", shards="success"), ["success"])

    def test_red(self):
        self.assertEqual(self.conclude("failure", gate="success", libraries="failure", shards="skipped"), ["failure"])

    def test_red_when_a_test_is_missing(self):
        self.assertEqual(self.conclude("failure", gate="success", libraries="success", shards="success"), ["failure"])

    def test_red_when_a_job_ran_out_of_time(self):
        self.assertEqual(self.conclude("failure", gate="success", libraries="success", shards="cancelled"), ["failure"])

    def test_skipped_or_partial_changes_nothing(self):
        self.assertEqual(self.conclude("skipped", gate="success", libraries="skipped", shards="skipped"), [])
        self.assertEqual(self.conclude("success", gate="success", libraries="success", shards="skipped"), [])

    def test_failure_does_not_replace_an_announcement(self):
        self.hub.status("pending", "local tests by me", 5)
        self.assertEqual(self.conclude("failure", gate="success", libraries="success", shards="failure"), [])


class SweepTest(Base):
    def test_cancels_merged_and_conflicting_only(self):
        self.hub.pull(1, state="closed")
        self.hub.pull(2, sha="b" * 40, mergeable="CONFLICTING")
        self.hub.pull(3, sha="c" * 40)
        self.hub.pull(4, sha="d" * 40, base="main")
        self.hub.pull(6, sha="e" * 40, mergeable="CONFLICTING")
        self.hub.run(1, "queued", 1)
        self.hub.run(2, "in_progress", 2, "b" * 40)
        self.hub.run(3, "in_progress", 3, "c" * 40)
        self.hub.run(4, "in_progress", 4, "d" * 40, base="main")
        self.hub.run(5, "in_progress", 1, event="push")  # a commit on main with a misleading title
        self.hub.run(6, "queued", 6, "f" * 40)  # the PR has a newer head: the push cancels this one
        self.hub.run(7, "queued", 6, "f" * 40, attempt=2)  # but not a re-run
        fs.sweep()
        self.assertCountEqual(self.hub.changes, [("cancel", 1), ("cancel", 2), ("cancel", 7)])

    def test_sets_the_waiting_status_only_once(self):
        self.hub.pull()  # without a run to start again
        self.hub.status("pending", "local tests by me", 91)
        for _ in range(3):
            fs.sweep()
        self.assertEqual(self.hub.changes, [("status", "pending", fs.WAITING)])

    def test_one_bad_pr_does_not_stop_the_sweep(self):
        for number, sha in ((1, "b" * 40), (2, "c" * 40)):
            self.hub.pull(number, sha)
            self.hub.run(number, "completed", number, sha)
            self.hub.status("pending", "local tests by me", 91, sha)
        set_status = fs.set_status

        def refuse_first(sha, *args):
            if sha == "b" * 40:
                raise RuntimeError("422")
            set_status(sha, *args)

        with mock.patch.object(fs, "set_status", refuse_first), self.assertRaisesRegex(RuntimeError, "restart #1$"):
            fs.sweep()
        self.assertEqual([c for c in self.hub.changes if c[0] == "rerun"], [("rerun", 2)])

    def test_reads_the_status_again_before_a_restart(self):
        self.hub.pull()
        self.hub.run(1, "completed")
        self.hub.status("pending", "local tests by me", 91)
        pulls = fs.open_pulls()
        self.hub.status("pending", fs.RESTARTED)  # another sweep was faster
        with mock.patch.object(fs, "open_pulls", lambda: pulls):
            fs.sweep()
        self.assertEqual(self.hub.changes, [])

    def test_waits_until_github_knows_whether_it_merges(self):
        self.hub.pull(mergeable="CONFLICTING")
        self.hub.run(1)
        self.hub.unknown_for = 3
        fs.sweep()
        self.assertEqual(self.hub.changes, [("cancel", 1)])

    def test_leaves_the_run_alone_when_github_never_knows(self):
        self.hub.pull(mergeable="CONFLICTING")
        self.hub.run(1)
        self.hub.unknown_for = 99
        fs.sweep()
        self.assertEqual(self.hub.changes, [])
        self.assertIn("doesn't know yet", self.output.getvalue())

    def test_restarts_expired_announcements_once(self):
        self.hub.pull()
        self.hub.run(1, "completed")
        self.hub.status("pending", "local tests by me", 91)
        fs.sweep()
        self.assertIn(("rerun", 1), self.hub.changes)
        self.hub.changes.clear()
        fs.sweep()
        self.hub.runs[0]["status"] = "completed"  # cancelled by hand, for example
        fs.sweep()
        self.assertEqual(self.hub.changes, [])

    def test_does_not_restart(self):
        for status, options in (
            (("pending", "local tests by me", 89), {}),
            (("pending", "local tests by me", 91), {"draft": True}),
            (("pending", "local tests by me", 91), {"mergeable": "CONFLICTING"}),
            (("failure", "local tests by me: 1 of 9 tests failed", 91), {}),
            (("success", "local tests by me: 9 tests passed", 91), {}),
        ):
            with self.subTest(status=status, options=options):
                self.hub.statuses.clear()
                self.hub.runs.clear()
                self.hub.pull(**options)
                self.hub.run(1, "completed")
                self.hub.status(*status)
                fs.sweep()
                self.assertEqual(self.hub.changes, [])


class Repository(Base):
    """An origin with develop and a PR, and a checkout of it."""

    def setUp(self):
        super().setUp()
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.origin, self.work = Path(folder.name) / "origin", Path(folder.name) / "work"
        env = {"GIT_CONFIG_GLOBAL": os.devnull, "GIT_CONFIG_SYSTEM": os.devnull, "GIT_AUTHOR_NAME": "t",
               "GIT_AUTHOR_EMAIL": "t@example.com", "GIT_COMMITTER_NAME": "t",
               "GIT_COMMITTER_EMAIL": "t@example.com"}  # fmt: skip
        patch = mock.patch.dict(os.environ, env)
        patch.start()
        self.addCleanup(patch.stop)
        self.addCleanup(os.chdir, os.getcwd())
        self.origin.mkdir()
        os.chdir(self.origin)
        fs.git("init", "-q", "-b", "develop")
        self.commit("base", ".gitignore", "build\n")
        fs.git("checkout", "-q", "-b", "pr")
        self.head = self.commit("pr", "pr.txt")
        fs.git("checkout", "-q", "develop")
        self.develop = self.commit("newer", "newer.txt")
        fs.git("update-ref", "refs/pull/5/head", self.head)
        subprocess.run(["git", "clone", "-q", str(self.origin), str(self.work)], check=True)
        os.chdir(self.work)
        self.hub.pull(sha=self.head)

    def commit(self, message, name, text="text\n", minutes=0):
        Path(name).write_text(text)
        fs.git("add", "-A")
        with mock.patch.dict(os.environ, {"GIT_COMMITTER_DATE": ago(minutes)}):
            fs.git("commit", "-q", "-m", message)
        return fs.git("rev-parse", "HEAD")

    def merge(self):
        fs.git("checkout", "-q", "--detach", self.develop)
        fs.git("merge", "-q", "--no-ff", "-m", "merge", self.head)


class TreeTest(Repository):
    def refused(self, reason):
        with self.assertRaisesRegex(fs.Refused, reason):
            fs.tested_base(5, self.head)

    def test_accepts_the_head_merged_with_develop(self):
        self.merge()
        self.assertEqual(fs.tested_base(5, self.head), self.develop)

    def test_accepts_a_head_that_contains_develop(self):
        self.merge()
        head = fs.git("rev-parse", "HEAD")
        self.assertEqual(fs.tested_base(5, head), self.develop)

    def test_refuses_develop_alone_and_a_moved_head(self):
        self.refused("isn't #5's head")
        self.merge()
        self.head = "b" * 40
        self.refused("isn't #5's head")

    def test_refuses_uncommitted_and_unknown_files(self):
        self.merge()
        Path("extra_test.cpp").write_text("")
        self.refused("aren't committed")

    def test_refuses_changes_hidden_in_the_merge(self):
        self.merge()
        Path("pr.txt").write_text("other\n")
        fs.git("commit", "-q", "-a", "--amend", "-m", "merge")
        self.refused("in neither")

    def test_refuses_a_merge_with_another_branch(self):
        fs.git("checkout", "-q", "--detach", self.develop)
        self.develop = self.commit("not on develop", "other.txt")
        self.merge()
        self.refused("isn't a commit on develop")

    def test_refuses_an_old_develop(self):
        self.merge()
        os.chdir(self.origin)
        self.commit("next", "next.txt", minutes=200)
        os.chdir(self.work)
        self.refused("old develop commit")


@unittest.skipUnless(shutil.which("ctest") and shutil.which("ninja"), "needs ctest and ninja")
class LocalRunTest(Repository):
    """The whole way, with a build of two copied files and tests that are shell commands."""

    TESTS = {"One": "true", "Two": "true", **{name: "true" for name in fs.shards.GATE_TESTS}}

    def setUp(self):
        super().setUp()
        self.merge()
        self.build = self.work / "build"
        self.build.mkdir()
        (self.build / "CMakeCache.txt").write_text(
            f"CMAKE_HOME_DIRECTORY:INTERNAL={self.work}\nTEST:BOOL=ON\nWITH_SERVER:BOOL=1\n"
            f"CMAKE_GENERATOR:INTERNAL=Ninja\nCMAKE_PROJECT_NAME:STATIC=test\n"
            f"CMAKE_MAKE_PROGRAM:FILEPATH={shutil.which('ninja')}\n"
        )
        (self.build / "build.ninja").write_text("rule cp\n  command = cp $in $out\nbuild out: cp ../pr.txt\n")
        self.write_tests(self.TESTS)
        self.hub.run(1, sha=self.head)
        self.command = ["sh", "-c", "ninja -C build && ctest --test-dir build --output-junit full-suite.xml"]

    def write_tests(self, tests, extra=""):
        lines = [f'add_test({name} /bin/sh -c "{command}")' for name, command in tests.items()]
        (self.build / "CTestTestfile.cmake").write_text("\n".join([*lines, extra]))

    def go(self, command=None):
        with mock.patch.object(subprocess, "run", self.quiet(subprocess.run)):
            return fs.run(5, "me", "build", command or self.command)

    @staticmethod
    def quiet(run):
        return lambda *a, **k: run(*a, **(k if {"stdout", "capture_output"} & set(k) else k | {"capture_output": True}))

    def refused(self, reason, command=None):
        """GitHub has to be asked to start again, and the status may never have been green."""
        with self.assertRaisesRegex(fs.Refused, reason):
            self.go(command)
        self.assertEqual(self.hub.changes[-2:], [("rerun", 1), ("status", "pending", fs.RESTARTED)])
        self.assertNotIn("success", [change[1] for change in self.hub.changes])

    def test_green(self):
        self.write_tests(self.TESTS, 'add_test(Skips /bin/sh -c "exit 7")\nadd_test(Off /bin/true)\n'
                   "set_tests_properties(Skips PROPERTIES SKIP_RETURN_CODE 7)\n"
                   "set_tests_properties(Off PROPERTIES DISABLED TRUE)")  # fmt: skip
        self.assertEqual(self.go(), 0)
        self.assertEqual(self.hub.changes[:2], [("status", "pending", "local tests by me"), ("cancel", 1)])
        self.assertEqual(self.hub.changes[2:], [("status", "success", "local tests by me: 7 tests passed, 2 skipped, "
                                                 f"on develop {self.develop[:10]}, 0 min")])  # fmt: skip

    def test_green_with_the_default_commands(self):
        self.assertEqual(fs.run(5, "me", "build", []), 0)
        self.assertIn("100% tests passed", (self.build / "full-suite.log").read_text())
        self.assertEqual(self.hub.changes[-1][:2], ("status", "success"))

    def test_default_commands_set_sim_suite3(self):
        self.write_tests({**self.TESTS, "Suite3ProbeUndoTierA": "test x$SIM_SUITE3 = x1"})
        with mock.patch.dict(os.environ, {}, clear=False):
            os.environ.pop("SIM_SUITE3", None)
            self.assertEqual(fs.run(5, "me", "build", []), 0)
        self.assertEqual(self.hub.changes[-1][:2], ("status", "success"))

    def test_red(self):
        self.write_tests({**self.TESTS, "Two": "false"})
        self.assertEqual(self.go(), 1)
        self.assertEqual(self.hub.changes[-1][:2], ("status", "failure"))
        self.assertIn("1 of 5 tests failed", self.hub.changes[-1][2])

    def test_refuses_an_unbuilt_program(self):
        self.write_tests(self.TESTS, f"add_test(thing{fs.shards.NOT_BUILT} /nonexistent/thing)")
        self.refused("weren't built")

    def test_refuses_a_missing_program(self):
        self.write_tests(self.TESTS, "add_test(Gone /nonexistent/thing)")
        self.refused("didn't run, such as Gone")

    def test_refuses_a_part_of_the_tests(self):
        self.refused("didn't run, such as Two", ["sh", "-c", self.command[2] + " -E Two"])

    def test_refuses_an_incomplete_build(self):
        self.refused("wasn't complete", ["ctest", "--test-dir", "build", "--output-junit", "full-suite.xml"])

    def test_refuses_a_program_that_was_built_after_the_tests(self):
        program = self.build / "program"
        program.write_text("#!/bin/sh\n")
        program.chmod(0o755)
        self.write_tests(self.TESTS, f"add_test(Program {program})")
        self.refused("built again", ["sh", "-c", self.command[2] + "; sleep 0.1; touch build/program"])

    def test_refuses_without_results(self):
        self.refused("no results", ["true"])

    def test_refuses_a_failed_command(self):
        self.refused("exit code 3", ["sh", "-c", self.command[2] + "; exit 3"])

    def test_refuses_without_the_sim_gate(self):
        self.write_tests({"One": "true"})
        self.refused("sim gate")

    def test_refuses_without_every_sim_gate_test(self):
        self.write_tests({"One": "true", fs.shards.GATE: "true"})
        self.refused(r"sim gate.*Suite3ProbeUndoTierA.*Suite3AdversarialTierA")

    def test_refuses_when_a_sim_gate_test_skips(self):
        self.write_tests(
            {**self.TESTS, "Suite3ProbeUndoTierA": "exit 7"},
            "set_tests_properties(Suite3ProbeUndoTierA PROPERTIES SKIP_RETURN_CODE 7)",
        )
        self.refused(r"sim gate.*skipped Suite3ProbeUndoTierA")

    def test_restarts_when_interrupted(self):
        with mock.patch.object(fs, "build_and_test", side_effect=KeyboardInterrupt):
            self.assertRaises(KeyboardInterrupt, self.go)
        self.assertIn(("rerun", 1), self.hub.changes)

    def test_moved_head_gets_no_status_and_no_restart(self):
        def push(*_args):
            self.hub.pull(sha="b" * 40)
            return 0

        with mock.patch.object(fs, "build_and_test", push), self.assertRaises(fs.Refused):
            self.go()
        self.assertEqual(self.hub.changes, [("status", "pending", "local tests by me"), ("cancel", 1)])

    def test_changes_nothing_when_the_checkout_is_wrong(self):
        fs.git("checkout", "-q", "--detach", self.develop)
        with self.assertRaises(fs.Refused):
            self.go()
        self.assertEqual(self.hub.changes, [])

    def test_report_needs_an_announcement(self):
        with self.assertRaisesRegex(fs.Refused, "no local run is announced"):
            fs.report(5, "build")


if __name__ == "__main__":
    unittest.main()
