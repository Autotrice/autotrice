"""Checks that .github/workflows/webatrice-submodule.yml bumps webatrice's develop, never its release branch main (#4645).

The run script is executed with stubs of git and gh that log their arguments, so the clone and the PR calls are
checked as they would run, without touching GitHub.

Run with: python3 -m unittest discover -s tests/scripts -p test_webatrice_submodule_workflow.py
"""

import os
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

import yaml

WORKFLOW = Path(__file__).resolve().parents[2] / ".github" / "workflows" / "webatrice-submodule.yml"
OLD = "a" * 40
NEW = "b" * 40

GIT_STUB = """#!/usr/bin/env bash
echo "git $*" >> "$STUB_LOG"
case "$1" in
  clone) mkdir -p "${@: -1}" ;;
  ls-tree) printf '160000 commit %s\\tvendor/cockatrice\\n' "$STUB_CURRENT" ;;
esac
"""

GH_STUB = """#!/usr/bin/env bash
echo "gh $*" >> "$STUB_LOG"
if [ "$1 $2" = "pr list" ]; then echo "$STUB_OPEN_PR"; fi
"""


def bump_job():
    return yaml.safe_load(WORKFLOW.read_text(encoding="utf-8"))["jobs"]["bump"]


class StaticTest(unittest.TestCase):
    def test_targets_develop_and_never_main(self):
        job = bump_job()
        self.assertEqual(job["env"]["BASE"], "develop")
        script = job["steps"][0]["run"]
        self.assertIn('--branch "$BASE"', script)
        self.assertIn('--base "$BASE"', script)
        self.assertNotIn("--base main", WORKFLOW.read_text(encoding="utf-8"))
        self.assertNotIn("main", script)


@unittest.skipUnless(shutil.which("bash"), "needs bash")
class RunTest(unittest.TestCase):
    def run_script(self, current=OLD, open_pr=""):
        job = bump_job()
        with tempfile.TemporaryDirectory() as folder:
            stubs = Path(folder, "bin")
            stubs.mkdir()
            for name, body in (("git", GIT_STUB), ("gh", GH_STUB)):
                stub = stubs / name
                stub.write_text(body, encoding="utf-8", newline="\n")
                stub.chmod(0o755)
            log = Path(folder, "log")
            log.touch()
            env = dict(os.environ)
            env.update({k: str(v) for k, v in job["env"].items()})
            env.update({"GH_TOKEN": "token", "SHA": NEW, "GITHUB_SERVER_URL": "https://github.com",
                        "GITHUB_REPOSITORY": "Autotrice/autotrice", "STUB_LOG": log.as_posix(),
                        "STUB_CURRENT": current, "STUB_OPEN_PR": open_pr})  # fmt: skip
            script = Path(folder, "run.sh")
            stub_path = subprocess.run(["bash", "-c", 'cd "$1" && pwd', "_", str(stubs)], capture_output=True,
                                       text=True, check=True).stdout.strip()  # fmt: skip
            script.write_text(f'export PATH="{stub_path}:$PATH"\n' + job["steps"][0]["run"], encoding="utf-8",
                              newline="\n")  # fmt: skip
            subprocess.run(["bash", script.name], cwd=folder, env=env, check=True, capture_output=True)
            return log.read_text(encoding="utf-8").splitlines()

    def test_clones_develop(self):
        clone = [line for line in self.run_script() if line.startswith("git clone")]
        self.assertEqual(len(clone), 1)
        self.assertIn("--branch develop", clone[0])

    def test_new_pr_targets_develop(self):
        create = [line for line in self.run_script() if line.startswith("gh pr create")]
        self.assertEqual(len(create), 1)
        self.assertIn("--base develop", create[0])

    def test_open_pr_is_updated_and_retargeted_to_develop(self):
        calls = self.run_script(open_pr="42")
        self.assertFalse([line for line in calls if line.startswith("gh pr create")])
        edit = [line for line in calls if line.startswith("gh pr edit")]
        self.assertEqual(len(edit), 1)
        self.assertTrue(edit[0].startswith("gh pr edit 42 "))
        self.assertIn("--base develop", edit[0])

    def test_nothing_to_do_when_develop_already_has_the_commit(self):
        calls = self.run_script(current=NEW)
        self.assertFalse([line for line in calls if line.startswith(("gh", "git push"))])


if __name__ == "__main__":
    unittest.main()
