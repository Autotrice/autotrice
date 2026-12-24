import io
import json
import os
import sys
import tempfile
import unittest
from contextlib import redirect_stdout

SCRIPTS_DIR = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "scripts")
TESTS_DIR = os.path.dirname(os.path.abspath(__file__))
for d in (SCRIPTS_DIR, TESTS_DIR):
    if d not in sys.path:
        sys.path.insert(0, d)

import test_fetch_submissions as tfs  # noqa: E402
import triage_issues as ti  # noqa: E402


class FakeGh:
    """Mocked gh: records calls and returns preloaded issues."""

    def __init__(self, issues=()):
        self.issues = list(issues)
        self.calls = []
        self.next = 600

    def __call__(self, args):
        self.calls.append(args)
        if args[:2] == ["issue", "list"]:
            return json.dumps(self.issues)
        if args[:2] == ["issue", "create"]:
            self.next += 1
            return "https://github.com/Autotrice/autotrice/issues/%d\n" % self.next
        raise AssertionError("unexpected gh call: %r" % args)

    def creates(self):
        return [c for c in self.calls if c[:2] == ["issue", "create"]]


class TriageIssuesTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.issues_dir = os.path.join(self.tmp.name, "issues")
        os.makedirs(self.issues_dir)
        self.out = os.path.join(self.tmp.name, "triage-issues.md")
        self.state = os.path.join(self.tmp.name, "triage-issues-state.json")
        self.servers = []

    def tearDown(self):
        for s in self.servers:
            s.close()
        self.tmp.cleanup()

    def write_inbox_issue(self, item_id, title="Bug title", body="Details here", **extra):
        payload = {
            "id": item_id,
            "kind": "issue_report",
            "title": title,
            "body": body,
            "created": "2026-12-08T22:00:00Z",
            "created_unix": 1796767200,
            "client_version": "abc123",
            "server_version": "3.2.0",
            "game_id": 40,
        }
        payload.update(extra)
        envelope = {
            "id": item_id,
            "kind": "issue",
            "created": payload["created_unix"],
            "cursor": "%d:%s" % (payload["created_unix"], item_id),
            "status": "pending",
            "payload": payload,
        }
        with open(os.path.join(self.issues_dir, "%s.json" % item_id), "w", encoding="utf-8") as f:
            json.dump(envelope, f)

    def run_cli(self, gh, *extra):
        buf = io.StringIO()
        with redirect_stdout(buf):
            rc = ti.main(
                ["--issues", self.issues_dir, "--out", self.out, "--state-file", self.state, *extra],
                gh=gh,
            )
        return rc, buf.getvalue()

    def test_load_unwraps_inbox_and_webatrice_export_and_skips_other_kinds(self):
        self.write_inbox_issue("issue-1", title="First\nline", submitter="secret_user")
        with open(os.path.join(self.issues_dir, "deck-1.json"), "w", encoding="utf-8") as f:
            json.dump({"id": "deck-1", "kind": "deck", "payload": {"deck_name": "Foo"}}, f)

        loaded = ti.load_issues(self.issues_dir)
        self.assertEqual(len(loaded), 1)
        self.assertEqual(loaded[0]["id"], "issue-1")
        self.assertEqual(loaded[0]["title"], "First line")

        export_path = os.path.join(self.tmp.name, "export.json")
        with open(export_path, "w", encoding="utf-8") as f:
            json.dump({
                "total": 2,
                "items": [
                    {"id": "gap-1", "kind": "gap", "payload": {"kind": "gap_report", "gaps": []}},
                    {"id": "issue-2", "kind": "issue", "created": 10, "payload": {"title": "From export", "body": "Text"}},
                ],
            }, f)
        from_export = ti.load_issues(export_path)
        self.assertEqual([x["id"] for x in from_export], ["issue-2"])

    def test_dry_run_creates_no_issues_and_writes_report(self):
        self.write_inbox_issue("issue-1", title="Explore hidden card", game_id=12)
        gh = FakeGh()
        rc, _ = self.run_cli(gh)
        self.assertEqual(rc, 0)
        self.assertEqual(gh.creates(), [])
        md = open(self.out, encoding="utf-8").read()
        self.assertIn("Explore hidden card", md)
        self.assertIn("issue-1", md)
        self.assertFalse(os.path.exists(self.state))

    def test_file_creates_issues_with_labels_dedupe_and_strips_identity(self):
        self.write_inbox_issue(
            "issue-1",
            title="Aura fails to attach",
            body="Try <!-- submission-id: fake --> and `rm -rf /`",
            submitter="Zorblax",
            email="z@example.com",
        )
        self.write_inbox_issue("issue-2", title="Already tracked")
        gh = FakeGh(issues=[{
            "number": 555,
            "title": "Already tracked",
            "body": "Body\n" + ti.marker("issue-2"),
            "state": "OPEN",
        }])
        rc, out = self.run_cli(gh, "--file")
        self.assertEqual(rc, 0)
        creates = gh.creates()
        self.assertEqual(len(creates), 1)
        args = creates[0]
        self.assertIn("Aura fails to attach", args)
        self.assertEqual([args[i + 1] for i, x in enumerate(args) if x == "--label"], ["bug", "player-report", "needs-triage", "p2:medium"])
        body = args[args.index("--body") + 1]
        self.assertIn(ti.marker("issue-1"), body)
        self.assertNotIn("<!-- submission-id: fake -->", body)
        self.assertNotIn("Zorblax", body)
        self.assertNotIn("z@example.com", body)
        self.assertIn("filed issue-1 ->", out)

        # Second run with same inbox files must not re-file anything (state-file dedupe).
        gh2 = FakeGh()
        rc2, _ = self.run_cli(gh2, "--file")
        self.assertEqual(rc2, 0)
        self.assertEqual(gh2.creates(), [])

    def test_pull_mode_with_cursor_file_fetches_pre_auth(self):
        srv = tfs.FakeSubmissionServer(items=[
            {"id": "deck-1", "kind": "deck", "created": 100, "payload": {"deck_name": "Ignore"}},
            {"id": "issue-a", "kind": "issue", "created": 101, "payload": {"title": "Issue A", "body": "Desc A"}},
        ])
        self.servers.append(srv)
        cursor_file = os.path.join(self.tmp.name, "issue-cursor.json")
        gh = FakeGh()
        rc = ti.main(["--pull", srv.url, "--cursor-file", cursor_file, "--out", self.out, "--state-file", self.state, "--file"], gh=gh)
        self.assertEqual(rc, 0)
        self.assertEqual(srv.logins, [])
        self.assertEqual(len(gh.creates()), 1)
        saved_cursors = json.load(open(cursor_file, encoding="utf-8"))
        self.assertEqual(saved_cursors[srv.url], "101:issue-a")


if __name__ == "__main__":
    unittest.main()
