# Protocol boundary

What the server tells a client as typed fields, so a client never reads the game's prose to drive its interface
([autotrice-web#856](https://github.com/Autotrice/autotrice-web/issues/856)). Stock Cockatrice ignores every field
here: they are all optional or repeated additions, and every older field and prose string is still sent unchanged.

## Rules for clients

1. The web client never tokenizes Forge `Cost$` strings, never splits or regex-matches server prose (`eot_buffs`,
   `effect_statics`, annotations, notice reasons), and never reads `game.messages` to drive the interface.
2. An `Event_GameStateChanged` with `is_full_state` true is the whole picture: an absent repeated field is empty.
   Without it the event is partial, and an absent field means nothing changed.

## Fields (web#856 C1)

### `Event_GameStateChanged`

Filled by `Server_Game::fillRulesGameState`, through `NoticeState::fill` (`server_notice_state.cpp`) for 44-49. What
`NoticeState` holds comes from the `Event_GameLogNotice` events the game sends; each entry is dropped once the board
no longer supports it.

| Field | Meaning | Filled by |
|---|---|---|
| 37 `effect_static_details` | The typed form of each `effect_statics` line, same order. `card_text` is card-script words only. A face-down card is never named, here or in `effect_statics`. | `effectStaticLines` |
| 43 `is_full_state` | This event is a full snapshot. | `createGameStateChangedEvent`, `createGameJoinedEvent` |
| 44 `lethal_alerts` | Players at a losing state that has been announced. `EMPTY_LIBRARY` is cleared when a draw is undone or the resolve/snapshot entry that raised it is undone. | `NoticeState::fill` |
| 45 `game_end_effects` | A card that says a player wins or loses; dropped when the resolve that raised it is undone. | `NoticeState::fill` |
| 46 `partial_reminder` | The last spell was only partly resolved by the server, redacted per recipient as the notice was; dropped when the next turn begins, when an undo takes back that resolve (matched by its controller and card, whoever undoes) or when a rewind goes back past the point it was raised. | `NoticeState::fill` |
| 47 `resolve_refusals` | Stack objects the server refused to resolve, redacted per recipient as the notice was; `player_id` is the owner of the spell, since card ids are only unique per player. Cleared when the card leaves its stack so a later recast never inherits an older refusal. A refusal about a card that is not on a stack is only in the log. | `NoticeState::fill` |
| 48 `commander_returns` | The recipient's own commanders that may go back to the command zone; an unanswered offer lapses when the owner's next turn begins. Once that library is shuffled, `position` is omitted (default `-1`) so reconnecting cannot reveal where the commander landed, while the offer itself stays open. | `NoticeState::fill` |
| 49 `saga_sacrifices` | The recipient's own finished Sagas waiting to be sacrificed, rechecked with `sagaChaptersAwaitingSacrifice` so undoing a final chapter drops the offer. | `NoticeState::fill` |

### Other messages

| Message and field | Meaning | Filled by |
|---|---|---|
| `Event_PlayerOrderChanged` 3 `player_ids` | The turn order as player ids, in step with the names. | `Server_Game` player-order event |
| `ServerInfo_Card` 57 `goaded_by_player_ids` | The goading players, in step with `goaded_by`. | `Server_Card::getInfo` |
| `ServerInfo_Card` 58 `owner_player_id` | The player the card's "Owner:" note names; -1 when none. | `Server_Card::getInfo` |
| `ServerInfo_Card` 59 `eot_summary` | The typed form of `eot_buffs`. | `BuffStore::eotSummaryInfoOf` |
| `ServerInfo_Card` 60 `annotation_text` | The annotation without the "Owner:" line and the " xN" offer count; set when it differs. | `annotationDisplayText` |
| `CardEffects` 8 `goaded_by_player_ids`, 9 `eot_summary` | As above, on `Event_CardEffectsChanged`. | `server_keyword_statics.cpp` |
| `Event_SetCardAttr` 5-7 `exiled_by_player_id`, `exiled_by_card_id`, `exiled_until_leaves` | Sent with `AttrExiledBy`; -1, -1, false when the link is gone. | `exileby::sync` |
| `Event_SetCardAttr` 8 `offer_count` | Sent with every `AttrAnnotation` on a stack trigger. | `setAnnotationFields` |
| `Event_SetCardAttr` 9 `owner_player_id`, 10 `annotation_text` | Sent with every `AttrAnnotation` on one card; `annotation_text` only when it differs. | `setAnnotationFields` |
| `Event_GameLogNotice` 12 `move_notice` | A `RESOLVE_REFUSED` that reports a move (plot, foretell, companion, manual move), not a refusal. | `GameEventStorage::enqueueGameEvent` |
