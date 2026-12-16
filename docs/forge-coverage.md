Generated 2026-12-15 from commander-rules c84330d41 (FORGE_COVERAGE_SHA) against the Forge cardsfolder. Regenerate with FORGE_CARDSFOLDER, FORGE_COVERAGE_SHA and FORGE_COVERAGE_OUT=docs/forge-coverage.md set, running forge_coverage_test.

## Totals

- Fully automated (no blocking reason; includes faces with nothing to do): 27421 (77.3%)
- Partly automated (something automated, something blocked): 1849 (5.2%)
- Manual (nothing automated, something blocked): 6201 (17.5%)
- Files: 34482, faces: 35471
- Faces with anything automated: 26879 (75.8%)
- Faces with no abilities, statics or replacements: 2385 (6.7%)
- Faces with abilities, all automated: 25036 (70.6%)
- Faces vetoed by a static or replacement: 1468 (4.1%)
- Abilities supported: 29174 / 37162 (78.5%)
- Spell abilities (SP$) supported: 5821 / 7774 (74.9%)

## Top 25 refusal reasons by card face

Every blocking reason counted once per face, whether or not it is the only one. These drive the next slices.

| Faces | Reason |
|---:|---|
| 158 | `trigger:ChaosEnsues` |
| 125 | `duration:Perpetual` |
| 121 | `replacement:remembered` |
| 119 | `trigger:remembered` |
| 119 | `valid:Player` |
| 90 | `static:mode.Continuous` |
| 89 | `static-param:Continuous.AddKeyword` |
| 88 | `makecard:name` |
| 84 | `trigger:SetInMotion` |
| 81 | `param:ChangeZone.ChangeType` |
| 79 | `static-param:Continuous.EffectZone` |
| 72 | `zone:ChangeZone.Origin.Command` |
| 68 | `zone:ChangeZone.Origin.Library` |
| 65 | `targets:none` |
| 64 | `grants:staticAbilities` |
| 60 | `choosecard:defined` |
| 58 | `api:Bookkeeping` |
| 58 | `param:ChangeZone.DefinedPlayer` |
| 58 | `trigger:PlaneswalkedTo` |
| 56 | `trigger-param:SpellCast.Static` |
| 53 | `static-param:Continuous.IsPresent` |
| 49 | `static-param:Continuous.AddTrigger` |
| 47 | `zone:Continuous.AffectedZone.Stack` |
| 46 | `trigger-param:Phase.IsPresent` |
| 45 | `trigger:CrankContraption` |

## Sole blockers

4168 faces have exactly one blocking reason (fixing it automates the face); 3882 have two or more. A reason is counted once per face. Counts only, no card names.

### Top 40: Spells (SP$ abilities)

| Faces | Reason |
|---:|---|
| 16 | `valid:NotDefinedTargeted` |
| 15 | `valid:Targeted` |
| 14 | `choose:spell-reader` |
| 10 | `targets:many` |
| 8 | `param:Branch.BranchConditionSVar` |
| 7 | `api:AssembleContraption` |
| 7 | `count:Teamwork` |
| 7 | `grants:Triggers.targeted` |
| 6 | `count:IfCastInOwnMainPhase` |
| 6 | `defined:ThisTargetedCard` |
| 6 | `duration:Perpetual` |
| 6 | `param:ChangeZone.RememberChanged` |
| 6 | `param:TgtZone` |
| 6 | `trigger:remembered` |
| 6 | `valid:Spell` |
| 5 | `api:AssignGroup` |
| 5 | `choosecard:defined` |
| 5 | `expr:Token.TokenAmount` |
| 5 | `param:Dig.WithMayLook` |
| 5 | `prompt:after-changezone` |
| 5 | `prompt:after-discard` |
| 4 | `condition:after-changezone` |
| 4 | `count:Exiled` |
| 4 | `count:Revealed` |
| 4 | `defined:Draw.Targeted` |
| 4 | `defined:Sacrificed` |
| 4 | `dig:optional-confirm` |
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
| 3 | `api:Balance` |
| 3 | `api:BidLife` |

### Top 40: Activated abilities and triggers (A: non-SP, T:)

| Faces | Reason |
|---:|---|
| 82 | `trigger:SetInMotion` |
| 45 | `trigger:CrankContraption` |
| 39 | `trigger:Specializes` |
| 32 | `trigger:Mutates` |
| 30 | `trigger:ChaosEnsues` |
| 21 | `api:Draft` |
| 18 | `trigger-param:SpellCast.ValidSA` |
| 16 | `static:mode.Continuous` |
| 14 | `param:SubAbility` |
| 14 | `trigger-param:Phase.CheckSVar` |
| 14 | `trigger:PlaneswalkedTo` |
| 12 | `api:AssembleContraption` |
| 12 | `count:TriggeredTarget` |
| 12 | `valid:blockingSource` |
| 11 | `api:PutSticker` |
| 11 | `trigger-param:AbilityCast.ValidSA` |
| 10 | `api:OpenAttraction` |
| 10 | `expr:Token.TokenAmount` |
| 9 | `grants:staticAbilities` |
| 9 | `param:ChangeZone.AttachedTo` |
| 9 | `trigger:Attached` |
| 9 | `trigger:remembered` |
| 8 | `api:Airbend` |
| 8 | `count:TriggerCount` |
| 8 | `defined:DealDamage.TriggeredDefender.Opponent & Valid Planeswalker.TriggeredDefender` |
| 8 | `trigger:DamageAll` |
| 7 | `api:Meld` |
| 7 | `api:VillainousChoice` |
| 7 | `branch:after-putcounter` |
| 7 | `defined:ChangeZone.TriggeredCard` |
| 7 | `param:AtEOT` |
| 7 | `param:Branch.BranchConditionSVar` |
| 7 | `param:ChangeZone.StaticEffect` |
| 7 | `param:Dig.WithMayLook` |
| 7 | `pump-param:KW.Banding` |
| 7 | `static:mode.ReduceCost` |
| 7 | `trigger-param:ChangesZone.CheckSVar` |
| 7 | `trigger-param:Discarded.ValidCause` |
| 7 | `trigger-param:Phase.IsPresent` |
| 7 | `unless:per-counter` |

### Top 40: Statics and replacements (whole face vetoed)

| Faces | Reason |
|---:|---|
| 19 | `static-param:Continuous.AddTrigger` |
| 13 | `static-param:Continuous.AddStaticAbility` |
| 13 | `static:AssignCombatDamageAsUnblocked` |
| 11 | `zone:Continuous.AffectedZone.All` |
| 10 | `static:Panharmonicon` |
| 9 | `static:ReduceCost:amount:X` |
| 8 | `replacement:DamageDone.Prevent` |
| 8 | `replacement:Moved.Exile` |
| 8 | `replacement:Moved.PayBeforeETB` |
| 8 | `static:CantPutCounter` |
| 7 | `replacement:CreateToken.TokenReplace` |
| 7 | `replacement:DamageDone.Counters` |
| 7 | `replacement:Moved.DBExile` |
| 7 | `static-param:Continuous.AddAbility.DealDamage` |
| 6 | `affected:AttachedBy Self` |
| 6 | `replacement:Untap` |
| 6 | `static:CantPlayLand` |
| 6 | `static:IgnoreLegendRule` |
| 6 | `valid:ChosenCtrl` |
| 5 | `replacement:DamageDone.DmgTwice` |
| 5 | `replacement:LifeReduced.ReduceLoss` |
| 5 | `replacement:Moved.DBShuffle` |
| 5 | `replacement:Moved.ETBTapped` |
| 5 | `replacement:Moved.LandTapped` |
| 5 | `static-param:Continuous.AddAbility.Token` |
| 5 | `static-param:Continuous.CharacteristicDefining` |
| 5 | `static-param:Continuous.EffectZone` |
| 5 | `static:AlternativeCost` |
| 5 | `static:AlternativeCost:count:PlayerCountOpponents` |
| 5 | `static:CantBlockBy` |
| 5 | `static:CantDraw` |
| 5 | `static:MayPlay:mayplay:valid-sa` |
| 4 | `replacement:Counter` |
| 4 | `replacement:DamageDone.DBReplace` |
| 4 | `replacement:DamageDone.DmgSelf` |
| 4 | `replacement:Moved.Prevent` |
| 4 | `replacement:Moved.SurpriseETB` |
| 4 | `static-param:Continuous.AddHiddenKeyword` |
| 4 | `static-param:Continuous.AddReplacementEffect` |
| 4 | `static-param:Continuous.Secondary` |

### Sole blockers grouped by effect API

Spells, abilities, triggers and statics combined; grouped by the API named in the reason.

| Faces | API | Reasons |
|---:|---|---|
| 427 | `(trigger)` | `trigger:SetInMotion` 82, `trigger:CrankContraption` 45, `trigger:Specializes` 39 |
| 407 | `(valid)` | `valid:NotDefinedTargeted` 18, `valid:Targeted` 17, `valid:blockingSource` 12 |
| 322 | `(static)` | `static:mode.Continuous` 18, `static:AssignCombatDamageAsUnblocked` 13, `static:Panharmonicon` 10 |
| 314 | `(replacement)` | `replacement:Moved.Exile` 9, `replacement:DamageDone.Prevent` 8, `replacement:Moved.DBExile` 8 |
| 304 | `(defined)` | `defined:DealDamage.TriggeredDefender.Opponent & Valid Planeswalker.TriggeredDefender` 8, `defined:ChangeZone.TriggeredCard` 7, `defined:Draw.Targeted` 6 |
| 214 | `(trigger-param)` | `trigger-param:SpellCast.ValidSA` 18, `trigger-param:Phase.CheckSVar` 14, `trigger-param:AbilityCast.ValidSA` 11 |
| 180 | `(count)` | `count:TriggeredTarget` 12, `count:Exiled` 9, `count:TriggerCount` 8 |
| 160 | `ChangeZone` | `param:ChangeZone.AttachedTo` 11, `param:ChangeZone.RememberChanged` 11, `param:ChangeZone.StaticEffect` 8 |
| 124 | `(unless)` | `unless:per-counter` 7, `unless:payer:TriggeredSourceSAController` 6, `unless:cost:Return<1/Land.nonLair/non-Lair land>` 5 |
| 116 | `(trigger-valid)` | `trigger-valid:Card.Self+bargained` 6, `trigger-valid:Card.Adventure` 3, `trigger-valid:Creature.AdventureCard` 3 |
| 101 | `(static-param)` | `static-param:Continuous.AddTrigger` 19, `static-param:Continuous.AddStaticAbility` 13, `static-param:Continuous.AddAbility.DealDamage` 7 |
| 89 | `(expr)` | `expr:Token.TokenAmount` 15, `expr:DealDamage.NumDmg` 6, `expr:Dig.DigNum` 6 |
| 75 | `(pump-param)` | `pump-param:KW.Banding` 8, `pump-param:KW.Prevent all damage that would be dealt to CARDNAME.` 7, `pump-param:KW.Persist` 5 |
| 57 | `(zone)` | `zone:Continuous.AffectedZone.All` 11, `zone:ChangeZone.Origin.Exile` 5, `zone:ChangeZone.Origin.(none)` 4 |
| 53 | `(repeat)` | `repeat:StoreSVar.UnlessPayer` 5, `repeat:LoseLife.LifeAmount.expr` 4, `repeat:Sacrifice.UnlessPayer` 4 |
| 44 | `Dig` | `param:Dig.WithMayLook` 12, `param:Dig.RememberRevealed` 4, `param:Dig.Choser` 3 |
| 41 | `(token-param)` | `token-param:CheckSVar` 6, `token-param:IsPresent` 5, `token-param:Condition` 4 |
| 39 | `(mana-cost)` | `mana-cost:Discard<1/Card>` 3, `mana-cost:Exile<1/CARDNAME>` 3, `mana-cost:ExileFromGrave<1/Card>` 3 |
| 39 | `DealDamage` | `param:DealDamage.ExcessDamage` 4, `param:DealDamage.DamageSource` 3, `param:DealDamage.Radiance` 3 |
| 37 | `Pump` | `param:Pump.CanBlockAmount` 5, `param:Pump.ReplaceDyingDefined` 4, `param:Pump.CanBlockAny` 2 |
| 36 | `(grants)` | `grants:staticAbilities` 10, `grants:Triggers.targeted` 9, `grants:Replacements` 7 |
| 36 | `Effect` | `param:Effect.Boon` 5, `param:Effect.RememberObjects.TriggeredAttacker` 4, `param:Effect.ConditionCheckSVar` 3 |
| 36 | `Play` | `param:Play.Valid` 7, `param:Play.PlayCost` 4, `param:Play.RememberPlayed` 4 |
| 35 | `Draw` | `param:Draw.RememberDrawn` 9, `param:Draw.OptionalDecider` 6, `param:Draw.Activator` 2 |
| 31 | `(condition)` | `condition:after-changezone` 7, `condition:after-putcounter` 4, `condition:after-destroy` 3 |
| 30 | `(prompt)` | `prompt:after-changezone` 8, `prompt:after-sacrifice` 7, `prompt:after-discard` 5 |
| 27 | `CopyPermanent` | `param:CopyPermanent.RememberTokens` 7, `param:CopyPermanent.Controller` 5, `param:CopyPermanent.AtEOTTrig` 4 |
| 26 | `(duration)` | `duration:Perpetual` 10, `duration:AsLongAsInPlay` 4, `duration:UntilUntaps` 3 |
| 22 | `Draft` | `api:Draft` 22 |
| 20 | `(targets)` | `targets:many` 14, `targets:none` 3, `targets:Goad.defined` 2 |
| 20 | `CopySpellAbility` | `param:CopySpellAbility.NonLegendary` 5, `param:CopySpellAbility.Controller` 2, `param:CopySpellAbility.CopyForEachCanTarget` 2 |
| 19 | `AssembleContraption` | `api:AssembleContraption` 19 |
| 19 | `Branch` | `param:Branch.BranchConditionSVar` 15, `param:Branch.ActivationLimit` 1, `param:Branch.Defined` 1 |
| 19 | `Destroy` | `param:Destroy.Activator` 4, `param:Destroy.TargetingPlayer` 4, `param:Destroy.Condition` 2 |
| 19 | `PutCounter` | `param:PutCounter.Activator` 3, `param:PutCounter.ConditionDefined` 2, `param:PutCounter.RemovePhase` 2 |
| 18 | `(choose)` | `choose:spell-reader` 14, `choose:name-open-list` 4 |
| 18 | `ChangeZoneAll` | `param:ChangeZoneAll.ExileFaceDown` 5, `param:ChangeZoneAll.Duration` 3, `param:ChangeZoneAll.AtEOT` 2 |
| 15 | `Counter` | `param:Counter.RememberCountered` 5, `param:Counter.UnlessResolveSubs` 3, `param:Counter.DestroyPermanent` 2 |
| 14 | `(delayed)` | `delayed:Condition` 4, `delayed:ability-line` 4, `delayed:ChangesZone.Origin` 1 |
| 14 | `(keyword)` | `keyword:Enchant:Creature` 3, `keyword:Debuff.Indestructible` 2, `keyword:Bushido:1` 1 |

## Keyword lines (`K:`)

18642 `K:` lines on 14633 faces; 5890 have a spec parser, 5704 of those parse completely. Informational: these never veto a face or count toward the automated totals.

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
| 46 | 46 | `Start your engines` |  |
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
| 25 | 25 | `Soulbond` |  |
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

12618 further `K:` lines (196 keyword names) have no spec parser yet.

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
| 46 | `You may choose not to untap CARDNAME during your untap step.` |
| 45 | `Infect` |
| 44 | `AlternateAdditionalCost` |
| 44 | `Toxic` |

