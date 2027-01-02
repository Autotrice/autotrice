# Protocol boundary

What the server tells a client as typed fields, so a client never reads the game's prose to drive its interface
([autotrice-web#856](https://github.com/Autotrice/autotrice-web/issues/856)). Stock Cockatrice ignores every field
here: they are all optional or repeated additions, and every older field and prose string is still sent unchanged
(except that cost tokens inside sentences are now words, below).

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
| 48 `commander_returns` | The recipient's own commanders that may go back to the command zone; an unanswered offer lapses when the owner's next turn begins. If that library is shuffled (in the same resolve or later), `position` is omitted (default `-1`) so reconnecting cannot reveal where the commander landed, while the offer itself stays open. | `NoticeState::fill` |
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
| `Event_EffectsChanged` 2 `effect_static_details` | The typed form of each `effects` line, same order, as on `Event_GameStateChanged`. | `effectStaticLines` |
| `Event_CreateToken` 17 `offer_count`, 18 `owner_player_id` | On an offered trigger token (`offer_count`) and when the annotation's "Owner:" note names a player (`owner_player_id`; -1 when none). | `makeCreateTokenEvent` |
| `Event_SetCardAttr` 8 `offer_count` | Sent with every `AttrAnnotation` on a stack trigger. | `setAnnotationFields` |
| `Event_SetCardAttr` 9 `owner_player_id`, 10 `annotation_text` | Sent with every `AttrAnnotation` on one card; `annotation_text` only when it differs. | `setAnnotationFields` |
| `Event_GameLogNotice` 12 `move_notice` | A `RESOLVE_REFUSED` that reports a move (plot, foretell, companion, manual move), not a refusal. | `GameEventStorage::enqueueGameEvent` |

## Fields (web#856 C2): cost parts and prose

| Field | Meaning | Filled by |
| --- | --- | --- |
| `ServerInfo_CostPart` | One part of a cost: `kind`, `amount`, `amount_is_x`, `mana_shards`, `selector`, `description`, `raw`, `text` (English), `selector_text` (noun phrase for card/permanent selector parts) | `costinfo::fillCostParts` (script-only markers with no words, such as `Mandatory`, get no part) |
| `ServerInfo_Prose` | `code`, `args` (the template's %1, %2, ...), `text` | `costinfo::fillProse` |
| `Response_CardSupport.Ability.cost_parts` (10), `has_sacrifice_cost` (11), `has_x_cost` (12) | The ability's `cost`, typed | `costinfo::finishCardSupport` |
| `Response_CardSupport.AltCost.cost_parts` (9) | The alternative cost, typed | `costinfo::finishCardSupport` |
| `Response_CardSupport.ignore_effect_cost` (8) | N of the face's `IgnoreEffectCost$ N` a player may pay (CR 116.2) | `describeCardSupport` |
| `Response_PayCost.has_x_cost` (23) | The printed or priced cost has X | `Server_Player::cmdPayCost` |
| `Response_PayCost.cost_parts` (24), `base_cost_parts` (27) | `cost` and `base_cost`, typed | `Server_Player::cmdPayCost` |
| `Response_PayCost.issue_details` (25), `restriction_refusal_details` (26) | `issues` and `restriction_refusals`, coded, in the same order | `costinfo::addIssue`, `addRestrictionRefusal` |
| `Response_TapForMana.Option.sacrifice_cost_parts` (11) | `sacrifice_cost`, typed | `Server_Player::cmdTapForMana` |

The `cost` fields stay raw script costs. In the sentences (notice reasons, prompt texts and option labels, card support
texts and reasons, `issues`, `restriction_refusals`, trigger annotations) the server writes cost tokens in words.

## Prose codes

`%1`, `%2`, ... are the entries of `args`. Braces such as `{1}` or `{T}` are literal mana and tap symbols. An argument
is the value as the server wrote it (a name, a number, or an English word such as "sacrificed").

| Code | English template |
| --- | --- |
| `cast.already_paid` | this spell was already paid for |
| `cast.alternative_mana_cost` | cast for the alternative mana cost %1 |
| `cast.announce_cost_count` | announce how often each additional cost is paid first |
| `cast.announce_number` | announce the number first |
| `cast.choose_additional_cost` | choose the additional cost first |
| `cast.choose_modes` | choose the spell's modes first |
| `cast.choose_modes_first` | choose the modes first |
| `cast.choose_splice` | choose the splice alternative first |
| `cast.draw_targets` | draw the targets first |
| `cast.kicked_once` | this spell can be kicked once |
| `cast.kicker_not_a_spell` | kicker and Buyback are for spells: pay by hand |
| `cast.kicker_unreadable` | a kicker or Buyback line the server can't read: pay by hand |
| `cast.negative_kicks` | negative kicks |
| `cast.no_buyback` | this spell has no Buyback |
| `cast.no_kicker` | this spell has no kicker |
| `cast.priced_beam_me_up` | priced with its Beam me up cost |
| `cast.priced_escape` | priced with its Escape cost |
| `cast.priced_escape_exile_by_hand` | priced with its Escape cost; exile the other cards by hand |
| `cast.priced_flashback` | priced with its Flashback cost |
| `cast.priced_foretell` | priced with its Foretell cost |
| `cast.priced_jump_start` | priced with its Jump-start cost |
| `cast.priced_madness` | priced with its madness cost |
| `cast.priced_miracle` | priced with its miracle cost |
| `cast.priced_retrace` | priced with its Retrace cost |
| `cast.refused` | %1 |
| `cast.restricted` | %1 |
| `cast.splice_unreadable` | a card spliced onto %1 can't be read: pay by hand |
| `cast.too_many_kicks` | kicks must be at most %1 |
| `cast.two_kicker_costs` | kicker:two-costs: this spell has two kicker costs, pay by hand |
| `cast.without_paying_mana_cost` | cast without paying its mana cost |
| `cast.without_paying_mana_cost_plot` | cast without paying its mana cost (Plot) |
| `cost.assist_available` | another player may pay part of the generic cost (assist) |
| `cost.assisted` | %1 paid {%2} of the cost (assist) |
| `cost.card_moved` | %1 %2 from %3 |
| `cost.choose_alternative` | choose what pays the alternative cost |
| `cost.choose_behold` | choose what to behold and exile |
| `cost.choose_emerge` | choose what to sacrifice for emerge |
| `cost.choose_generic_payers` | choose what pays {1} of the cost |
| `cost.choose_harmonize` | choose the creature to tap for harmonize (none is fine) |
| `cost.counter_source_gone` | the ability's permanent is not on your battlefield; adjust the counters by hand |
| `cost.emerge_reduced` | emerge: %1 is sacrificed, the cost is %2 less |
| `cost.equip_cost_replaced` | paying {0} rather than the equip cost |
| `cost.escape_exile_missing` | Escape: not enough matching cards in your graveyard (%1); exile the cards by hand |
| `cost.face_down_changes_not_applied` | priced as a face-down spell ({3}); cost changes are not applied |
| `cost.face_down_changes_partly_applied` | priced as a face-down spell ({3}); only cost changes naming a face-down cast are applied |
| `cost.hand_exile_reduced` | %1 card(s) exiled from your hand: {2} less each |
| `cost.harmonize_reduced` | harmonize: %1 taps, the cost is %2 less |
| `cost.library_too_small` | your library has fewer than %1 cards to mill; pay the mill cost by hand |
| `cost.loyalty_already_used` | %1 already used a loyalty ability this turn; adjust the counters by hand |
| `cost.loyalty_source_gone` | the loyalty ability's permanent is not on your battlefield; adjust the counters by hand |
| `cost.loyalty_too_few` | %1 does not have enough loyalty counters; adjust the counters by hand |
| `cost.loyalty_x_not_sent` | the loyalty cost has X: send x; adjust the counters by hand |
| `cost.loyalty_x_out_of_range` | X must be between 0 and %1 (the loyalty counters on %2) |
| `cost.may_be_changed` | cost may be changed by %1; check the payment |
| `cost.mill_redirected` | %1 changes where cards go; pay the mill cost by hand |
| `cost.no_loyalty_left` | %1 has no loyalty left; put it into the graveyard (state-based action) |
| `cost.not_enough_counters` | %1 needs %2 %3 counters to remove |
| `cost.objects_pay_generic` | %1 object(s) pay {1} each |
| `cost.opponent_gained_life` | %1 gained %2 life |
| `cost.pay_by_hand` | pay by hand (%1) |
| `cost.permanent_paid` | %1 %2 |
| `cost.question_waiting` | another question is waiting for an answer; answer it, then pay again |
| `cost.revealed` | revealed %1 |
| `cost.self_unpayable` | %1 |
| `cost.source_not_on_battlefield` | the ability's permanent is not on your battlefield |
| `cost.tap_by_hand` | the cost includes {T}; tap it by hand |
| `cost.tapped` | tapped %1 |
| `cost.unattach_card_gone` | the card to unattach is no longer attached |
| `cost.unattach_failed` | %1 could not be unattached |
| `cost.unattached` | paid: %1 came off |
| `cost.uncheckable` | the server can't check this cost (%1); paid as chosen |
| `cost.x_not_sent` | the cost has X: send x to choose it, or pay by hand |
| `mana.floating_colour_restricted` | some floating mana is not spent here: the ability may be paid only with mana of its chosen colour |
| `mana.floating_source_restricted` | some floating mana is not spent here: the spell may use only mana from certain sources |
| `mana.note` | %1 |
| `mana.payment_problem` | %1 |
| `mana.pool_short` | the pool is %1 mana short |
| `mana.restriction_unjudged` | some of the mana has a restriction the server can't judge: confirm it |
| `mana.spending_may_change` | %1 may change how mana can be spent on this; the server can't tell |
| `restriction.lot` | %1 %2 from %3 %4 only for %5 |
| `restriction.paid_anyway` | %1 pays only for %2; paid anyway |
| `restriction.paid_anyway_ignored` | %1 pays only for %2; paid anyway (the caster chose to ignore the restriction) |
| `restriction.paid_anyway_unknown` | %1 pays only for %2; the server can't tell whether it may pay for this, paid anyway |
| `restriction.pool_restricted` | %1 mana in the pool is restricted and can't pay for this on its own |
| `restriction.source_only` | %1's mana pays only for %2 |
| `restriction.source_unknown` | %1's mana pays only for %2; the server can't tell whether it may pay for this |
