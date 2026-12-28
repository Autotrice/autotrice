import os
import subprocess
import sys
import tempfile
import unittest
from unittest import mock

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "scripts"))
import release_plan as rp  # noqa: E402


class VersionTest(unittest.TestCase):
    def test_first_release_takes_the_project_version(self):
        self.assertEqual(rp.next_version((3, 2, 0), []), "3.2.0")

    def test_next_release_is_the_next_minor(self):
        self.assertEqual(rp.next_version((3, 2, 0), [(3, 9, 1), (3, 10, 2)]), "3.11.0")

    def test_project_version_wins_when_it_is_ahead(self):
        self.assertEqual(rp.next_version((4, 0, 0), [(3, 2, 0)]), "4.0.0")

    def test_requested_version_has_to_be_newer(self):
        self.assertEqual(rp.next_version((3, 2, 0), [(3, 2, 0)], "3.2.1"), "3.2.1")
        for bad in ("3.2.0", "3.1.9", "3.3", "v3.3.0"):
            with self.assertRaises(ValueError):
                rp.next_version((3, 2, 0), [(3, 2, 0)], bad)


class CodenameTest(unittest.TestCase):
    def test_names_are_unique_and_safe_for_the_build(self):
        self.assertEqual(len({f.lower() for f in rp.FLOWERS}), len(rp.FLOWERS))
        for flower in rp.FLOWERS:
            self.assertRegex(flower, r"^[A-Z][a-z]+$")

    def test_picks_the_next_unused(self):
        self.assertEqual(rp.pick_codename([]), rp.FLOWERS[0])
        self.assertEqual(rp.pick_codename([rp.FLOWERS[0].lower(), rp.FLOWERS[2], ""]), rp.FLOWERS[1])

    def test_requested_name(self):
        self.assertEqual(rp.pick_codename([], "wisteria"), "Wisteria")
        with self.assertRaises(ValueError):
            rp.pick_codename(["Wisteria"], "Wisteria")
        with self.assertRaises(ValueError):
            rp.pick_codename([], "Agate")

    def test_reads_the_tag_message(self):
        self.assertEqual(rp.codename_of("Server release 3.2.0\n\nCodename: Acacia\n"), "Acacia")
        self.assertEqual(rp.codename_of("Server release 3.2.0\n"), "")


class TagsTest(unittest.TestCase):
    def test_reads_releases_from_tags(self):
        with tempfile.TemporaryDirectory() as repo:

            def git(*args):
                command = ["git", "-c", "user.name=t", "-c", "user.email=t@example.com", "-C", repo, *args]
                return subprocess.run(command, check=True, capture_output=True, text=True).stdout

            git("init", "-q")
            git("commit", "-q", "--allow-empty", "-m", "one")
            git("tag", "-a", "prod-3.2.0", "-m", "Server release 3.2.0", "-m", "Codename: Acacia")
            git("tag", "prod-notes")
            git("commit", "-q", "--allow-empty", "-m", "two")
            with mock.patch.object(rp, "git", git):
                self.assertEqual(rp.released_tags(), {(3, 2, 0): "Acacia"})
                self.assertEqual(rp.released_tags("--points-at", "HEAD"), {})


if __name__ == "__main__":
    unittest.main()
