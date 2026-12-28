#!/usr/bin/env python3
"""List open Still-Manual wiki rows that PRs merged in a range may have resolved.

The wiki `Still-Manual` page is a Markdown table with rows like:

    | open | Foretell | {2} foretell payment is paid by hand | ~5 | KW-FORETELL | 2026-01-02 |

This script reads that page (a local path, or the wiki page through `gh api`) and
the merged PRs in a range (`BASE..HEAD` git range, `YYYY-MM-DD..YYYY-MM-DD`, or
`N..M` PR numbers), then prints the open rows a PR may have resolved:

  * the row mentions the PR number;
  * a slice tag in the row's Source column (for example `KW-FORETELL`) appears in
    the PR title or body; or
  * the row's Area appears in the PR title.

It is read-only: `gh pr list`, `gh pr view`, `gh repo view` and `gh api` are only
used to read; nothing is posted or edited. A candidate still needs a human to
check it before the row is marked done.

Examples:
  python tools/coverage/still-manual.py --range 9e268f7b3..origin/develop
  python tools/coverage/still-manual.py --page Still-Manual.md --range 200..299
  python tools/coverage/still-manual.py --self-test
  python tools/coverage/still-manual.py --page fixtures/still-manual-sample.md \
      --merged-prs fixtures/merged-prs-sample.json --range 200..299
"""

import argparse
import json
import re
import subprocess
import sys
from dataclasses import dataclass
from datetime import date, timedelta
from pathlib import Path
from typing import Dict, Iterable, List, Optional, Sequence, Set, Tuple

DATE_RANGE = re.compile(r"^(\d{4}-\d{2}-\d{2})\.\.(\d{4}-\d{2}-\d{2})$")
NUMBER_RANGE = re.compile(r"^#?(\d+)\.\.#?(\d+)$")
TAG = re.compile(r"(?<![A-Za-z0-9-])(?:[A-Z][A-Z0-9]*(?:-[A-Z0-9]+)+|[A-Z][A-Z0-9]{3,})(?![A-Za-z0-9-])")
PR_REF = re.compile(r"(?:PR\s*)?#(\d+)\b", re.IGNORECASE)
PR_WORD_REF = re.compile(r"\bPR\s+(\d+)\b", re.IGNORECASE)


@dataclass
class Row:
    line: int
    status: str
    area: str
    what: str
    faces: str
    source: str
    added: str


@dataclass
class PullRequest:
    number: int
    title: str
    body: str = ""
    merged_at: str = ""
    state: str = "MERGED"


@dataclass
class Match:
    pr: PullRequest
    reasons: List[str]


@dataclass
class Candidate:
    row: Row
    matches: List[Match]


class ScriptError(Exception):
    pass


def run_command(command: Sequence[str]) -> str:
    try:
        result = subprocess.run(
            list(command),
            capture_output=True,
            text=True,
            encoding="utf-8",
            errors="replace",
            check=False,
        )
    except FileNotFoundError as exc:
        raise ScriptError(f"command not found: {command[0]}") from exc
    if result.returncode != 0:
        detail = (result.stderr or result.stdout or "").strip()
        raise ScriptError(f"{' '.join(command)} failed: {detail}")
    return result.stdout


def split_table_row(line: str) -> List[str]:
    """Split one Markdown table row, keeping escaped pipes (`\\|`) inside cells."""
    text = line.strip()
    if text.startswith("|"):
        text = text[1:]
    if text.endswith("|") and not text.endswith("\\|"):
        text = text[:-1]
    cells: List[str] = []
    current: List[str] = []
    escaped = False
    for char in text:
        if escaped:
            if char == "|":
                current.append("|")
            else:
                current.append("\\" + char)
            escaped = False
        elif char == "\\":
            escaped = True
        elif char == "|":
            cells.append("".join(current).strip())
            current = []
        else:
            current.append(char)
    if escaped:
        current.append("\\")
    cells.append("".join(current).strip())
    return cells


def is_separator_row(cells: Sequence[str]) -> bool:
    return bool(cells) and all(re.fullmatch(r":?-{2,}:?", cell.strip()) for cell in cells)


def parse_page(text: str) -> List[Row]:
    """Open rows of every Still-Manual table (rows whose Status starts with `open`)."""
    headers: Optional[List[str]] = None
    rows: List[Row] = []
    for number, raw_line in enumerate(text.splitlines(), 1):
        line = raw_line.strip()
        if not line.startswith("|"):
            headers = None
            continue
        cells = split_table_row(line)
        lowered = [cell.strip().lower() for cell in cells]
        if "status" in lowered and "area" in lowered:
            headers = lowered
            continue
        if headers is None or is_separator_row(cells):
            continue

        def cell(name: str, fallback: int) -> str:
            if name in headers:
                index = headers.index(name)
                return cells[index] if index < len(cells) else ""
            return cells[fallback] if fallback < len(cells) else ""

        status = cell("status", 0)
        if not status.strip().lower().startswith("open"):
            continue
        rows.append(
            Row(
                line=number,
                status=status,
                area=cell("area", 1),
                what=cell("what stays manual", 2),
                faces=cell("faces", 3),
                source=cell("source", 4),
                added=cell("added", 5),
            )
        )
    return rows


def parse_pr_list(text: str) -> List[PullRequest]:
    data = json.loads(text)
    if isinstance(data, dict):
        data = data.get("prs", [])
    if not isinstance(data, list):
        raise ScriptError("merged PR list must be a JSON array (as returned by gh pr list --json)")
    prs: List[PullRequest] = []
    for item in data:
        if not isinstance(item, dict) or "number" not in item:
            raise ScriptError("every merged PR entry needs a number")
        prs.append(
            PullRequest(
                number=int(item["number"]),
                title=str(item.get("title") or ""),
                body=str(item.get("body") or ""),
                merged_at=str(item.get("mergedAt") or item.get("merged_at") or ""),
                state=str(item.get("state") or "MERGED").upper(),
            )
        )
    return prs


def load_pr_file(path: str) -> List[PullRequest]:
    try:
        text = Path(path).read_text(encoding="utf-8")
    except OSError as exc:
        raise ScriptError(f"cannot read merged PR list {path}: {exc}") from exc
    return parse_pr_list(text)


def filter_pr_list(prs: Iterable[PullRequest], range_spec: Optional[str]) -> List[PullRequest]:
    """Filter a supplied PR list by an explicit fixture/dry-run range.

    Numeric (`200..299`) and date (`YYYY-MM-DD..YYYY-MM-DD`) ranges filter here; a git ref
    range is resolved by fetch_merged_prs(), so a supplied list is taken as already scoped.
    """
    prs = list(prs)
    if not range_spec:
        return prs
    numeric = NUMBER_RANGE.match(range_spec.strip())
    if numeric:
        low, high = sorted((int(numeric.group(1)), int(numeric.group(2))))
        return [pr for pr in prs if low <= pr.number <= high]
    dates = DATE_RANGE.match(range_spec.strip())
    if dates:
        low, high = dates.group(1), dates.group(2)
        return [pr for pr in prs if pr.merged_at and low <= pr.merged_at[:10] <= high]
    return prs


def source_tags(source: str) -> Set[str]:
    tags: Set[str] = set()
    for token in TAG.findall(source):
        if token in {"PR", "KW"}:
            continue
        tags.add(token)
    return tags


def contains_token(text: str, token: str) -> bool:
    pattern = r"(?<![A-Za-z0-9-])" + re.escape(token) + r"(?![A-Za-z0-9-])"
    return re.search(pattern, text, re.IGNORECASE) is not None


def contains_phrase(text: str, phrase: str) -> bool:
    pattern = r"(?<![A-Za-z0-9])" + re.escape(phrase) + r"(?![A-Za-z0-9])"
    return re.search(pattern, text, re.IGNORECASE) is not None


def match_reasons(row: Row, pr: PullRequest) -> List[str]:
    if pr.state and pr.state != "MERGED":
        return []
    reasons: List[str] = []
    row_ref_text = " ".join((row.status, row.area, row.what, row.source))
    refs = {int(number) for number in PR_REF.findall(row_ref_text)}
    refs.update(int(number) for number in PR_WORD_REF.findall(row_ref_text))
    if pr.number in refs:
        reasons.append(f"mentions PR #{pr.number}")
    for tag in sorted(source_tags(row.source)):
        if contains_token(pr.title, tag) or contains_token(pr.body, tag):
            reasons.append(f"tag {tag}")
    area = row.area.strip()
    if len(area) >= 3 and contains_phrase(pr.title, area):
        reasons.append(f"area {area}")
    return reasons


def find_candidates(rows: Sequence[Row], prs: Sequence[PullRequest]) -> List[Candidate]:
    candidates: List[Candidate] = []
    for row in rows:
        matches: List[Match] = []
        for pr in prs:
            reasons = match_reasons(row, pr)
            if reasons:
                matches.append(Match(pr=pr, reasons=reasons))
        if matches:
            candidates.append(Candidate(row=row, matches=matches))
    return candidates


def markdown_cell(text: str) -> str:
    return text.replace("|", "\\|")


def render_report(page_label: str, range_label: str, prs: Sequence[PullRequest], rows: Sequence[Row], candidates: Sequence[Candidate]) -> str:
    lines = [
        "# Still-Manual rows PRs may have resolved",
        "",
        f"Page: `{page_label}`",
        f"Merge range: `{range_label}` ({len(prs)} merged PRs)",
        f"Open rows: {len(rows)}; candidate rows: {len(candidates)}",
        "",
    ]
    if not candidates:
        lines.append("No open rows matched the merged PRs in this range.")
        return "\n".join(lines) + "\n"
    lines.extend(
        [
            "| Line | Area | What stays manual | Faces | Source | Added | Matching PRs |",
            "|---:|---|---|---:|---|---|---|",
        ]
    )
    for candidate in candidates:
        row = candidate.row
        matched = "; ".join(
            f"#{match.pr.number} ({', '.join(match.reasons)})" for match in sorted(candidate.matches, key=lambda m: m.pr.number)
        )
        lines.append(
            "| "
            + " | ".join(
                [
                    str(row.line),
                    markdown_cell(row.area),
                    markdown_cell(row.what),
                    markdown_cell(row.faces),
                    markdown_cell(row.source),
                    markdown_cell(row.added),
                    markdown_cell(matched),
                ]
            )
            + " |"
        )
    return "\n".join(lines) + "\n"


def detect_repo() -> str:
    output = run_command(["gh", "repo", "view", "--json", "nameWithOwner", "-q", ".nameWithOwner"])
    repo = output.strip()
    if not repo:
        raise ScriptError("could not work out the GitHub repo; pass --repo OWNER/REPO")
    return repo


def load_page(page: Optional[str], repo: str) -> Tuple[str, str]:
    if page == "-":
        return sys.stdin.read(), "stdin"
    if page:
        try:
            return Path(page).read_text(encoding="utf-8"), page
        except OSError as exc:
            raise ScriptError(f"cannot read wiki page {page}: {exc}") from exc
    label = f"https://github.com/{repo}/wiki/Still-Manual"
    raw = f"https://raw.githubusercontent.com/wiki/{repo}/Still-Manual.md"
    return run_command(["gh", "api", raw]), label


def gh_pr_list(repo: str, base_branch: str, search: Optional[str], limit: int = 500) -> List[PullRequest]:
    command = [
        "gh",
        "pr",
        "list",
        "--repo",
        repo,
        "--state",
        "merged",
        "--base",
        base_branch,
        "--limit",
        str(limit),
        "--json",
        "number,title,body,mergedAt",
    ]
    if search:
        command.extend(["--search", search])
    return parse_pr_list(run_command(command))


def gh_pr_view(repo: str, number: int) -> PullRequest:
    output = run_command(
        [
            "gh",
            "pr",
            "view",
            str(number),
            "--repo",
            repo,
            "--json",
            "number,title,body,mergedAt,state",
        ]
    )
    prs = parse_pr_list("[" + output.strip() + "]")
    return prs[0]


def git_range_pr_numbers(range_spec: str) -> Tuple[Optional[Set[int]], str, str]:
    """PR numbers from subjects in BASE..HEAD, or (None, base, head) when it is not a git range."""
    if ".." not in range_spec:
        raise ScriptError("--range must look like BASE..HEAD, YYYY-MM-DD..YYYY-MM-DD or N..M")
    base, head = range_spec.split("..", 1)
    if not base or not head:
        raise ScriptError("--range needs both endpoints (BASE..HEAD)")
    try:
        subjects = run_command(["git", "log", "--format=%s", f"{base}..{head}"])
    except ScriptError:
        return None, base, head
    numbers: Set[int] = set()
    for subject in subjects.splitlines():
        merge = re.match(r"^Merge pull request #(\d+)\b", subject)
        if merge:
            numbers.add(int(merge.group(1)))
            continue
        squash = re.search(r"\(#(\d+)\)\s*$", subject)
        if squash:
            numbers.add(int(squash.group(1)))
    return numbers, base, head


def git_commit_date(rev: str) -> str:
    output = run_command(["git", "log", "-1", "--format=%cI", rev])
    return output.strip()[:10]


def fetch_merged_prs(repo: str, base_branch: str, range_spec: str) -> List[PullRequest]:
    numeric = NUMBER_RANGE.match(range_spec.strip())
    if numeric:
        low, high = sorted((int(numeric.group(1)), int(numeric.group(2))))
        return [pr for pr in gh_pr_list(repo, base_branch, None, limit=1000) if low <= pr.number <= high]
    dates = DATE_RANGE.match(range_spec.strip())
    if dates:
        search = f"merged:{dates.group(1)}..{dates.group(2)}"
        return gh_pr_list(repo, base_branch, search)
    numbers, base, head = git_range_pr_numbers(range_spec)
    if numbers is None:
        raise ScriptError(
            f"cannot resolve {range_spec!r} as a git range, YYYY-MM-DD..YYYY-MM-DD or N..M"
        )
    if numbers:
        since = date.fromisoformat(git_commit_date(base)) - timedelta(days=1)
        recent = gh_pr_list(repo, base_branch, f"merged:>={since.isoformat()}", limit=1000)
        by_number: Dict[int, PullRequest] = {pr.number: pr for pr in recent if pr.number in numbers}
        for number in sorted(numbers - set(by_number)):
            try:
                by_number[number] = gh_pr_view(repo, number)
            except ScriptError:
                continue
        return [by_number[number] for number in sorted(by_number) if by_number[number].state == "MERGED"]
    # No PR markers in the subjects: fall back to the commit dates as a merge window.
    since = git_commit_date(base)
    until = git_commit_date(head)
    return gh_pr_list(repo, base_branch, f"merged:{since}..{until}")


def self_test() -> int:
    fixtures = Path(__file__).resolve().parent / "fixtures"
    page_path = fixtures / "still-manual-sample.md"
    prs_path = fixtures / "merged-prs-sample.json"
    page_text = page_path.read_text(encoding="utf-8")
    rows = parse_page(page_text)
    prs = filter_pr_list(load_pr_file(str(prs_path)), "200..299")
    candidates = find_candidates(rows, prs)
    actual = {
        candidate.row.area: sorted(match.pr.number for match in candidate.matches)
        for candidate in candidates
    }
    expected = {
        "Foretell": [201],
        "Station": [202],
        "Crew": [203],
        "Suspend": [203],
    }
    failures: List[str] = []
    if len(rows) != 6:
        failures.append(f"expected 6 open rows, got {len(rows)}")
    if actual != expected:
        failures.append(f"expected candidates {expected}, got {actual}")
    # Word-boundary matching must not let PR 301's "Ward"/"Dice" leak into the 200..299 run.
    if any(candidate.row.area in {"Ward", "Dice and coins"} for candidate in candidates):
        failures.append("out-of-range PRs or the done row leaked into the candidates")
    if failures:
        for failure in failures:
            print(f"self-test failed: {failure}", file=sys.stderr)
        return 1
    report = render_report(str(page_path), "200..299", prs, rows, candidates)
    for area in expected:
        if area not in report:
            failures.append(f"rendered report is missing {area}")
    if failures:
        for failure in failures:
            print(f"self-test failed: {failure}", file=sys.stderr)
        return 1
    print(f"self-test passed: {len(rows)} open rows, {len(candidates)} candidate rows ({sorted(actual)})")
    return 0


def main(argv: Optional[Sequence[str]] = None) -> int:
    parser = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter
    )
    parser.add_argument(
        "--page",
        help="wiki Still-Manual Markdown file (default: fetch the wiki page read-only through gh api; '-' reads stdin)",
    )
    parser.add_argument(
        "--range",
        dest="merge_range",
        help="merge range: git BASE..HEAD, YYYY-MM-DD..YYYY-MM-DD, or PR numbers N..M",
    )
    parser.add_argument("--repo", help="GitHub repo OWNER/REPO (default: gh repo view)")
    parser.add_argument("--base-branch", default="develop", help="base branch for merged PRs (default: develop)")
    parser.add_argument(
        "--merged-prs",
        help="read baked merged-PR JSON instead of calling gh (for fixtures/dry runs)",
    )
    parser.add_argument("--self-test", action="store_true", help="run the fixture self-test and exit")
    args = parser.parse_args(argv)

    if args.self_test:
        return self_test()
    if not args.merge_range:
        parser.error("--range is required (for example 9e268f7b3..origin/develop or 200..299)")

    try:
        if args.merged_prs:
            repo = args.repo or ""
            if args.page is None or args.page == "-":
                raise ScriptError("--page is required with --merged-prs")
            page_text, page_label = load_page(args.page, repo)
            prs = filter_pr_list(load_pr_file(args.merged_prs), args.merge_range)
        else:
            repo = args.repo or detect_repo()
            if args.page == "-":
                page_text, page_label = load_page(args.page, repo)
            else:
                page_text, page_label = load_page(args.page, repo)
            prs = fetch_merged_prs(repo, args.base_branch, args.merge_range)
        rows = parse_page(page_text)
        candidates = find_candidates(rows, prs)
        sys.stdout.write(render_report(page_label, args.merge_range, prs, rows, candidates))
    except ScriptError as exc:
        print(f"still-manual: {exc}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
