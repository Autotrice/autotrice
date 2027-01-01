import os
import sys
import tempfile
import unittest
from unittest import mock

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "scripts"))
import sync_priority_decks as s  # noqa: E402

FORM = """### Deck Name

Brago Flicker

### Commander(s)

Brago, King Eternal

### Deck URL (optional)

_No response_

### Decklist (plain text `1 Card Name`, recommended)

1 Sol Ring
1 Panharmonicon
2x Island (M21) 270
Sideboard:
1 Ignored Card
"""

WEB = """# name: Webatrice Deck
# commander: Atraxa, Praetors' Voice
# url: https://moxfield.com/decks/abc
# submitted_by: @bob
1 Atraxa, Praetors' Voice
1 Sol Ring
"""


def issue(n, body, title="t"):
    return {"number": n, "title": title, "body": body, "author": {"login": "alice"}}


class ParserTests(unittest.TestCase):
    def test_form(self):
        p = s.parse_issue_body(FORM)
        self.assertEqual(p["name"], "Brago Flicker")
        self.assertEqual(p["commander"], "Brago, King Eternal")
        self.assertEqual(p["url"], "")
        self.assertIn("Sol Ring", p["decklist"])

    def test_webatrice(self):
        p = s.parse_issue_body(WEB)
        self.assertEqual(p["name"], "Webatrice Deck")
        self.assertEqual(p["submitted_by"], "@bob")
        self.assertEqual(p["url"], "https://moxfield.com/decks/abc")
        self.assertEqual(s.parse_decklist(p["decklist"])[0], (1, "Atraxa, Praetors' Voice"))

    def test_decklist(self):
        cards = s.parse_decklist(FORM.split("recommended)")[1])
        self.assertEqual(cards, [(1, "Sol Ring"), (1, "Panharmonicon"), (2, "Island")])

    def test_decklist_merges_duplicates(self):
        self.assertEqual(s.parse_decklist("1 Island\n3 island"), [(4, "Island")])

    def test_normalize(self):
        self.assertEqual(s.normalize_name("  Fire   //Ice "), "Fire // Ice")
        self.assertEqual(s.normalize_name("Sol Ring (C21) 263 *F*"), "Sol Ring")

    def test_hash_order_and_case_insensitive(self):
        a = s.deck_hash(["Brago"], [(1, "Sol Ring"), (2, "Island")])
        b = s.deck_hash(["brago"], [(2, "island"), (1, "SOL RING")])
        self.assertEqual(a, b)
        self.assertNotEqual(a, s.deck_hash(["Brago"], [(1, "Sol Ring")]))

    def test_archidekt(self):
        data = {"cards": [
            {"quantity": 1, "categories": ["Commander"], "card": {"oracleCard": {"name": "Brago, King Eternal"}}},
            {"quantity": 1, "categories": ["Ramp"], "card": {"oracleCard": {"name": "Sol Ring"}}},
            {"quantity": 1, "categories": ["Maybeboard"], "card": {"oracleCard": {"name": "Nope"}}}]}
        cards, cmds = s.archidekt_cards(data)
        self.assertEqual(cards, [(1, "Brago, King Eternal"), (1, "Sol Ring")])
        self.assertEqual(cmds, ["Brago, King Eternal"])


class ProcessTests(unittest.TestCase):
    def test_add_dedupe_vote(self):
        with tempfile.TemporaryDirectory() as d:
            ex = s.load_existing(d)
            r = s.process_issue(issue(1, FORM), d, ex)
            self.assertEqual(r["action"], "add")
            self.assertTrue(r["path"].endswith("brago-flicker.txt"))
            self.assertIn("# issue: %s#1" % s.REPO, r["text"])
            self.assertIn("1 Brago, King Eternal", r["text"])
            with open(r["path"], "w", encoding="utf-8") as f:
                f.write(r["text"])
            ex = s.load_existing(d)
            r2 = s.process_issue(issue(2, FORM.replace("Sol Ring", "sol ring")), d, ex)
            self.assertEqual(r2["action"], "vote")
            self.assertIn("# votes: 2", r2["text"])
            r3 = s.process_issue(issue(1, FORM), d, s.load_existing(d))
            self.assertEqual(r3["action"], "already")

    def test_moxfield_url_only_asks_for_list(self):
        body = "### Deck Name\n\nX\n\n### Commander(s)\n\nY\n\n### Deck URL (optional)\n\nhttps://moxfield.com/decks/q\n\n### Decklist\n\n_No response_\n"
        with tempfile.TemporaryDirectory() as d:
            r = s.process_issue(issue(3, body), d, {})
            self.assertEqual(r["action"], "need-list")
            self.assertIn("paste", r["comment"])
            self.assertFalse(r["close"])

    def test_archidekt_fallback(self):
        body = "### Deck Name\n\nX\n\n### Commander(s)\n\n_No response_\n\n### Deck URL (optional)\n\nhttps://archidekt.com/decks/123/foo\n\n### Decklist\n\n_No response_\n"
        data = {"cards": [{"quantity": 1, "categories": ["Commander"], "card": {"oracleCard": {"name": "Y"}}},
                          {"quantity": 1, "categories": [], "card": {"oracleCard": {"name": "Sol Ring"}}}]}
        seen = []
        with tempfile.TemporaryDirectory() as d:
            r = s.process_issue(issue(4, body), d, {}, fetcher=lambda i: seen.append(i) or data)
        self.assertEqual(seen, ["123"])
        self.assertEqual(r["action"], "add")
        self.assertIn("# commander: Y", r["text"])

    def test_dry_run_writes_nothing(self):
        with tempfile.TemporaryDirectory() as d:
            s.main(["--out-dir", d], issues=[issue(1, FORM)])
            self.assertEqual(os.listdir(d), [])
            s.main(["--out-dir", d, "--apply"], issues=[issue(1, FORM)])
            self.assertEqual(os.listdir(d), ["brago-flicker.txt"])


class WebatriceTests(unittest.TestCase):
    BODY = chr(10).join([
        "# name: Partners",
        "# commander: Thrasios, Triton Hero + Tymna the Weaver",
        "1 Thrasios, Triton Hero", "1 Tymna the Weaver", "1 Sol Ring", "",
        "> 1 Fake Card in notes", "> see https://example.com/notes"])

    def test_partners_and_blockquotes(self):
        p = s.parse_issue_body(self.BODY)
        self.assertEqual(s.split_commanders(p["commander"]),
                         ["Thrasios, Triton Hero", "Tymna the Weaver"])
        self.assertEqual(s.parse_decklist(p["decklist"]),
                         [(1, "Thrasios, Triton Hero"), (1, "Tymna the Weaver"), (1, "Sol Ring")])
        self.assertEqual(p["url"], "")

    def test_slash_partners_from_s1_files(self):
        self.assertEqual(s.split_commanders("Thrasios, Triton Hero / Tymna the Weaver"),
                         ["Thrasios, Triton Hero", "Tymna the Weaver"])
        self.assertEqual(s.split_commanders("Esika, God of the Tree // The Prismatic Bridge"),
                         ["Esika, God of the Tree // The Prismatic Bridge"])

    def test_s1_partner_file_dedupes(self):
        with tempfile.TemporaryDirectory() as d:
            with open(os.path.join(d, "p.txt"), "w", encoding="utf-8") as f:
                f.write("# name: P\n# commander: Thrasios, Triton Hero / Tymna the Weaver\n"
                        "1 Thrasios, Triton Hero\n1 Tymna the Weaver\n1 Sol Ring\n")
            i = issue(10, self.BODY, title="Priority deck: Partners")
            r = s.process_issue(i, d, s.load_existing(d))
            self.assertEqual(r["action"], "vote")

    def test_unlabeled_title_candidate(self):
        self.assertTrue(s.is_candidate({"title": "Priority deck: Partners", "labels": []}))
        self.assertTrue(s.is_candidate({"title": "x", "labels": [{"name": "deck-priority"}]}))
        self.assertFalse(s.is_candidate({"title": "Bug", "labels": []}))

    def test_unlabeled_processed_and_label_dry_run(self):
        with tempfile.TemporaryDirectory() as d:
            i = issue(9, self.BODY, title="Priority deck: Partners")
            i["labels"] = []
            r = s.process_issue(i, d, {})
            self.assertEqual(r["action"], "add")
            self.assertIn("# commander: Thrasios, Triton Hero + Tymna the Weaver", r["text"])
            self.assertNotIn("Fake Card", r["text"])

SUB = ("# name: %s\n# commander: Brago, King Eternal\n# submitted_by: alice\n# notes: matters\n"
       "1 Brago, King Eternal\n1 Sol Ring\n1 Panharmonicon\n")


class SubmissionTests(unittest.TestCase):
    def fold(self, d, name, text):
        existing = s.load_existing(d)
        r = s.process_submission(name, text, d, existing)
        if r.get("text"):
            with open(r["path"], "w", encoding="utf-8", newline="\n") as f:
                f.write(r["text"])
        return r

    def test_new_deck_is_copied_unchanged_and_not_refolded(self):
        with tempfile.TemporaryDirectory() as d:
            r = self.fold(d, "brago-20261206.txt", SUB % "Brago")
            self.assertEqual(r["action"], "add")
            self.assertEqual(r["text"], SUB % "Brago")
            self.assertNotIn("# tier:", r["text"])
            self.assertEqual(self.fold(d, "brago-20261206.txt", SUB % "Brago")["action"], "already")

    def test_duplicate_bumps_votes_once_per_file_and_also_dedupes_against_issue_decks(self):
        with tempfile.TemporaryDirectory() as d:
            self.fold(d, "a.txt", SUB % "Brago")
            dup = (SUB % "Same Deck, other name").replace("1 Sol Ring\n1 Panharmonicon", "1 Panharmonicon\n1 sol ring")
            r = self.fold(d, "b.txt", dup)
            self.assertEqual(r["action"], "vote")
            self.assertEqual(r["path"], os.path.join(d, "a.txt"))
            self.assertIn("# votes: 2", r["text"])
            self.assertIn("# issue: submission:b.txt", r["text"])
            # b.txt is not in out_dir, but its ref is recorded, so folding it again must not vote twice
            self.assertEqual(self.fold(d, "b.txt", dup)["action"], "already")
            self.assertEqual(os.listdir(d), ["a.txt"])
            # an issue submitting the same deck later keeps counting on top
            body = ("### Deck Name\n\nBrago\n\n### Commander(s)\n\nBrago, King Eternal\n\n### Decklist\n\n"
                    "1 Brago, King Eternal\n1 Sol Ring\n1 Panharmonicon\n")
            r2 = s.process_issue(issue(5, body), d, s.load_existing(d))
            self.assertEqual(r2["action"], "vote")
            self.assertIn("# votes: 3", r2["text"])

    def test_invalid_file_skipped(self):
        with tempfile.TemporaryDirectory() as d:
            self.assertEqual(s.process_submission("x.txt", "# name: n\n1 Sol Ring\n", d, {})["action"], "skip")

    def test_branch_submissions_reads_only_files_added_on_branch(self):
        import subprocess
        env = dict(os.environ, GIT_AUTHOR_NAME="t", GIT_AUTHOR_EMAIL="t@e.x", GIT_COMMITTER_NAME="t",
                   GIT_COMMITTER_EMAIL="t@e.x")

        def git(*a):
            subprocess.run(["git", "-C", repo, *a], check=True, capture_output=True, env=env)
        with tempfile.TemporaryDirectory() as repo:
            git("init", "-q")
            os.makedirs(os.path.join(repo, "docs", "priority-decks"))
            with open(os.path.join(repo, "docs", "priority-decks", "old.txt"), "w", newline="\n") as f:
                f.write(SUB % "Old")
            git("add", "-A")
            git("commit", "-q", "-m", "base")
            git("branch", "-M", "main")
            git("checkout", "-q", "-b", "priority-deck-submissions")
            with open(os.path.join(repo, "docs", "priority-decks", "new.txt"), "w", newline="\n") as f:
                f.write((SUB % "New").replace("Brago, King", "Atraxa, King"))
            git("add", "-A")
            git("commit", "-q", "-m", "sub")
            got = s.branch_submissions(repo, "priority-deck-submissions", "main")
            self.assertEqual([n for n, _ in got], ["new.txt"])
            args = ["--apply", "--no-issues", "--repo-dir", repo, "--from-branch", "priority-deck-submissions",
                    "--base-ref", "main"]
            with tempfile.TemporaryDirectory() as out:
                self.assertEqual(s.main(["--out-dir", out] + args), 0)
                self.assertEqual(os.listdir(out), ["new.txt"])
                s.main(["--out-dir", out] + args)
                self.assertEqual(os.listdir(out), ["new.txt"])

    def test_from_inbox_unwraps_envelope_and_dedupes(self):
        import json
        env = {
            "id": "deck-20261209-abc",
            "kind": "deck",
            "payload": {
                "id": "deck-20261209-abc",
                "deck_name": "Kambal Tokens",
                "commander": "Kambal, Profiteering Mayor",
                "submitted_by": "dan",
                "url": "",
                "decklist": "1 Kambal, Profiteering Mayor\n1 Sol Ring\n",
            },
        }
        dup = dict(env, id="deck-20261209-def", payload=dict(env["payload"], id="deck-20261209-def", deck_name="Kambal 2"))
        with tempfile.TemporaryDirectory() as inbox, tempfile.TemporaryDirectory() as out:
            with open(os.path.join(inbox, "a.json"), "w", encoding="utf-8") as f:
                json.dump(env, f)
            with open(os.path.join(inbox, "b.json"), "w", encoding="utf-8") as f:
                json.dump(dup, f)
            self.assertEqual(s.main(["--out-dir", out, "--no-issues", "--from-inbox", inbox, "--apply"]), 0)
            self.assertEqual(os.listdir(out), ["kambal-tokens.txt"])
            with open(os.path.join(out, "kambal-tokens.txt"), encoding="utf-8") as f:
                txt = f.read()
            self.assertIn("# votes: 2", txt)
            self.assertIn("# issue: submission:deck-20261209-def", txt)
            # Re-running is idempotent
            self.assertEqual(s.main(["--out-dir", out, "--no-issues", "--from-inbox", inbox, "--apply"]), 0)
            with open(os.path.join(out, "kambal-tokens.txt"), encoding="utf-8") as f:
                self.assertIn("# votes: 2", f.read())
            # Also recognizes "# submission: <id>" headers written by manual server folds (#647)
            with open(os.path.join(out, "already.txt"), "w", encoding="utf-8") as f:
                f.write("# name: Already\n# commander: Y\n# submission: deck-manual-1\n1 Y\n1 Mox Diamond\n")
            ex = s.load_existing(out)
            r = s.process_inbox_item({"id": "deck-manual-1", "payload": {
                "id": "deck-manual-1", "deck_name": "Already", "commander": "Y", "decklist": "1 Y\n1 Mox Diamond\n"}},
                "m.json", out, ex)
            self.assertEqual(r["action"], "already")

    def test_base_ref_defaults_to_develop(self):
        with tempfile.TemporaryDirectory() as out, mock.patch.object(s, "branch_submissions", return_value=[]) as got:
            self.assertEqual(s.main(["--out-dir", out, "--no-issues", "--from-branch", "x", "--repo-dir", out]), 0)
        self.assertEqual(got.call_args.args[2], "origin/develop")


if __name__ == "__main__":
    unittest.main()
