Generated 2026-12-14 from commander-rules b402d4b32 (FORGE_COVERAGE_SHA) against the Forge cardsfolder. Regenerate with FORGE_CARDSFOLDER, FORGE_COVERAGE_SHA and FORGE_COVERAGE_OUT=docs/forge-coverage.md set, running forge_coverage_test.

## Totals

- Fully automated (no blocking reason; includes faces with nothing to do): 26748 (75.4%)
- Partly automated (something automated, something blocked): 1915 (5.4%)
- Manual (nothing automated, something blocked): 6808 (19.2%)
- Files: 34482, faces: 35471
- Faces with anything automated: 26259 (74.0%)
- Faces with no abilities, statics or replacements: 2398 (6.8%)
- Faces with abilities, all automated: 24350 (68.6%)
- Faces vetoed by a static or replacement: 1746 (4.9%)
- Abilities supported: 28363 / 36941 (76.8%)
- Spell abilities (SP$) supported: 5630 / 7774 (72.4%)

## Top 25 refusal reasons by card face

Every blocking reason counted once per face, whether or not it is the only one. These drive the next slices.

| Faces | Reason |
|---:|---|
| 301 | `targets:none` |
| 158 | `trigger:ChaosEnsues` |
| 125 | `duration:Perpetual` |
| 123 | `param:ChangeZone.ChangeType` |
| 121 | `replacement:remembered` |
| 119 | `valid:Player` |
| 117 | `replacement:Counter` |
| 112 | `trigger:remembered` |
| 90 | `static:mode.Continuous` |
| 89 | `static-param:Continuous.AddKeyword` |
| 88 | `makecard:name` |
| 84 | `param:ChangeZone.Hidden` |
| 84 | `trigger:SetInMotion` |
| 79 | `static-param:Continuous.EffectZone` |
| 78 | `static-param:Continuous.AddTrigger` |
| 76 | `param:ChangeZone.Chooser` |
| 76 | `zone:ChangeZone.Origin.Command` |
| 74 | `api:NameCard` |
| 72 | `zone:Continuous.AffectedZone.Stack` |
| 68 | `grants:staticAbilities` |
| 68 | `zone:ChangeZone.Origin.Library` |
| 66 | `api:ChooseSource` |
| 62 | `zone:ChangeZone.Origin.Exile` |
| 60 | `choosecard:defined` |
| 60 | `param:ChangeZone.DefinedPlayer` |

## Sole blockers

4419 faces have exactly one blocking reason (fixing it automates the face); 4304 have two or more. A reason is counted once per face. Counts only, no card names.

### Top 40: Spells (SP$ abilities)

| Faces | Reason |
|---:|---|
| 23 | `targets:none` |
| 14 | `targets:many` |
| 11 | `param:RemoveAllAbilities` |
| 10 | `choose:spell-reader` |
| 8 | `count:LastStateBattlefieldWithFallback` |
| 8 | `param:Branch.BranchConditionSVar` |
| 8 | `param:ChangeZone.ConditionCheckSVar` |
| 8 | `valid:Targeted` |
| 7 | `api:AssembleContraption` |
| 7 | `api:ChangeText` |
| 7 | `count:Teamwork` |
| 7 | `grants:Triggers.targeted` |
| 7 | `param:TgtZone` |
| 6 | `count:IfCastInOwnMainPhase` |
| 6 | `defined:ThisTargetedCard` |
| 6 | `expr:Token.TokenAmount` |
| 6 | `param:ChangeZone.RememberChanged` |
| 6 | `param:Destroy.RememberDestroyed` |
| 6 | `valid:NotDefinedTargeted` |
| 6 | `valid:Spell` |
| 5 | `api:AssignGroup` |
| 5 | `count:Revealed` |
| 5 | `param:Dig.WithMayLook` |
| 5 | `prompt:after-changezone` |
| 5 | `prompt:after-discard` |
| 5 | `trigger:remembered` |
| 4 | `api:EndTurn` |
| 4 | `condition:after-changezone` |
| 4 | `count:Exiled` |
| 4 | `defined:CopyPermanent.Targeted` |
| 4 | `defined:Draw.Targeted` |
| 4 | `defined:Sacrificed` |
| 4 | `dig:optional-confirm` |
| 4 | `duration:Perpetual` |
| 4 | `param:ChangeZone.Chooser` |
| 4 | `param:DamageAll.ValidTgts` |
| 4 | `param:DestroyAll.ValidTgts` |
| 4 | `param:Pump.ReplaceDyingDefined` |
| 4 | `repeat:StoreSVar.UnlessPayer` |
| 4 | `static:mode.CantBeCast` |

### Top 40: Activated abilities and triggers (A: non-SP, T:)

| Faces | Reason |
|---:|---|
| 82 | `trigger:SetInMotion` |
| 45 | `trigger:CrankContraption` |
| 39 | `trigger:Specializes` |
| 32 | `trigger:Mutates` |
| 30 | `trigger:ChaosEnsues` |
| 25 | `targets:none` |
| 21 | `api:Draft` |
| 16 | `trigger-param:Phase.CheckSVar` |
| 15 | `trigger-param:SpellCast.ValidSA` |
| 14 | `trigger:PlaneswalkedTo` |
| 13 | `expr:Token.TokenAmount` |
| 13 | `grants:staticAbilities` |
| 13 | `param:ChangeZone.WithCounters` |
| 12 | `api:AssembleContraption` |
| 12 | `count:TriggeredTarget` |
| 12 | `param:SubAbility` |
| 12 | `valid:blockingSource` |
| 11 | `api:PutSticker` |
| 11 | `defined:DealDamage.TriggeredBlockerLKICopy` |
| 11 | `param:ChangeZone.ConditionCheckSVar` |
| 11 | `static:mode.Continuous` |
| 11 | `trigger-param:AbilityCast.ValidSA` |
| 10 | `api:OpenAttraction` |
| 9 | `param:ChangeZone.AttachedTo` |
| 9 | `trigger:Attached` |
| 9 | `trigger:remembered` |
| 8 | `defined:DealDamage.TriggeredDefender.Opponent & Valid Planeswalker.TriggeredDefender` |
| 8 | `param:RemoveAllAbilities` |
| 8 | `targets:many` |
| 8 | `trigger:DamageAll` |
| 7 | `api:Airbend` |
| 7 | `api:Meld` |
| 7 | `api:VillainousChoice` |
| 7 | `branch:after-putcounter` |
| 7 | `count:TriggerCount` |
| 7 | `param:AtEOT` |
| 7 | `param:Branch.BranchConditionSVar` |
| 7 | `param:ChangeZone.StaticEffect` |
| 7 | `param:Dig.WithMayLook` |
| 7 | `param:Pump.Activator` |

### Top 40: Statics and replacements (whole face vetoed)

| Faces | Reason |
|---:|---|
| 84 | `replacement:Counter` |
| 36 | `zone:Continuous.AffectedZone.Stack` |
| 18 | `static-param:Continuous.AddTrigger` |
| 15 | `zone:Continuous.AffectedZone.Graveyard` |
| 13 | `replacement:BeginPhase` |
| 13 | `static:AssignCombatDamageAsUnblocked` |
| 13 | `valid:You` |
| 10 | `static-param:Continuous.AddStaticAbility` |
| 10 | `static:Panharmonicon` |
| 10 | `zone:Continuous.AffectedZone.All` |
| 9 | `static:ReduceCost:amount:X` |
| 8 | `replacement:Moved.Exile` |
| 8 | `replacement:Moved.PayBeforeETB` |
| 8 | `static-param:Continuous.RemoveKeyword` |
| 7 | `replacement:CreateToken.TokenReplace` |
| 7 | `replacement:DamageDone.Counters` |
| 7 | `replacement:DamageDone.Prevent` |
| 7 | `replacement:Moved.DBExile` |
| 7 | `static-param:Continuous.AddAbility.DealDamage` |
| 7 | `static-param:Continuous.AddHiddenKeyword` |
| 7 | `static:CantPlayLand` |
| 7 | `static:CantPutCounter` |
| 6 | `affected:AttachedBy Self` |
| 6 | `replacement:Untap` |
| 6 | `static-param:Continuous.AddType` |
| 6 | `static:IgnoreLegendRule` |
| 6 | `static:OptionalCost` |
| 6 | `valid:ChosenCtrl` |
| 5 | `replacement:DamageDone.DmgTwice` |
| 5 | `replacement:LifeReduced.ReduceLoss` |
| 5 | `replacement:Moved.DBShuffle` |
| 5 | `replacement:Moved.ETBTapped` |
| 5 | `static-param:Continuous.AddAbility.Token` |
| 5 | `static-param:Continuous.CharacteristicDefining` |
| 5 | `static-param:Continuous.EffectZone` |
| 5 | `static:AlternativeCost` |
| 5 | `static:AlternativeCost:count:PlayerCountOpponents` |
| 5 | `static:MayPlay:mayplay:valid-sa` |
| 4 | `replacement:DamageDone.DBReplace` |
| 4 | `replacement:DamageDone.DmgSelf` |

### Sole blockers grouped by effect API

Spells, abilities, triggers and statics combined; grouped by the API named in the reason.

| Faces | API | Reasons |
|---:|---|---|
| 420 | `(trigger)` | `trigger:SetInMotion` 82, `trigger:CrankContraption` 45, `trigger:Specializes` 39 |
| 405 | `(valid)` | `valid:You` 13, `valid:blockingSource` 12, `valid:ControlledBy TargetedOrController` 8 |
| 386 | `(replacement)` | `replacement:Counter` 85, `replacement:BeginPhase` 13, `replacement:Moved.Exile` 9 |
| 317 | `(static)` | `static:AssignCombatDamageAsUnblocked` 13, `static:mode.Continuous` 12, `static:Panharmonicon` 10 |
| 288 | `(defined)` | `defined:DealDamage.TriggeredBlockerLKICopy` 11, `defined:DealDamage.TriggeredDefender.Opponent & Valid Planeswalker.TriggeredDefender` 8, `defined:CopyPermanent.Targeted` 7 |
| 208 | `(trigger-param)` | `trigger-param:Phase.CheckSVar` 16, `trigger-param:SpellCast.ValidSA` 15, `trigger-param:AbilityCast.ValidSA` 11 |
| 189 | `(count)` | `count:TriggeredTarget` 12, `count:Exiled` 9, `count:LastStateBattlefieldWithFallback` 8 |
| 183 | `ChangeZone` | `param:ChangeZone.ConditionCheckSVar` 19, `param:ChangeZone.WithCounters` 15, `param:ChangeZone.AttachedTo` 11 |
| 134 | `(trigger-valid)` | `trigger-valid:Card.Self+bargained` 6, `trigger-valid:ValidSource.Spell` 5, `trigger-valid:Card.Adventure` 3 |
| 119 | `(unless)` | `unless:per-counter` 7, `unless:cost:Return<1/Land.nonLair/non-Lair land>` 5, `unless:payer:EnchantedController` 5 |
| 112 | `(static-param)` | `static-param:Continuous.AddTrigger` 18, `static-param:Continuous.AddStaticAbility` 10, `static-param:Continuous.RemoveKeyword` 8 |
| 99 | `(zone)` | `zone:Continuous.AffectedZone.Stack` 36, `zone:Continuous.AffectedZone.Graveyard` 15, `zone:Continuous.AffectedZone.All` 10 |
| 88 | `(expr)` | `expr:Token.TokenAmount` 19, `expr:Dig.DigNum` 7, `expr:DealDamage.NumDmg` 6 |
| 78 | `(targets)` | `targets:none` 48, `targets:many` 22, `targets:Goad.defined` 2 |
| 71 | `(pump-param)` | `pump-param:KW.Banding` 8, `pump-param:KW.Prevent all damage that would be dealt to CARDNAME.` 7, `pump-param:KW.Persist` 5 |
| 55 | `(mana-cost)` | `mana-cost:AddCounter<1/LOYALTY>` 5, `mana-cost:Mill<1>` 5, `mana-cost:Discard<1/Card>` 3 |
| 52 | `(repeat)` | `repeat:LoseLife.LifeAmount.expr` 7, `repeat:StoreSVar.UnlessPayer` 5, `repeat:Sacrifice.UnlessPayer` 4 |
| 44 | `Dig` | `param:Dig.WithMayLook` 12, `param:Dig.RememberRevealed` 4, `param:Dig.Choser` 3 |
| 43 | `Effect` | `param:Effect.Boon` 5, `param:Effect.RememberObjects.TriggeredAttacker` 4, `param:Effect.RememberObjects.TriggeredAttackerLKICopy` 4 |
| 42 | `Pump` | `param:Pump.Activator` 7, `param:Pump.CanBlockAmount` 5, `param:Pump.ReplaceDyingDefined` 4 |
| 40 | `(grants)` | `grants:staticAbilities` 14, `grants:Triggers.targeted` 9, `grants:Replacements` 7 |
| 38 | `DealDamage` | `param:DealDamage.ExcessDamage` 4, `param:DealDamage.DamageSource` 3, `param:DealDamage.Radiance` 3 |
| 37 | `(token-param)` | `token-param:CheckSVar` 6, `token-param:IsPresent` 5, `token-param:Condition` 3 |
| 34 | `Draw` | `param:Draw.RememberDrawn` 8, `param:Draw.OptionalDecider` 6, `param:Draw.Activator` 2 |
| 33 | `Play` | `param:Play.Valid` 7, `param:Play.PlayCost` 4, `param:Play.ValidSA` 4 |
| 31 | `(condition)` | `condition:after-changezone` 7, `condition:after-putcounter` 4, `condition:after-destroy` 3 |
| 30 | `(prompt)` | `prompt:after-changezone` 8, `prompt:after-sacrifice` 7, `prompt:after-discard` 5 |
| 28 | `Destroy` | `param:Destroy.RememberDestroyed` 9, `param:Destroy.Activator` 4, `param:Destroy.TargetingPlayer` 4 |
| 26 | `CopyPermanent` | `param:CopyPermanent.RememberTokens` 7, `param:CopyPermanent.AtEOTTrig` 4, `param:CopyPermanent.Controller` 4 |
| 22 | `Draft` | `api:Draft` 22 |
| 21 | `(duration)` | `duration:Perpetual` 7, `duration:AsLongAsInPlay` 4, `duration:AsLongAsControl` 2 |
| 20 | `CopySpellAbility` | `param:CopySpellAbility.NonLegendary` 5, `param:CopySpellAbility.Controller` 2, `param:CopySpellAbility.CopyForEachCanTarget` 2 |
| 19 | `(trigger-mana)` | `trigger-mana:produced:Any` 6, `trigger-mana:unread` 3, `trigger-mana:effect` 2 |
| 19 | `AssembleContraption` | `api:AssembleContraption` 19 |
| 19 | `Branch` | `param:Branch.BranchConditionSVar` 15, `param:Branch.ActivationLimit` 1, `param:Branch.Defined` 1 |
| 19 | `RemoveAllAbilities` | `param:RemoveAllAbilities` 19 |
| 17 | `ChangeZoneAll` | `param:ChangeZoneAll.ExileFaceDown` 5, `param:ChangeZoneAll.Duration` 3, `param:ChangeZoneAll.AtEOT` 2 |
| 16 | `PutCounter` | `param:PutCounter.Activator` 2, `param:PutCounter.ConditionDefined` 2, `param:PutCounter.RemovePhase` 2 |
| 15 | `Counter` | `param:Counter.RememberCountered` 5, `param:Counter.UnlessResolveSubs` 3, `param:Counter.DestroyPermanent` 2 |
| 14 | `(delayed)` | `delayed:Condition` 4, `delayed:ability-line` 4, `delayed:ChangesZone.Origin` 1 |

## Keyword lines (`K:`)

18627 `K:` lines on 14633 faces; 5501 have a spec parser, 5273 of those parse completely. Informational: these never veto a face or count toward the automated totals.

| Lines | Parsed | Keyword | Parser reasons |
|---:|---:|---|---|
| 1269 | 1265 | `Enchant` | `keyword:Enchant.selector` 4 |
| 656 | 627 | `Equip` | `keyword:Equip.selector` 13, `keyword:Equip.cost` 9, `keyword:Equip.reducecost` 7 |
| 479 | 457 | `etbCounter` | `keyword:etbCounter.count` 18, `keyword:etbCounter.condition` 3, `keyword:etbCounter.type` 1 |
| 430 | 216 | `ETBReplacement` | `keyword:ETBReplacement.variant` 33, `keyword:ETBReplacement.etbcopy:param:AddSVars` 11, `keyword:ETBReplacement.etbcopy:param:Clone.AddSVars` 11, `keyword:ETBReplacement.counter` 9 |
| 306 | 306 | `Cycling` |  |
| 241 | 239 | `Kicker` | `keyword:Kicker.cost:unknown:Forage` 1, `keyword:Kicker.cost:unknown:XMin1` 1 |
| 222 | 218 | `Protection` | `keyword:Protection.selector` 4 |
| 218 | 212 | `Flashback` | `keyword:Flashback.field:extra` 6, `keyword:Flashback.cost:unknown:XMin1` 1 |
| 193 | 193 | `Crew` |  |
| 153 | 141 | `Morph` | `keyword:Morph.morph:cost:Reveal` 5, `keyword:Morph.morph:cost:Discard` 2, `keyword:Morph.morph:cost:Return` 2, `keyword:Morph.morph:cost:Sac` 2 |
| 132 | 132 | `Devoid` |  |
| 107 | 107 | `Prowess` |  |
| 106 | 106 | `Convoke` |  |
| 106 | 106 | `TypeCycling` |  |
| 80 | 80 | `Cumulative upkeep` |  |
| 79 | 79 | `Affinity` |  |
| 76 | 30 | `Class` | `keyword:Class.level-trigger` 26, `keyword:Class.gated` 10, `keyword:Class.replacement` 6, `keyword:Class.svar-missing` 4 |
| 72 | 67 | `Suspend` | `keyword:Suspend.shape` 5 |
| 69 | 69 | `Station` |  |
| 62 | 62 | `Madness` |  |
| 58 | 58 | `Unearth` |  |
| 55 | 55 | `Foretell` |  |
| 47 | 46 | `Disguise` | `keyword:Disguise.field:extra` 1 |
| 45 | 45 | `Ninjutsu` |  |
| 42 | 42 | `Cascade` |  |
| 40 | 40 | `Buyback` |  |
| 37 | 37 | `Storm` |  |
| 36 | 36 | `Evoke` |  |
| 33 | 32 | `Escape` | `keyword:Escape.escape:exileAmount` 1 |
| 32 | 32 | `Saddle` |  |
| 30 | 30 | `Ascend` |  |
| 28 | 13 | `Overload` | `keyword:Overload.api:Animate` 4, `keyword:Overload.param:PumpAll.RememberPumped` 2, `keyword:Overload.param:PutCounterAll.RememberPut` 2, `keyword:Overload.api:CopyPermanent` 1 |
| 25 | 25 | `Exploit` |  |
| 24 | 23 | `Devour` | `keyword:Devour.count` 1 |
| 21 | 21 | `Spree` |  |
| 19 | 19 | `Multikicker` |  |
| 7 | 7 | `Tiered` |  |

12992 further `K:` lines (209 keyword names) have no spec parser yet.

### Top 25 keyword names without a spec parser

| Lines | Keyword |
|---:|---|
| 3351 | `Flying` |
| 1056 | `Trample` |
| 770 | `Vigilance` |
| 696 | `Haste` |
| 645 | `Flash` |
| 451 | `Reach` |
| 431 | `Menace` |
| 396 | `First Strike` |
| 393 | `Lifelink` |
| 359 | `Deathtouch` |
| 313 | `Defender` |
| 248 | `Chapter` |
| 225 | `Ward` |
| 133 | `Double Strike` |
| 133 | `Landwalk` |
| 114 | `Indestructible` |
| 110 | `Hexproof` |
| 79 | `Partner` |
| 63 | `Changeling` |
| 52 | `Echo` |
| 52 | `Partner with` |
| 48 | `StickerSheet` |
| 46 | `Start your engines` |
| 46 | `You may choose not to untap CARDNAME during your untap step.` |
| 45 | `Infect` |

