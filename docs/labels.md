# Issue labels and priorities

Both repositories (`Autotrice/autotrice` and `Autotrice/autotrice-web`) use the same priority labels. Every open
issue should carry exactly one of them, plus a type label.

## Priority

| Label | Use for | What an agent does |
| --- | --- | --- |
| `p0:urgent` | Critical bugs (games broken, crashes, data loss, security) and anything a maintainer fast-tracks | Drops what it is doing (park the work on its branch) and starts on it at once, ahead of every other label. |
| `p1:high` | Most manually filed work and ad-hoc requests, unless the request says otherwise | Takes it before any `p2` or `p3`. |
| `p2:medium` | Most roadmap work and general bug reports, including the automated ones (`player-report`, `gap-report`) | The default queue. |
| `p3:low` | Very low impact: cosmetic bugs, very specific cases, high cost for little gain | Only when nothing higher is open. |
| `p4:lowest` | Found by reading code only, and nobody has a scenario that reproduces it. Always together with `theoretical` | Not picked up on its own. Raise it once a real scenario turns up. |

- **Pick work in priority order**: `p0`, then `p1`, `p2`, `p3`, `p4`; within a tier, oldest first unless a maintainer says
  otherwise. Check for new `p0` issues between tasks, not only when starting a session.
- A `p0` issue preempts work in progress: commit or push what you have to its branch, then switch.
- `triage_issues.py` and `triage_gaps.py` file their issues as `p2:medium`. Raise or lower it when triaging.
- The web repository's older `priority` label means `p1:high`; it is deprecated, so use `p1:high` instead.

## Type

| Label | Use for |
| --- | --- |
| `bug` | Something that works wrongly: a rules mistake, a crash, a UI defect |
| `enhancement` | A new feature or a new capability, including new automation |

Other labels (`player-report`, `gap-report`, `needs-triage`, `unautomated`, `web-ui`, `accessibility`, …) describe
where an issue came from or what it touches, and sit alongside these.

## Needs a person

Add `manual review requested` when a person has to decide or answer something: an unclear rule, an odd interaction, or a
question only a player can answer. The label pings on-call in Discord. Say in a comment what exactly you need to know,
and remove the label once it is answered.

## Before filing an issue

- Trace the problem through the code and try to refute it first. Describe a scenario: cards, steps, wrong result.
- No scenario, only code that looks wrong: `p4:lowest` and `theoretical`, plus the usual labels.
- Card information that shows up because a player did something by hand to keep the game going is usually not a bug.
- Be careful with findings about manual steps mixed with undo. They are easy to get wrong.

## Found in feature or Forge implementation work

An issue that comes out of reviewing feature work or missing Forge implementation gets `p3:low` and
`post-implementation`. That code is still changing, so many of these get overtaken. Once the bulk of it is done, go
through the label again: close what no longer applies and give the rest its real priority.

Normal priority stays for a broken build or tests on `develop`, crashes and stuck games, hidden information shown to
other players, engine bugs that can hit any game, and anything a player reported.

## Labelling untagged work

Any agent that finds an open issue with no priority label, or with neither `bug` nor `enhancement`, assesses it and
adds the missing labels:

1. **Type**: `bug` if existing behaviour is wrong, `enhancement` if it asks for something new.
2. **Priority**, by impact and reach:
   - `p0:urgent` only for breakage that stops games or harms players or data, or when a maintainer says so;
   - `p1:high` for work a person filed or asked for directly, unless they said it can wait;
   - `p2:medium` for roadmap items and ordinary bug reports;
   - `p3:low` for cosmetic or narrow issues, or ones costly to fix for little gain.
3. Remove `needs-triage` once the issue has a priority and a type, and leave a one-line comment saying why it got
   that priority, so a maintainer can overrule it.

A maintainer's label always wins: don't change a priority a person set, but comment if you think it is wrong.

```
gh issue list --state open --search 'no:label'                                   # nothing at all
gh issue list --state open --search '-label:p0:urgent -label:p1:high -label:p2:medium -label:p3:low -label:p4:lowest'
gh issue edit <n> --add-label bug,p2:medium --remove-label needs-triage
```
