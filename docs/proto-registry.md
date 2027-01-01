# Protocol number registry

Numbers in use on `develop`. `proto_numbers_test` (`tests/protocol/check_proto_numbers.cmake`) scans every `.proto`
under `libcockatrice_protocol` and fails on a repeated `extend` number within one extendee, or a repeated value
inside one enum. It does not read this file, so update the file yourself when you add a number.

Numbers reserved by unmerged branches are not listed here; check open PRs before picking one.

## In use

| Extendee / enum | Numbers | Messages |
|---|---|---|
| `Response.ResponseCode` | 40 | `RespAccountHasNoEmail` |
| `extend GameCommand` | 1206 | `Command_SetPlayerOrder` |
| | 1300 | `Command_SetDesignation` |
| | 1301 | `Command_ResolveCard` |
| | 1302 | `Command_UndoResolve` |
| | 1303 | `Command_PromptResponse` |
| | 1304 | `Command_QueryValidTargets` |
| | 1310 | `Command_DeclareAttacker` |
| | 1311 | `Command_DeclareBlocker` |
| | 1312 | `Command_ConfirmCombat` |
| | 1342 | `Command_QueryCardSupport` |
| | 1340 | `Command_ActivateAbility` |
| | 1350 | `Command_TapForMana` |
| | 1351 | `Command_UndoMana` |
| | 1352 | `Command_PayCost` |
| | 1313 | `Command_DealCombatDamage` |
| | 1360 | `Command_SetPhaseStops` |
| | 1362 | `Command_SetFreeformBattlefield` |
| | 1365 | `Command_SetCardPrinting` |
| | 1366 | `Command_ProposeShortcut` |
| | 1367 | `Command_StopShortcut` |
| | 1368 | `Command_CommanderParty` |
| | 1370, 1371 | `Command_AddTestPlayer`, `Command_RemoveTestPlayer` (TEST-PLAYERS) |
| | 1372 | `Command_KeepHandSize` |
| | 1373 | `Command_KeepHand` |
| `extend Response` | 1300 | `Response_ValidTargets` |
| | 1305 | `Response_CardSupport` |
| | 1310 | `Response_TapForMana` (`TAP_FOR_MANA`) |
| | 1311 | `Response_CombatDamagePlan` |
| | 1312 | `Response_PayCost` (`PAY_COST`) |
| | 1317 | `Response_AddTestPlayer` (`ADD_TEST_PLAYER`, TEST-PLAYERS) |
| | 1118 | `Response_Draft` (`DRAFT`) |
| `extend RoomCommand` | 1007-1010 | `Command_DraftStart`, `Command_DraftSubmitPacks`, `Command_DraftPick`, `Command_DraftStatus` |
| `extend GameEvent` | 2020 | `Event_ChangeZoneProperties` |
| | 2021 | `Event_ReverseTurn` |
| | 2022 | `Event_GameLogNotice` |
| | 2023 | `Event_PlayerOrderChanged` |
| | 2024 | `Event_PromptRequest` |
| | 2025 | `Event_PromptClosed` |
| | 2030 | `Event_CombatChanged` |
| | 2040 | `Event_StackChanged` |
| | 2041 | `Event_ResolveHistoryChanged` |
| | 2055-2056 | `Event_DraftStarted`, `Event_DraftState` |
| `Event_GameLogNotice.NoticeType` | 1-14 | `UNDO_DRAW_FAILED` through `TRIGGER_OFFERED` |
| | 15 | `LIBRARY_LOOKED` |
| | 20-22 | `COMBAT_DAMAGE_DEALT`, `COMBAT_REFUSED`, `COMBAT_DAMAGE_UNDONE` |
| | 30-31 | `LETHAL_DAMAGE`, `LOYALTY_ZERO` |
| | 35 | `TRIGGER_FLOOD_CAPPED` |
| | 36-38 | `SBA_LEGEND_RULE`, `SBA_ZERO_TOUGHNESS`, `SBA_UNATTACHED_AURA` |
| | 39 | `EOT_BUFFS_CLEARED` |
| | 40 | `ABILITY_ACTIVATED` |
| | 41 | `SPELL_COUNTERED` |
| | 42 | `LIBRARY_SEARCHED` |
| | 43 | `ENTERED_TAPPED` |
| | 44-47 | `MANA_ADDED`, `MANA_REFUSED`, `MANA_UNDONE`, `UNDO_MANA_FAILED` |
| | 48 | `COMMANDER_PAIRING` |
| | 49 | `COST_PAID` |
| | 50 | `AURA_ATTACHED` |
| | 51 | `PHASE_STOP` |
| | 52 | `ZONE_ALL_CAPPED` |
| | 53 | `GRAVEYARD_CARD_MOVED` |
| | 54 | `GRAVEYARD_REDIRECTED` |
| | 55 | `SBA_SAGA_SACRIFICE` |
| | 56 | `CONTROL_CHANGED` |
| | 57 | `EFFECT_STATICS_ENDED` |
| | 58 | `REGENERATED` |
| | 59 | `CYCLED` |
| | 60 | `DAMAGE_PREVENTED` |
| | 61 | `ALT_CAST_EXILED` |
| | 62 | `DIG_UNTIL` |
| | 63 | `ENTERED_ATTACKING` |
| | 64 | `ALT_COST_PAID` |
| `CardAttribute` | 1-8 | `AttrTapped` through `AttrDamage` |
| | 10 | `AttrActiveFace` |
| `Command_MoveCard` field | 9 | `intent` (explicit move intent: cast, plot, foretell, companion) |
| `CardToMove` field | 5 | `active_face` |
| | 10, 11 | `free_x`, `free_y` (FREEFORM) |
| `ServerInfo_Card` fields | 18 | `damage` |
| | 51, 52 | `goaded_by`, `must_attack` (ATTACK-REQ) |
| | 56 | `mana` (MANA-SUMMARY) |
| | 21 | `active_face` |
| | 22 | `eot_buffs` |
| | 23 | `granted_keywords` |
| | 24 | `chosen` |
| | 25 | `copy_of` |
| | 28 | `ability_token` |
| | 29 | `ability_source_id` |
| | 30 | `ability_index` |
| | 40, 41 | `free_x`, `free_y` (FREEFORM) |
| `Event_MoveCard` fields | 20, 21 | `free_x`, `free_y` (FREEFORM) |
| `Event_GameStateChanged` field | 30 | `phase_stops` |
| | 31 | `effect_statics` |
| | 33 | `extra_turn_players` |
| | 34 | `skip_turn_players` |
| | 35 | `extra_phases` |
| `ServerInfo_PlayerProperties` field | 15, 16 | `dungeons_completed_count`, `completed_dungeons` |
| | 18 | `shared_address_count` (SHARED-IP) |
| | 19, 20 | `test_player`, `test_player_controller_id` (TEST-PLAYERS) |
| | 40 | `commander_party` |
| | 41 | `resolve_history` (QOL-UNDO-TO-POINT) |
| | 23 | `kept_opening_hand` |
| `Command_ResolveCard` field | 2 | `face_name` |
| `Command_UndoResolve` field | 1 | `to_record_id` (QOL-UNDO-TO-POINT) |
| `Command_FlipCard` field | 5 | `pay_cost` (KW-MORPH) |
| `ServerInfo_Game` field | 25 | `rules_capabilities` |
| | 22 | `draft_event` (DRAFT-COMMANDER) |
| `Command_CreateGame` field | 19 | `draft_event` (DRAFT-COMMANDER) |
| `CommandContainer` field | 11 | `acting_player_id` (TEST-PLAYERS) |
| `Event_ServerIdentification` field | 13 | `supports_test_players` (TEST-PLAYERS) |
| `Event_ServerIdentification` field | 14 | `server_codename` (release-flower-names) |

The older core ranges (1000-1036 for game commands and so on) are not repeated here; the test covers them.
The `extend` blocks for `Response`, `SessionCommand`, `ModeratorCommand` and the rest are likewise checked per
extendee, so the same number may appear under different extendees.

## Adding a number

1. Pick a number nobody has reserved in an open PR.
2. Add it to the table above in the same change that adds the `.proto` line.
3. Run `ctest --test-dir build -R proto_numbers_test`.

- PROMPT-S5 (divided-damage): no global numbers. Reuses ServerInfo_Prompt.Kind DIVIDE = 5; message-local ServerInfo_Prompt.Option field 7 `suggested`.
- CAP-CYCLE (cycle-capability): no global numbers. Message-local Response_CardSupport.Ability field 7 `is_cycling` (hand keyword ability; activate with zone hand, cycle, ability_index).
- COPY-S1b (copy-permanent): ServerInfo_Card field 25 `copy_of`. No others.
- PROMPT-S6 (unless-pays): ServerInfo_Prompt.Kind UNLESS_PAY = 7 (options `pay` / `decline`, answered by responder_player_id). No others.
- X-PAID (x-paid): message-local only: Command_PayCost field 6 x, Command_ActivateAbility field 7 x, Response_PayCost field 15 x_paid. No global numbers.
- ALT-S3 (kicker): message-local only: Command_PayCost field 7 kicks, field 8 buyback; Response_PayCost field 16 kicks_paid, field 17 buyback_paid. No global numbers.
- SICK-STATE (sick-state): CardAttribute AttrSummoningSick = 11; ServerInfo_Card field 26 `summoning_sick`, field 27 `has_haste`. No others.
- ISSUE-REPORT (branch issue-report, 2026-12-05): SessionCommand ext 1038 Command_ReportIssue (REPORT_ISSUE = 1038 in session_commands.proto); Response ext 1109 Response_ReportIssue (REPORT_ISSUE = 1109 in response.proto). Message-local: both messages' fields, Response_ReportIssue.Status. No others.
- MANA-OPTIONS (painland / multi-ability secondary effects): message-local only: Response_TapForMana field 7 `detailed_options` (`Option` message with `ability_index`, `mana`, `amount`, `self_damage`, `life_cost`, `sacrifices_self`, `trigger_damage`), and `Command_TapForMana.ability_index = -1` for auto-selecting across activatable mana abilities. No global numbers.
- ABILITY-MARK (ability-mark): ServerInfo_Card fields 28 `ability_token`, 29 `ability_source_id`, 30 `ability_index`. Message-local: Event_CreateToken fields 12-14 (same names), Event_GameLogNotice field 7 `source_card_id`. No others.
- ALT-COST (alt-cost): message-local only: Command_PayCost field 9 alt_cost; Response_PayCost field 18 alt_cost_paid. No global numbers.
- CAST-OPTION (cast-option): message-local only: Command_PayCost field 14 `cast_option`, Response_PayCost field 21 `cast_option`, Response_CardSupport.AltCost fields 6-8 `option`, `kind`, `zone`. No global numbers.
- PICK-AMOUNTS (per-option bounded amount prompt, e.g. MoveCounter CounterNum$ Any): message-local only: ServerInfo_Prompt.Kind PICK_AMOUNTS = 8, ServerInfo_Prompt.Option field 8 `max` (reuses `Command_PromptResponse.amount` and `ServerInfo_Prompt.Option.suggested`). No global numbers.
- ALT-COST-PICK (alt-cost-pick): no new numbers. Reuses ServerInfo_Prompt.Kind PICK_CARDS = 2 / PICK_MODE = 3 and Command_PayCost.alt_cost = 9 (the pick is asked with a prompt, not a new field).
- ALT-COST-ADVERTISE (alt-cost-advertise): NoticeType 64 `ALT_COST_PAID`. Message-local Response_CardSupport field 6 `alt_costs`, nested Response_CardSupport.AltCost fields 1-5 (index, text, cost, automated, reason).
- LIFE-END (life-end): NoticeType 65 `GAME_END_EFFECT`. No others.
- PLAY-PERMISSION (play-permission, 2026-12-06): NoticeType 66 `LAND_PLAY_LIMIT`; ServerInfo_PlayerProperties field 13 `play_state`. Message-local: new serverinfo_play_state.proto (ServerInfo_PlayPermission fields 1-6, ServerInfo_PlayState fields 1-3). No others.
- IMPULSE (impulse, 2026-12-06): no new numbers. ServerInfo_PlayPermission.Duration value 4 `UNTIL_END_OF_YOUR_NEXT_TURN`.
- PHASING (phasing, 2026-12-06): CardAttribute AttrPhasedOut = 12; ServerInfo_Card field 42 `phased_out`; NoticeType 70 `PHASED_OUT`, 71 `PHASED_IN`. No others.
- FREEFORM-PROP (freeform-prop, 2026-12-06): GameCommand ext 1362 `Command_SetFreeformBattlefield` (SET_FREEFORM_BATTLEFIELD); ServerInfo_PlayerProperties field 14 `freeform_battlefield`. No others.
- GRANTED-ABILITIES-S2 (branch granted-abilities-s2, 2026-12-06): message-local only: Command_TapForMana field 4 `ability_key`; Response_TapForMana field 8 `ability_key`, Response_TapForMana.Option field 8 `ability_key`. No global numbers.
- MANA-OPTION-COST (branch land-mana-options-with-granted, 2026-12-30): message-local only: Response_TapForMana.Option field 10 `mana_cost`. No global numbers.
- MULTI-LAND-TAP (fix-4300-tap-several-per-land-colour, 2026-12-27): message-local only: Response_TapForMana field 11 `card_id` echoes the permanent the answer is about, so a client tapping several lands at once can match each per-land prompt or result. No global numbers.
- I009-STACK (i009-stack, 2026-12-06): NoticeType 68 `SPELL_LEFT_STACK`. No others.
- DECK-SUBMIT (branch deck-submit, 2026-12-06): SessionCommand ext 1039 Command_SubmitPriorityDeck (SUBMIT_PRIORITY_DECK = 1039 in session_commands.proto); Response ext 1110 Response_SubmitPriorityDeck (SUBMIT_PRIORITY_DECK = 1110 in response.proto). Message-local: both messages' fields, Response_SubmitPriorityDeck.Status. No others.
- SUBMIT-QUEUE (branch deck-submit, 2026-12-06): SessionCommand ext 1040 Command_SubmitIssueReport (SUBMIT_ISSUE_REPORT = 1040); AdminCommand ext 1017 Command_ListSubmissions (LIST_SUBMISSIONS = 1017), ext 1018 Command_AckSubmissions (ACK_SUBMISSIONS = 1018); Response ext 1111 Response_SubmitIssueReport (SUBMIT_ISSUE_REPORT), 1112 Response_ListSubmissions (LIST_SUBMISSIONS), 1113 Response_AckSubmissions (ACK_SUBMISSIONS). Message-local: Command_SubmitPriorityDeck field 6 banner_card (commander now optional), Response_SubmitPriorityDeck field 5 item_id.
- DECK-SYNC (branch deck-sync, 2026-12-06): SessionCommand ext 1050 Command_FetchExternalDeck (FETCH_EXTERNAL_DECK = 1050 in session_commands.proto); Response ext 1120 Response_FetchExternalDeck (FETCH_EXTERNAL_DECK = 1120 in response.proto). Message-local: both messages' fields, Response_FetchExternalDeck.Status. No others.
- MANUAL-TOKEN-TYPES (branch manual-token-types, 2026-12-06): message-local only: Command_CreateToken field 14 types. No global numbers.
- CAST-RESTRICT (cast-restrict, 2026-12-06): NoticeType 72 `CAST_RESTRICTED`. No others.
- SUBMIT-DB (branch submit-db, 2026-12-06, supersedes the admin part of SUBMIT-QUEUE): SessionCommand ext 1041 Command_ListSubmissions (LIST_SUBMISSIONS = 1041, any user); ModeratorCommand ext 1020 Command_AckSubmissions (ACK_SUBMISSIONS = 1020); Response ext 1114 Response_ListSubmissions, 1115 Response_AckSubmissions. AdminCommand 1017/1018 and Response 1112/1113 removed. Message-local: Command_ListSubmissions fields 2-5 (kind, status, since, offset), Response_ListSubmissions Item fields 6-8 and field 3 total.
- HASTE-SICKNESS (HASTE-SICKNESS, 2026-12-06): CardAttribute AttrHasHaste = 13. No others.
- CONT-ADDABILITY (branch cont-addability, 2026-12-06): message-local only: Command_ActivateAbility field 8 `ability_key`. No global numbers.
- OPT-ATTACK-COST (opt-attack-cost, 2026-12-06): ServerInfo_Card field 43 `exerted`. No others.
- ALTER-ATTRIBUTE (alter-attribute, 2026-12-07): ServerInfo_Card field 44 `suspected`. No others.
- TRIGGER-MODES-4 (trigger-modes-4, 2026-12-07): ServerInfo_Card field 45 `unlocked_doors` (repeated string). No others.
- KW-MORPH (kw-morph): message-local only: Command_FlipCard field 5 `pay_cost`. No global numbers.
- IN-GAME-PRINTING (in-game-card-printing, 2026-12-12): GameCommand ext 1365 `Command_SetCardPrinting` (SET_CARD_PRINTING = 1365); GameEvent ext 2054 `Event_SetCardPrinting`. No others.
- ASCEND-BLESSING (branch ascend-citys-blessing, 2026-12-11): message-local only: Command_SetDesignation::CITYS_BLESSING = 3, Command_SetDesignation field 3 `clear`; ServerInfo_PlayerProperties field 17 `citys_blessing`. No global numbers.
- RESEND-ACTIVATION (branch resend-activation, 2026-12-12): SessionCommand ext 1046 `Command_ResendActivation` (RESEND_ACTIVATION = 1046 in session_commands.proto). Message-local: Event_ServerIdentification field 7 `supports_resend_activation`. No others.
- PREPARED-2 (prepared-enters, 2026-12-13): ServerInfo_Card field 47 `prepared`. No others.
- PROXY-ART (branch proxy-art, 2026-12-13): SessionCommand ext 1047 `Command_UploadProxyArt`, 1048 `Command_GetProxyArt`, 1049 `Command_ListMyProxyArt`, 1051 `Command_DeleteProxyArt` (UPLOAD_PROXY_ART, GET_PROXY_ART, LIST_MY_PROXY_ART, DELETE_PROXY_ART in session_commands.proto); Response ext 1121 `Response_UploadProxyArt`, 1122 `Response_GetProxyArt`, 1123 `Response_ListMyProxyArt` (response.proto). Message-local: Event_ServerIdentification field 8 `supports_proxy_art`. No others.
- CYCLE-OFFER (branch cycle-offer, 2026-12-12): message-local only: Command_QueryCardSupport field 3 `card_id` (a card in the asking player's own hand; ignored otherwise). No global numbers.
- MANA-BLOCK (F4 S4): message-local only: Command_PayCost 10 force, 11 understands_restriction_refusal; Response_PayCost 19 restriction_refusals, 20 restricted_pool. No global numbers.
- PREPARED-3 (prepared-cast-copy, 2026-12-13): message-local only: Command_ActivateAbility field 9 `cast_prepared`. No global numbers.
- SERVER-ICON (feat/server-icon): SessionCommand ext 1052 `Command_GetServerIcon` (`GET_SERVER_ICON = 1052` in `session_commands.proto`); AdminCommand ext 1024 `Command_SetServerIcon` (`SET_SERVER_ICON = 1024` in `admin_commands.proto`); Response ext 1124 `Response_GetServerIcon`, 1125 `Response_SetServerIcon` (`response.proto`); SessionEvent ext 1011 `Event_ServerIcon` (`SERVER_ICON = 1011` in `session_event.proto`). Message-local: `Event_ServerIdentification` fields 9 `supports_server_icon`, 10 `server_icon_hash`. No others.
- PLAYMAT-ART (feat/playmat-art): SessionCommand ext 1053 `Command_UploadPlaymatArt`, 1054 `Command_GetPlaymatArt`, 1055 `Command_ListMyPlaymatArt`, 1056 `Command_DeletePlaymatArt` (`UPLOAD_PLAYMAT_ART`, `GET_PLAYMAT_ART`, `LIST_MY_PLAYMAT_ART`, `DELETE_PLAYMAT_ART` in `session_commands.proto`); Response ext 1126 `Response_UploadPlaymatArt`, 1127 `Response_GetPlaymatArt`, 1128 `Response_ListMyPlaymatArt` (`response.proto`). Message-local: `Event_ServerIdentification` field 11 `supports_playmat_art`. No others.
- TRIGGER-GROUP-1 (train-sg1a-trigger-groups, 2026-12-17): ServerInfo_Card field 50 `offer_count`. Event_GameLogNotice TRIGGER_OFFERED now sets the existing `value` (no new number). No others.
- TRIGGER-GROUP-2 (train-sg1b-group-resolve-n, 2026-12-17): NoticeType 73 `OFFER_GROUP_STOPPED`. Message-local: Command_ResolveCard field 3 `count`, Event_GameLogNotice field 9 `remaining`. No others.
- SHORTCUT-L1 (train-sl1-single-command-repeat, 2026-12-17): GameCommand ext 1366 `Command_ProposeShortcut` (PROPOSE_SHORTCUT), 1367 `Command_StopShortcut` (STOP_SHORTCUT); NoticeType 74 `SHORTCUT_DONE`, 75 `SHORTCUT_REFUSED`. Message-local: Command_ProposeShortcut fields 1-3. No others.
- CARD-SUPPORT-ZONE (train-u5s-cardsupport-zone-key, 2026-12-18): message-local only: Response_CardSupport.Ability fields 8 `zone`, 9 `ability_key`. No global numbers.
- U6S-VALID-MINMAX (train-u6s-validtargets-minmax, 2026-12-18): message-local only: Response_ValidTargets fields 6 `min_targets`, 7 `max_targets`. No global numbers.
- SHARED-IP (shared-ip, 2026-12-18): message-local only: ServerInfo_PlayerProperties field 18 `shared_address_count`. No global numbers.
- DRAFT-COMMANDER (draft-commander, 2026-12-18): Command_CreateGame field 19 `draft_event`; ServerInfo_Game field 22 `draft_event`; RoomCommand ext 1007-1010 `Command_DraftStart`/`SubmitPacks`/`Pick`/`Status`; Response ext 1118 `Response_Draft` (DRAFT); GameEvent ext 2055 `Event_DraftStarted`, 2056 `Event_DraftState`. Message-local: the draft messages' fields and `Response_Draft.Status`. No others.
- COMMANDER-PARTY (commander-party, 2026-12-19): GameCommand ext 1368 `Command_CommanderParty` (COMMANDER_PARTY); Event_GameStateChanged field 40 `commander_party`; Command_CreateGame field 26 `commander_party_ruleset`; ServerInfo_Game field 26 `commander_party_ruleset`; ServerInfo_Room field 13 `commander_party_rulesets`; new serverinfo_commander_party.proto (message-local). No others.
- QOL-TRIGGER-MERGE (qol-trigger-group-merge, 2026-12-20): NoticeType 76 `OFFERS_MERGED`. Message-local: Command_ResolveCard field 4 `merge`. No others.
- QOL-UNDO-TO-POINT (qol-undo-to-point, 2026-12-20): GameEvent ext 2041 `Event_ResolveHistoryChanged`; Event_GameStateChanged field 41 `resolve_history`; Command_UndoResolve field 1 `to_record_id`; new event_resolve_history_changed.proto (message-local ServerInfo_ResolveHistoryEntry). No others.
- UNDO-S4 (feat/undo-rewind-vote, 2026-12-20): GameCommand ext 1369 `Command_RewindVote` (REWIND_VOTE); GameEvent ext 2058 `Event_RewindRequested`, 2059 `Event_RewindApprovalAsked`, 2060 `Event_RewindResolved`; new command_rewind_vote.proto, event_rewind_vote.proto. No others.
- CREATE-TOKEN-COUNT (fix-2102-createtoken-count, 2026-12-21): message-local only: Command_CreateToken field 16 `count`. No global numbers.
- TEST-PLAYERS (feat-2325-test-players, 2026-12-21): GameCommand ext 1370 `Command_AddTestPlayer` (ADD_TEST_PLAYER), 1371 `Command_RemoveTestPlayer` (REMOVE_TEST_PLAYER); Response ext 1317 `Response_AddTestPlayer` (ADD_TEST_PLAYER); CommandContainer field 11 `acting_player_id`; ServerInfo_PlayerProperties fields 19 `test_player`, 20 `test_player_controller_id`; Event_ServerIdentification field 13 `supports_test_players`. New command_test_player.proto, response_add_test_player.proto (message-local). No others.
- TARGET-META (target-meta, 2026-12-21): message-local only: Response_ValidTargets.CardRef field 4 `ward_costs`; Response_ValidTargets fields 8 `prompt_text`, 9 `target_zones`, 10 `allow_duplicate_targets`. No global numbers.
- HAND-SIZE-HOLD (feat/hand-size-hold, 2026-12-21): GameCommand ext 1372 `Command_KeepHandSize` (KEEP_HAND_SIZE); NoticeType 77 `HAND_SIZE_KEPT`; Event_GameLogNotice field 10 `limit`; Event_GameStateChanged field 42 `hand_size_hold` (new message `HandSizeHold`, message-local). No others.
- MULTI-TARGET-SLOTS (multi-target-slots, 2026-12-21): message-local only: Response_ValidTargets.TargetSlot (fields 1-9) and Response_ValidTargets field 11 `target_slots`. No global numbers.
- EXILED-BY (feat/exiled-by-link, 2026-12-24): CardAttribute AttrExiledBy = 14; ServerInfo_Card fields 53 `exiled_by_player_id`, 54 `exiled_by_card_id`, 55 `exiled_until_leaves`. No others.
- CASTABLE-REASON (feat/castable-zone-reason, 2026-12-24): message-local only: ServerInfo_PlayPermission field 7 `reason` (enum Reason 1-15); Duration values 5 `UNTIL_YOUR_NEXT_END_STEP` and 6 `UNTIL_END_OF_COMBAT_OF_YOUR_NEXT_TURN` (already used by the server). No global numbers.
- T8-616 (train-t8-616-other-static-restrictions, 2026-12-25): message-local only: Command_ActivateAbility field 11 `ignore_effect`. No global numbers.
- OPPONENT-RESOLVES (opp-resolve, 2026-12-27): message-local only: Command_ResolveCard fields 5 `player_id`, 6 `expected_offer_count`; StackEntry field 3 `resolver_player_id`; Event_GameLogNotice field 11 `resolved_by_player_id`; ServerInfo_ResolveHistoryEntry field 13 `resolved_by_player_id`. No global numbers.
- ATTACK-REQ (attack-requirements-4306, 2026-12-27): ServerInfo_Card fields 51 `goaded_by` (repeated string), 52 `must_attack`; Event_CardEffectsChanged.CardEffects fields 5 `goaded_by`, 6 `must_attack`; Command_NextTurn field 1 `force`; Command_SetActivePhase field 2 `force`. No global numbers.
- PLAY-DURATION (play-duration, 2026-12-27): message-local only: ServerInfo_PlayPermission.Duration values 5 `UNTIL_YOUR_NEXT_END_STEP`, 6 `UNTIL_END_OF_COMBAT_OF_YOUR_NEXT_TURN`. No global numbers.
- AUTO-TAP (feat/auto-tap, 2026-12-29): message-local only: Command_PayCost field 15 excluded_source_ids; Response_PayCost field 22 auto_tap (AutoTapPlan / AutoTapStep). No global numbers.
- WEB856-C1 (feat-856-c1-notice-state, 2027-01-01): message-local only; each field is listed in `docs/protocol-boundary.md`. Event_GameStateChanged fields 37, 43-49 (new messages `LethalAlert`, `GameEndEffectInfo`, `PartialResolveReminder`, `OpenResolveRefusal`, `CommanderReturnOffer`, `SagaSacrificeOffer`, `EffectStaticInfo`; `OpenResolveRefusal.player_id` is field 4); Event_PlayerOrderChanged field 3; ServerInfo_Card fields 57-60; Event_CardEffectsChanged.CardEffects fields 8, 9; Event_SetCardAttr fields 5-10; Event_GameLogNotice field 12; new serverinfo_eot_summary.proto. No global numbers. (ServerInfo_Card 56 and CardEffects 7 belong to MANA-SUMMARY, web#854.)
- MANA-SUMMARY (web#854): ServerInfo_Card field 56 `mana`; Event_CardEffectsChanged.CardEffects field 7 `mana`. Message-local: the new message ServerInfo_CardMana. No global numbers.
- WEB856-C2 (feat-856-c2-cost-prose, 2027-01-01): message-local only: Response_CardSupport field 8 `ignore_effect_cost`, Ability fields 10 `cost_parts`, 11 `has_sacrifice_cost`, 12 `has_x_cost`, AltCost field 9 `cost_parts`; Response_PayCost fields 23 `has_x_cost`, 24 `cost_parts`, 25 `issue_details`, 26 `restriction_refusal_details`, 27 `base_cost_parts`; Response_TapForMana.Option field 11 `sacrifice_cost_parts`; new messages ServerInfo_CostPart (Kind values 0-3, 10-28) and ServerInfo_Prose. No global numbers.
