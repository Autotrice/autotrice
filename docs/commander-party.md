# Commander Party

Commander Party is a WPN event series: Commander plus a party (faction) card per player and a shared play aid that
changes the game as it goes (a season wheel, a haunted-house map, a racetrack...).

Autotrice runs it as a Commander-rules game with a ruleset chosen at creation:

- `Command_CreateGame.commander_party_ruleset` names a ruleset. It needs `commander_rules`, and the server refuses
  an unknown id. `ServerInfo_Game` echoes the id.
- `ServerInfo_Room.commander_party_rulesets` lists the ids and names this server offers, so the create-game dialog
  needs no copy of the catalog.
- `Event_GameStateChanged.commander_party` carries the ruleset's definition (party cards, board spaces, counter and
  status names, with their text) and the table's state: each player's party card, status, counters and board
  marker, plus the shared position and counters.
- `Command_CommanderParty` (`COMMANDER_PARTY`, 1368) is how the table acts on it: `CHOOSE_CARD`, `SET_POSITION`,
  `ADVANCE_POSITION`, `SET_COUNTER`, `SET_PLAYER_COUNTER`, `SET_STATUS`, `MOVE_COUNTERS`.

The chosen party card becomes a token in its player's command zone (like the Ring), visible to everyone with its
text. The choice is permanent for the game, and duplicates are allowed.

## The ruleset catalog

`libcockatrice_rules/libcockatrice/rules/commander_party.json` is the catalog. It is embedded at configure time
(`commander_party_json.h.in`) and parsed into `rules::party::PartyRulesetDef` (`commander_party.h`).
`tests/rules/commander_party_catalog_test.cpp` checks that every entry is usable. Adding a ruleset is a data edit
plus a test run, no server change.

Each entry has an id, name, set code and summary, a board (name, position label, setup text, whether the marker
wraps, whether each player has a marker, whether there is a marker at all), spaces, party cards, counters and
statuses.

## Unpublished text and automation

The catalog covers every past Commander Party with public materials, from Innistrad: Double Feature (2022) to The
Hobbit (2026). Some faction card and space text has never been published. Such a piece carries a summary with
`documented: false`, and the UI labels it "Summary". Never invent rules text.

The tracker (party cards, board position, counters, statuses) is fully server-backed. Automated effects are opt-in
per piece: a party card may carry a Forge-style `script` under a token-script key, and the server adds its statics,
triggers and replacements as a permanent effect. A piece without a script is played by hand
([rules-design-approach.md](rules-design-approach.md), "when unsure, leave it manual").

Each catalog entry records whether its text is fully documented (`documented: true`) or a summary of unpublished text
(`documented: false`); the catalog is the source of truth for what the server offers and what the UI shows.
