Generated 2026-12-15 from commander-rules 591dc8919 (FORGE_COVERAGE_SHA) against the Forge cardsfolder. Regenerate with FORGE_CARDSFOLDER, FORGE_COVERAGE_SHA and FORGE_COVERAGE_OUT=docs/forge-coverage.md set, running forge_coverage_test.

## Totals

- Fully automated (no blocking reason; includes faces with nothing to do): 27119 (76.5%)
- Partly automated (something automated, something blocked): 1872 (5.3%)
- Manual (nothing automated, something blocked): 6480 (18.3%)
- Files: 34482, faces: 35471
- Faces with anything automated: 26600 (75.0%)
- Faces with no abilities, statics or replacements: 2385 (6.7%)
- Faces with abilities, all automated: 24734 (69.7%)
- Faces vetoed by a static or replacement: 1577 (4.4%)
- Abilities supported: 28875 / 37112 (77.8%)
- Spell abilities (SP$) supported: 5744 / 7774 (73.9%)

## Top 25 refusal reasons by card face

Every blocking reason counted once per face, whether or not it is the only one. These drive the next slices.

| Faces | Reason |
|---:|---|
| 301 | `targets:none` |
| 158 | `trigger:ChaosEnsues` |
| 125 | `duration:Perpetual` |
| 123 | `param:ChangeZone.ChangeType` |
| 123 | `valid:Player` |
| 121 | `replacement:remembered` |
| 112 | `trigger:remembered` |
| 90 | `static:mode.Continuous` |
| 89 | `static-param:Continuous.AddKeyword` |
| 88 | `makecard:name` |
| 84 | `param:ChangeZone.Hidden` |
| 84 | `trigger:SetInMotion` |
| 79 | `static-param:Continuous.EffectZone` |
| 76 | `param:ChangeZone.Chooser` |
| 76 | `static-param:Continuous.AddTrigger` |
| 76 | `zone:ChangeZone.Origin.Command` |
| 74 | `api:NameCard` |
| 71 | `grants:staticAbilities` |
| 68 | `zone:ChangeZone.Origin.Library` |
| 66 | `api:ChooseSource` |
| 63 | `zone:Continuous.AffectedZone.Stack` |
| 62 | `zone:ChangeZone.Origin.Exile` |
| 60 | `choosecard:defined` |
| 60 | `param:ChangeZone.DefinedPlayer` |
| 58 | `api:Bookkeeping` |

## Sole blockers

4211 faces have exactly one blocking reason (fixing it automates the face); 4141 have two or more. A reason is counted once per face. Counts only, no card names.

### Top 40: Spells (SP$ abilities)

| Faces | Reason |
|---:|---|
| 23 | `targets:none` |
| 14 | `choose:spell-reader` |
| 14 | `targets:many` |
| 14 | `valid:Targeted` |
| 8 | `param:Branch.BranchConditionSVar` |
| 7 | `api:AssembleContraption` |
| 7 | `count:Teamwork` |
| 7 | `grants:Triggers.targeted` |
| 7 | `valid:NotDefinedTargeted` |
| 6 | `count:IfCastInOwnMainPhase` |
| 6 | `defined:ThisTargetedCard` |
| 6 | `duration:Perpetual` |
| 6 | `param:ChangeZone.RememberChanged` |
| 6 | `param:TgtZone` |
| 6 | `valid:Spell` |
| 5 | `api:AssignGroup` |
| 5 | `choosecard:defined` |
| 5 | `expr:Token.TokenAmount` |
| 5 | `param:Dig.WithMayLook` |
| 5 | `prompt:after-changezone` |
| 5 | `prompt:after-discard` |
| 5 | `trigger:remembered` |
| 4 | `condition:after-changezone` |
| 4 | `count:Exiled` |
| 4 | `count:Revealed` |
| 4 | `defined:Draw.Targeted` |
| 4 | `defined:Sacrificed` |
| 4 | `dig:optional-confirm` |
| 4 | `param:ChangeZone.Chooser` |
| 4 | `param:DamageAll.ValidTgts` |
| 4 | `param:DestroyAll.ValidTgts` |
| 4 | `param:HiddenKeywords` |
| 4 | `param:Pump.ReplaceDyingDefined` |
| 4 | `repeat:StoreSVar.UnlessPayer` |
| 4 | `static:mode.CantBeCast` |
| 4 | `token-param:Condition` |
| 4 | `valid:!CastSaSource` |
| 4 | `valid:Any` |
| 4 | `valid:ControlledBy TargetedOrController` |
| 4 | `valid:targetedBy` |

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
| 15 | `param:ChangeZone.WithCounters` |
| 15 | `trigger-param:SpellCast.ValidSA` |
| 14 | `grants:staticAbilities` |
| 14 | `param:SubAbility` |
| 14 | `trigger-param:Phase.CheckSVar` |
| 14 | `trigger:PlaneswalkedTo` |
| 13 | `expr:Token.TokenAmount` |
| 12 | `api:AssembleContraption` |
| 12 | `count:TriggeredTarget` |
| 12 | `valid:blockingSource` |
| 11 | `api:PutSticker` |
| 11 | `static:mode.Continuous` |
| 11 | `trigger-param:AbilityCast.ValidSA` |
| 10 | `api:OpenAttraction` |
| 9 | `param:ChangeZone.AttachedTo` |
| 9 | `targets:many` |
| 9 | `trigger:Attached` |
| 9 | `trigger:remembered` |
| 8 | `defined:DealDamage.TriggeredDefender.Opponent & Valid Planeswalker.TriggeredDefender` |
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
| 7 | `pump-param:KW.Banding` |
| 7 | `trigger-param:ChangesZone.CheckSVar` |
| 7 | `trigger-param:Phase.IsPresent` |
| 7 | `unless:per-counter` |

### Top 40: Statics and replacements (whole face vetoed)

| Faces | Reason |
|---:|---|
| 17 | `static-param:Continuous.AddTrigger` |
| 15 | `zone:Continuous.AffectedZone.Graveyard` |
| 14 | `valid:You` |
| 13 | `static:AssignCombatDamageAsUnblocked` |
| 11 | `zone:Continuous.AffectedZone.All` |
| 10 | `static-param:Continuous.AddStaticAbility` |
| 10 | `static:Panharmonicon` |
| 9 | `static:ReduceCost:amount:X` |
| 8 | `replacement:Moved.Exile` |
| 8 | `replacement:Moved.PayBeforeETB` |
| 8 | `static:CantPutCounter` |
| 7 | `replacement:CreateToken.TokenReplace` |
| 7 | `replacement:DamageDone.Counters` |
| 7 | `replacement:DamageDone.Prevent` |
| 7 | `replacement:Moved.DBExile` |
| 7 | `static-param:Continuous.AddAbility.DealDamage` |
| 6 | `affected:AttachedBy Self` |
| 6 | `replacement:Untap` |
| 6 | `static:IgnoreLegendRule` |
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
| 5 | `static:CantPlayLand` |
| 5 | `static:MayPlay:mayplay:valid-sa` |
| 4 | `replacement:Counter` |
| 4 | `replacement:DamageDone.DBReplace` |
| 4 | `replacement:DamageDone.DmgSelf` |
| 4 | `replacement:Moved.LandTapped` |
| 4 | `replacement:Moved.Prevent` |
| 4 | `replacement:Moved.SurpriseETB` |
| 4 | `static-param:Continuous.AddHiddenKeyword` |
| 4 | `static-param:Continuous.AddReplacementEffect` |
| 4 | `static-param:Continuous.Secondary` |

### Sole blockers grouped by effect API

Spells, abilities, triggers and statics combined; grouped by the API named in the reason.

| Faces | API | Reasons |
|---:|---|---|
| 426 | `(trigger)` | `trigger:SetInMotion` 82, `trigger:CrankContraption` 45, `trigger:Specializes` 39 |
| 415 | `(valid)` | `valid:Targeted` 16, `valid:You` 14, `valid:blockingSource` 12 |
| 316 | `(static)` | `static:AssignCombatDamageAsUnblocked` 13, `static:mode.Continuous` 13, `static:Panharmonicon` 10 |
| 299 | `(replacement)` | `replacement:Moved.Exile` 9, `replacement:Moved.DBExile` 8, `replacement:Moved.PayBeforeETB` 8 |
| 288 | `(defined)` | `defined:DealDamage.TriggeredDefender.Opponent & Valid Planeswalker.TriggeredDefender` 8, `defined:ChangeZone.TriggeredCard` 6, `defined:Draw.Targeted` 6 |
| 207 | `(trigger-param)` | `trigger-param:SpellCast.ValidSA` 15, `trigger-param:Phase.CheckSVar` 14, `trigger-param:AbilityCast.ValidSA` 11 |
| 184 | `(count)` | `count:TriggeredTarget` 12, `count:Exiled` 9, `count:Teamwork` 7 |
| 166 | `ChangeZone` | `param:ChangeZone.WithCounters` 17, `param:ChangeZone.AttachedTo` 11, `param:ChangeZone.RememberChanged` 11 |
| 127 | `(trigger-valid)` | `trigger-valid:Card.Self+bargained` 6, `trigger-valid:ValidTarget.Creature.YouCtrl+inZoneBattlefield` 4, `trigger-valid:Card.Adventure` 3 |
| 121 | `(unless)` | `unless:per-counter` 7, `unless:cost:Return<1/Land.nonLair/non-Lair land>` 5, `unless:payer:EnchantedController` 5 |
| 96 | `(static-param)` | `static-param:Continuous.AddTrigger` 17, `static-param:Continuous.AddStaticAbility` 10, `static-param:Continuous.AddAbility.DealDamage` 7 |
| 92 | `(expr)` | `expr:Token.TokenAmount` 18, `expr:Dig.DigNum` 7, `expr:DealDamage.NumDmg` 6 |
| 79 | `(targets)` | `targets:none` 48, `targets:many` 23, `targets:Goad.defined` 2 |
| 75 | `(pump-param)` | `pump-param:KW.Banding` 8, `pump-param:KW.Prevent all damage that would be dealt to CARDNAME.` 7, `pump-param:KW.Persist` 5 |
| 66 | `(zone)` | `zone:Continuous.AffectedZone.Graveyard` 15, `zone:Continuous.AffectedZone.All` 11, `zone:ChangeZone.Origin.Exile` 5 |
| 53 | `(repeat)` | `repeat:StoreSVar.UnlessPayer` 5, `repeat:LoseLife.LifeAmount.expr` 4, `repeat:Sacrifice.UnlessPayer` 4 |
| 44 | `Dig` | `param:Dig.WithMayLook` 12, `param:Dig.RememberRevealed` 4, `param:Dig.Choser` 3 |
| 41 | `(grants)` | `grants:staticAbilities` 15, `grants:Triggers.targeted` 9, `grants:Replacements` 7 |
| 41 | `Effect` | `param:Effect.Boon` 5, `param:Effect.RememberObjects.TriggeredAttacker` 4, `param:Effect.RememberObjects.TriggeredAttackerLKICopy` 4 |
| 39 | `(mana-cost)` | `mana-cost:Discard<1/Card>` 3, `mana-cost:Exile<1/CARDNAME>` 3, `mana-cost:ExileFromGrave<1/Card>` 3 |
| 39 | `DealDamage` | `param:DealDamage.ExcessDamage` 4, `param:DealDamage.DamageSource` 3, `param:DealDamage.Radiance` 3 |
| 38 | `(token-param)` | `token-param:CheckSVar` 6, `token-param:IsPresent` 5, `token-param:Condition` 4 |
| 37 | `Pump` | `param:Pump.CanBlockAmount` 5, `param:Pump.ReplaceDyingDefined` 4, `param:Pump.CanBlockAny` 2 |
| 35 | `(condition)` | `condition:after-changezone` 7, `condition:Remembered` 4, `condition:after-putcounter` 4 |
| 35 | `Draw` | `param:Draw.RememberDrawn` 9, `param:Draw.OptionalDecider` 6, `param:Draw.Activator` 2 |
| 34 | `Play` | `param:Play.Valid` 7, `param:Play.PlayCost` 4, `param:Play.ValidSA` 4 |
| 30 | `(prompt)` | `prompt:after-changezone` 8, `prompt:after-sacrifice` 7, `prompt:after-discard` 5 |
| 27 | `CopyPermanent` | `param:CopyPermanent.RememberTokens` 7, `param:CopyPermanent.Controller` 5, `param:CopyPermanent.AtEOTTrig` 4 |
| 24 | `(duration)` | `duration:Perpetual` 10, `duration:AsLongAsInPlay` 4, `duration:AsLongAsControl` 2 |
| 22 | `Draft` | `api:Draft` 22 |
| 20 | `CopySpellAbility` | `param:CopySpellAbility.NonLegendary` 5, `param:CopySpellAbility.Controller` 2, `param:CopySpellAbility.CopyForEachCanTarget` 2 |
| 19 | `AssembleContraption` | `api:AssembleContraption` 19 |
| 19 | `Branch` | `param:Branch.BranchConditionSVar` 15, `param:Branch.ActivationLimit` 1, `param:Branch.Defined` 1 |
| 19 | `Destroy` | `param:Destroy.Activator` 4, `param:Destroy.TargetingPlayer` 4, `param:Destroy.Condition` 2 |
| 18 | `ChangeZoneAll` | `param:ChangeZoneAll.ExileFaceDown` 5, `param:ChangeZoneAll.Duration` 3, `param:ChangeZoneAll.AtEOT` 2 |
| 18 | `PutCounter` | `param:PutCounter.Activator` 3, `param:PutCounter.ConditionDefined` 2, `param:PutCounter.RemovePhase` 2 |
| 15 | `Counter` | `param:Counter.RememberCountered` 5, `param:Counter.UnlessResolveSubs` 3, `param:Counter.DestroyPermanent` 2 |
| 14 | `(choose)` | `choose:spell-reader` 14 |
| 14 | `(delayed)` | `delayed:Condition` 4, `delayed:ability-line` 4, `delayed:ChangesZone.Origin` 1 |
| 14 | `(keyword)` | `keyword:Enchant:Creature` 3, `keyword:Debuff.Indestructible` 2, `keyword:Bushido:1` 1 |

## Keyword lines (`K:`)

18642 `K:` lines on 14633 faces; 5819 have a spec parser, 5633 of those parse completely. Informational: these never veto a face or count toward the automated totals.

| Lines | Parsed | Keyword | Parser reasons |
|---:|---:|---|---|
| 1269 | 1265 | `Enchant` | `keyword:Enchant.selector` 4 |
| 656 | 639 | `Equip` | `keyword:Equip.cost` 9, `keyword:Equip.reducecost` 7, `keyword:Equip.selector` 1 |
| 479 | 458 | `etbCounter` | `keyword:etbCounter.count` 18, `keyword:etbCounter.condition` 2, `keyword:etbCounter.type` 1 |
| 430 | 216 | `ETBReplacement` | `keyword:ETBReplacement.variant` 33, `keyword:ETBReplacement.counter` 9, `keyword:ETBReplacement.etbcopy:param:AddTriggers` 8, `keyword:ETBReplacement.etbcopy:param:Clone.AddTriggers` 8 |
| 306 | 306 | `Cycling` |  |
| 256 | 254 | `Kicker` | `keyword:Kicker.cost:unknown:Forage` 1, `keyword:Kicker.cost:unknown:XMin1` 1 |
| 222 | 218 | `Protection` | `keyword:Protection.selector` 4 |
| 218 | 212 | `Flashback` | `keyword:Flashback.field:extra` 6, `keyword:Flashback.cost:unknown:XMin1` 1 |
| 193 | 193 | `Crew` |  |
| 153 | 141 | `Morph` | `keyword:Morph.morph:cost:Reveal` 5, `keyword:Morph.morph:cost:Discard` 2, `keyword:Morph.morph:cost:Return` 2, `keyword:Morph.morph:cost:Sac` 2 |
| 133 | 133 | `Landwalk` |  |
| 132 | 132 | `Devoid` |  |
| 107 | 107 | `Prowess` |  |
| 106 | 106 | `Convoke` |  |
| 106 | 106 | `TypeCycling` |  |
| 80 | 80 | `Cumulative upkeep` |  |
| 79 | 79 | `Affinity` |  |
| 76 | 56 | `Class` | `keyword:Class.gated` 10, `keyword:Class.replacement` 6, `keyword:Class.svar-missing` 4 |
| 72 | 72 | `Suspend` |  |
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
| 35 | 35 | `Rebound` |  |
| 33 | 32 | `Escape` | `keyword:Escape.escape:exileAmount` 1 |
| 32 | 32 | `Saddle` |  |
| 30 | 30 | `Ascend` |  |
| 28 | 13 | `Overload` | `keyword:Overload.api:Animate` 4, `keyword:Overload.param:PumpAll.RememberPumped` 2, `keyword:Overload.param:PutCounterAll.RememberPut` 2, `keyword:Overload.api:CopyPermanent` 1 |
| 25 | 25 | `Exploit` |  |
| 24 | 23 | `Devour` | `keyword:Devour.count` 1 |
| 22 | 22 | `Bargain` |  |
| 21 | 20 | `Reconfigure` | `keyword:Reconfigure.cost` 1 |
| 21 | 21 | `Spree` |  |
| 19 | 19 | `Multikicker` |  |
| 17 | 17 | `Miracle` |  |
| 16 | 16 | `Fabricate` |  |
| 15 | 15 | `Awaken` |  |
| 15 | 14 | `Mobilize` | `keyword:Mobilize.amount` 1 |
| 14 | 14 | `Dredge` |  |
| 10 | 10 | `Prowl` |  |
| 7 | 7 | `Tiered` |  |
| 5 | 5 | `Undaunted` |  |

12689 further `K:` lines (198 keyword names) have no spec parser yet.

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
| 44 | `AlternateAdditionalCost` |

