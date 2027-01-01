# Priority decks

Commander decks that players actually run. `tests/rules/corpus/deck_audit_driver.cpp` reads every `*.txt` here and ranks
the rules-automation blockers by how many decks run each blocked card, so the rules work follows what people play.
Only card lists are stored: URLs can rot or sit behind anti-bot walls, a list always works offline.

## File format

One deck per file, `docs/priority-decks/<slug>.txt`:

```text
# name: Brago Flicker
# commander: Brago, King Eternal
# url: https://archidekt.com/decks/...
# submitted_by: @username
# issue: DanFLewis/cockatrice-commander#310
# tier: seed
1 Brago, King Eternal
1 Sol Ring
1 Panharmonicon
```
export TRIAGE_PLAN=<wiki clone>/Plan.md   # or pass --plan to each command

- `# name:` and `# commander:` are required. Partners / backgrounds: separate with ` / ` or ` + `.
- `# url:`, `# submitted_by:`, `# issue:` are optional. `# votes: N` is added by the sync script when the same deck is
  submitted again; the audit counts that deck N times. Unknown or repeated headers are ignored.
- `# tier: seed` marks the maintainer's own decks (all 53 files that were here first). A file without it is a
  submission, the default. The sync script and the converter never write it (the converter only with `--seed`).
  The audit ranks lexicographically: `(submitted commanders, submitted decks, seed commanders, seed decks)`, so
  blockers on players' commanders always rank ahead of 99-card blockers within each tier, and any blocker found in a
  submitted deck outranks every blocker found only in seed decks. Reports include a dedicated `## b. Blocked commanders`
  section and show commander and total counts for submitted and seed decks in separate columns. A seed file counts 1
  as seed weight; its `# votes: N` above 1 (people who submitted the same deck, bumped by the sync script) count N-1
  as submitted weight. A submission that is a duplicate of a seed deck in another file counts as submitted.
- Then `N Card Name` lines (`1x` also parses). Include the commander(s). Split and double-faced cards use `Front // Back`.
  Basic lands are skipped by the audit.

## Duplicates

Two files with the same commander set and the same card multiset (names folded: case, accents, quotes, spacing) are
one deck. The dedup hash is the SHA-256 of that normalized form (`scripts/cod_to_priority_deck.py --hash FILE`). The
audit counts such a pair once; the converter refuses to write a duplicate.

## How to submit

- Open an issue with the "Priority deck" form (label `deck-priority`): name, commander(s), optional URL, plain-text list.
- Or send a pull request adding a `.txt` file in the format above.
- From a Cockatrice `.cod` deck: `python scripts/cod_to_priority_deck.py my.cod [--url URL] [--submitted-by @me]`
  (add `--seed` for the maintainer's own decks). The commander is the deck's `<bannerCard>` if it is in the `side`
  zone (plus a second side card only if it pairs legally: Partner, Partner with, Friends forever, Choose a
  Background, Doctor's companion); otherwise the side cards that are legal commanders (legendary creature, or "can be
  your commander"), looked up in the Forge cardsfolder (`FORGE_CARDSFOLDER` or `--cardsfolder`). If neither settles
  it the script warns and leaves `# commander:` empty to fix by hand. The audit's own `.cod` reader (`--extra-decks-dir`) uses the same detection. Other side-zone cards (sideboard, maybe-board)
  are dropped: they are not in the deck.

## Running the audit

```
cmake --build build --target deck_audit_driver
FORGE_CARDSFOLDER=<forge>/res/cardsfolder DECK_AUDIT_REPORT=deck-audit.md DECK_AUDIT_TSV=deck-audit-cards.tsv \
  build/tests/rules/corpus/deck_audit_driver [--extra-decks-dir <dir of .cod or .txt decks>]
```

Skips itself without `FORGE_CARDSFOLDER`. Takes about 80 seconds (it indexes the whole cardsfolder).
`DECK_AUDIT_DECKS` overrides the default `docs/priority-decks` directory; `DECK_AUDIT_EXTRA_DECKS_DIR` is the
environment form of `--extra-decks-dir`.

## Submitting from the game server

Logged-in (non-guest) players can submit a deck from the client (`Command_SubmitPriorityDeck`); the GitHub issue form
above keeps working as a second path. The server never touches git; it stores submissions in its database and a web
page shows them.

1. **The server stores the deck.** Each accepted deck is one row of the table `cockatrice_submissions` (columns `id`,
   `kind`, `created`, `submitter`, `status` pending/handled, `handled_by`, `handled_at`, `payload_json`). The server
   creates the table itself at startup with `CREATE TABLE IF NOT EXISTS`; the schema version is not bumped, so there
   is no migration. If the table cannot be created the server logs it once and submissions answer not-configured; the
   same DDL is in `docs/priority-decks/submissions.sql` for the owner to run. The `[submissions] queue_path` setting is
   gone. The item id is `deck-<UTC timestamp>-<8 hex>`; the JSON holds `deck_name`, `commander`, `url`, `notes`,
   `decklist` (`N Card Name` lines), the submitter's username, the server version and the time. Validation: the
   decklist must parse, a commander must be found (the deck's banner card if it is in the list, else the `commander`
   field), and a deck identical to one still pending is refused. Limits: name 100 characters, commander 200, URL 300
   (http/https only), notes 1000, 1 to 250 card lines (count 1-99, name 100), control characters stripped. At most
   `max_per_day` (default 5) decks per account (bug reports are not limited); the count is kept in memory, so a restart resets it.
2. **Reading.** `Command_ListSubmissions` is public and works without login (logged-in or unauthenticated); it
   returns only what the submitter sent plus the server version. For everyone but moderators and admins the submitter's
   name is removed (no username, IPs, emails or internal ids): an item is `kind`, `id`, `created`, `cursor`, `status`
   and the body. Filters: `kind`, `status` (default pending), `since`, `after` (`<created>:<id>` keyset cursor for
   strictly unseen items); paging with `limit` (default and hard cap 50, larger values are clamped) and `offset`. Each
   session (or IP for unauthenticated callers) may send 30 list requests a minute (`[submissions] max_lists_per_minute`,
   optional, 0 = off); beyond that the server answers "too many requests". Issue reports (`Command_SubmitIssueReport`) and the
   server's gap reports are stored the same way and are listed publicly too (a second web page).
   For incremental agent polling from the CLI without login or a browser:
   `python scripts/fetch_submissions.py --url wss://host:port/servatrice --state-file submissions-state.json --out-dir inbox`.
3. **Acknowledging.** `Command_AckSubmissions` (a moderator command, so the account needs moderator or admin level)
   marks items handled and records who and when. Acknowledging an unknown or already handled id changes nothing.
4. **An agent with a moderator account** opens the web page logged in, reads or downloads the items, files issues
   with `gh`, then acks them on the page. No password is stored in a script or an environment variable.
   Deck items become files in this directory's format (`# name:`, `# commander:`, `# url:`, `# submitted_by:`,
   `# notes:`, then `N Card Name` lines; never a `# tier:` header).
5. **`scripts/sync_priority_decks.py --from-branch origin/priority-deck-submissions --repo-dir <clone>`** (add
   `--apply`; `--no-issues` skips the GitHub issues) folds the files that branch adds relative to `--base-ref` (default
   `commander/develop`) into `docs/priority-decks/`. A deck that matches an existing one (same commanders and
   card multiset) bumps its `# votes:` once per submission file instead of adding a copy; a file already folded is
   skipped. Review the result in a normal PR to `develop`.

## Triage gap reports

Download the gap reports from the submissions web page as one JSON file (or keep them
as a folder of `<id>.json` files written by `scripts/fetch_submissions.py`), then compare them with the plan, the deck audit and the GitHub issues:

```
python scripts/triage_gaps.py --gaps export.json --out triage.md          # dry run: report only (a folder works too)
python scripts/triage_gaps.py --pull ws://host:4747/servatrice --cursor-file gap-cursor.json --out triage.md   # incremental pre-auth pull
python scripts/triage_gaps.py --gaps export.json --out triage.md --file   # file issues, comment on grown ones
```

Entries are grouped by reason code and card, with game, deck and distinct-player counts. Each group is classified
`existing-issue` (open or closed issue carries its dedupe marker or the reason code; number shown), `covered-by-plan`
(code appears in the plan file given by `--plan` or `$TRIAGE_PLAN`, or in `--audit`, default `deck-audit.md`) or `new`. With
`--file`, `new` groups with at least `--min-games` (default 3) games get an issue titled
`Unautomated: <reason> (<n> games)` with labels `gap-report` and `needs-triage`; existing issues get a comment only
when the game count grew since the last one. `--state-file` (default `triage-state.json`) remembers counts. The
dedupe key (`<reason>|<card>`) lives in a hidden `<!-- gap-key: ... -->` comment in the issue body, so nothing is filed
twice. No player names are written to the report or to issues. Needs `gh auth login`.

## Triage bug reports

Player bug reports (`issue_report`) follow the same triage-to-GitHub-issue workflow via `scripts/triage_issues.py`:

```
python scripts/triage_issues.py --issues inbox/issue --out triage-issues.md          # dry run
python scripts/triage_issues.py --pull wss://host:4748/servatrice --cursor-file issue-cursor.json --out triage-issues.md --file
python scripts/triage_issues.py --issues inbox/issue --out triage-issues.md --file   # file unseen reports
```

Each unseen report creates an issue on `--repo` (default `Autotrice/autotrice`) with labels `bug`,
`player-report`, and `needs-triage`, carrying a hidden `<!-- submission-id: <id> -->` dedupe marker and recording filed
ids in `--state-file` (`triage-issues-state.json`). Player names, IPs, and emails are always stripped. Needs `gh auth login`.
