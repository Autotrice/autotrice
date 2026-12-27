# Writing issues

This is how issues are written for Autotrice, by people and by agents. The goal is one issue per general case, not one issue per card. A card-level issue gets fixed for that card and the same bug comes back on the next card that uses the same code path.

The worked example is #4353, which replaced #4344:
- #4344 said: The Master, Multiplied's tokens are exiled even though they have CantExile.
- #4353 says: CantExile and CantSacrifice must be checked at the one shared point where a card leaves the battlefield, not in each handler. The Master, Multiplied is one example of it.

## Before you write

1. **Find the code path.** Read `develop` and find where the wrong thing happens. Ask: is this the only card that goes through here? Which other handlers decide the same thing their own way?
2. **Search open issues for the same general case**, not just the same card. Search by file, function, rule (CR number) and refusal text as well as by card name.
   - If an open issue already covers the general case, add your case to it (an Example line and a Test line). Don't file a new one.
   - If several open issues are instances of one general case, write the general issue and fold them in (see "Replacing narrower issues").
3. **Check open PRs.** If a PR says it fixes an issue you would fold in, note it. You will keep that issue open (see below).

## Title

Name the general rule or the shared place, not the card. A card can go in parentheses.

- Good: `CantExile/CantSacrifice: check at the shared battlefield-move point, not per handler`
- Good: `Object gone at resolution: skip only what needs it, read its last known information, resolve the rest (CR 608.2b, 608.2h, 400.7)`
- Bad: `The Master, Multiplied's tokens get exiled`

## Body

Use these sections, in this order.

**Problem:** What is wrong, said as the general case. Name the code: files and functions on `develop`, for example `defined_resolver.cpp` (`resolveCards`). Say why it goes wrong: two readers that disagree, a check repeated per handler, an Unknown treated as No, a value read before an earlier step changed it. List every place that has the same mistake, not only the one you hit. If a correct version already exists somewhere, say where. It should become the shared one.

**Example:** The concrete cases, one bullet each: the card, what happened, and what should have happened. Mark which issue each came from (`From #NNNN:`). Add cases on the same path that nobody has reported yet.

**Expected:** The fix as one shared rule, numbered if there are several parts. Say where it should live (one helper, one gate, one reader) and which per-handler code it replaces. Keep the safety rule: when the server can't tell, it refuses ("resolve it by hand"). It never guesses, and it never treats Unknown as No.

**Tests:** One test per example, using the real Forge script where possible. Also add one test that stops the pattern coming back. For example, a check that no handler bypasses the shared helper, or a sentinel form that must stay manual.

**Footer:** End with these lines:
- `Supersedes #A, #B.` for the issues this one replaces.
- `Related: #C (kept open for PR #D).` for linked issues that stay open.
- How it was found: `Found by reading develop at <sha>; not run.`, or say what was run.

Write plainly: short sentences, simple words. Cite CR numbers where a rule decides the behaviour. Don't put model names or attribution lines in issues.

## Replacing narrower issues

When a general issue covers older, narrower ones:

1. Create (or widen) the general issue first, with each old issue's case under Example and each old issue's test under Tests. Nothing in the old issue may be lost: reproduction steps, ledger ids and scenario files all move over.
2. Close each old issue as "not planned" with this comment:
   `Superseded by #N, which covers the general case: <one sentence of the general rule>.`
3. **Never close an issue that an open PR says it fixes.** Merging the PR should still close it. Keep it open, comment on it with `The general case is now #N. This issue stays open for PR #P.`, and list it as Related in the general issue.
4. If a PR fixes only part of an issue, don't widen that issue. Make a new general issue and keep the original for the PR.
5. If an issue only partly fits, move the matching items into the general issue, then strike through or note the moved items in the old issue and leave it open for the rest.
6. One issue goes to one general issue. If it truly splits in two, close it with a comment that names both.

## Player reports

Reports from the in-client submission queue (`player-report`) come in raw. When you triage one:
- Keep every submission ID, game ID, report time, and client and server version. Put them in a `## Reports` section, and keep the `<!-- submission-id: ... -->` comments.
- Write the general issue as above. If the report has an open PR, keep the report open and link it from the general issue.
- Never just close a report. Merge it into a general issue with its IDs kept.

## Checklist

- [ ] Searched open issues and PRs for the same general case.
- [ ] The title names the rule or the shared place, not the card.
- [ ] The Problem lists every place with the same mistake, with files and functions.
- [ ] Problem / Example / Expected / Tests are all present.
- [ ] There is a test that keeps the pattern from coming back.
- [ ] The footer has Supersedes / Related and how the issue was found.
- [ ] The narrower issues are closed with "Superseded by #N, which covers the general case: ...", except those with an open fixing PR.
- [ ] Player-report IDs are kept.
