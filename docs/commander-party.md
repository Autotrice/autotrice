# Commander Party

Commander Party is a WPN event series that plays Commander with an extra layer of rules: each player
gets a party (faction) card, and the pod shares a play aid that changes the game as it goes (a season
wheel, a haunted-house map, robbable locales, rings filling, a racetrack...).

Autotrice runs it as a Commander-rules game with a ruleset selected at creation:

- `Command_CreateGame.commander_party_ruleset` names a ruleset. It needs `commander_rules`, and the
  server refuses an unknown id. The id is echoed in `ServerInfo_Game`.
- `ServerInfo_Room.commander_party_rulesets` lists the ids and names this server offers, so the
  create-game dialog can show a picker without a second copy of the catalog.
- `Event_GameStateChanged.commander_party` carries the ruleset's definition (party cards, board
  spaces, counter and status names, all with their text) and the table's state: each player's party
  card, status, counters and board marker, plus the shared position and counters.
- `Command_CommanderParty` (`COMMANDER_PARTY`, 1363) is how the table acts on it: `CHOOSE_CARD`,
  `SET_POSITION`, `ADVANCE_POSITION`, `SET_COUNTER`, `SET_PLAYER_COUNTER`, `SET_STATUS`,
  `MOVE_COUNTERS`.

The party card a player picks becomes a token in their command zone (like the Ring), so it is visible
to everyone and its text travels with it. Picking is permanent for the game and duplicates are
allowed: the physical scarcity of faction cards is an event detail, not a rule.

## The ruleset catalog

`libcockatrice_rules/libcockatrice/rules/commander_party.json` is the catalog. It is embedded at
configure time (`commander_party_json.h.in`) and parsed into `rules::party::PartyRulesetDef` (see
`commander_party.h`); tests in `tests/rules/commander_party_catalog_test.cpp` check that every entry
is usable. Adding a ruleset is a data edit plus a test run, no server change.

Each entry has an id, name, set code and summary, a board (name, position label, setup text, whether
the marker wraps, whether each player has a marker, whether there is a marker at all), spaces, party
cards, counters and statuses.

## Coverage and honesty

Rulesets cover every past Commander Party whose materials are public, from Innistrad: Double Feature
(2022) to The Hobbit (2026). WPN publishes play aids as images and PDFs, and some faction card text
has never been published. A card or space whose own wording is unavailable carries a summary with
`documented: false`; the UI labels those "Summary". Nothing invents rules text.

Because the exact text of most party cards is natural language, the tracker (party cards, board
position, counters, statuses) is fully server-backed, while automated effects are opt-in per piece:
a party card may carry a Forge-style `script` under a token-script key, and the server then adds its
statics, triggers and replacements as a permanent effect. A piece without a script is played by hand,
which is the same "when unsure, leave it manual" rule as the rest of the rules automation
([rules-design-approach.md](rules-design-approach.md)).

The source research for each ruleset, with per-event citations and what is unverified, lives in
`cockatrice-plans/commander-party-rulesets.md`.
