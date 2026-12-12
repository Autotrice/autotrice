Generated 2026-12-12 from commander-rules 8bfce677d (FORGE_COVERAGE_SHA) against the Forge cardsfolder. Regenerate with FORGE_CARDSFOLDER, FORGE_COVERAGE_SHA and FORGE_COVERAGE_OUT=docs/forge-coverage.md set, running forge_coverage_test.

## Totals

- Fully automated (no blocking reason; includes faces with nothing to do): 24710 (69.7%)
- Partly automated (something automated, something blocked): 2332 (6.6%)
- Manual (nothing automated, something blocked): 8429 (23.8%)
- Files: 34482, faces: 35471
- Faces with anything automated: 24611 (69.4%)
- Faces with no abilities, statics or replacements: 2398 (6.8%)
- Faces with abilities, all automated: 22312 (62.9%)
- Faces vetoed by a static or replacement: 2033 (5.7%)
- Abilities supported: 26255 / 36875 (71.2%)
- Spell abilities (SP$) supported: 5240 / 7774 (67.4%)

## Top 25 refusal reasons by card face

Every blocking reason counted once per face, whether or not it is the only one. These drive the next slices.

| Faces | Reason |
|---:|---|
| 325 | `targets:none` |
| 158 | `trigger:ChaosEnsues` |
| 148 | `static-param:Continuous.AddKeyword` |
| 125 | `duration:Perpetual` |
| 121 | `param:ChangeZone.ChangeType` |
| 121 | `valid:Player` |
| 117 | `replacement:remembered` |
| 112 | `trigger:remembered` |
| 105 | `static:mode.Continuous` |
| 96 | `static-param:Continuous.AddTrigger` |
| 87 | `makecard:name` |
| 84 | `param:ChangeZone.Hidden` |
| 84 | `targets:many` |
| 84 | `trigger:SetInMotion` |
| 81 | `static-param:Continuous.EffectZone` |
| 79 | `param:ChangeZone.Chooser` |
| 74 | `api:NameCard` |
| 73 | `static-param:Continuous.Condition` |
| 72 | `zone:Continuous.AffectedZone.Stack` |
| 68 | `grants:staticAbilities` |
| 68 | `static-param:Continuous.CheckSVar` |
| 68 | `zone:ChangeZone.Origin.Library` |
| 67 | `expr:ChangeZone.ChangeNum` |
| 67 | `trigger-param:Phase.IsPresent` |
| 66 | `api:ChooseSource` |

## Sole blockers

5554 faces have exactly one blocking reason (fixing it automates the face); 5207 have two or more. A reason is counted once per face. Counts only, no card names.

### Top 40: Spells (SP$ abilities)

| Faces | Reason |
|---:|---|
| 23 | `targets:many` |
| 22 | `targets:none` |
| 12 | `prompt:after-changezone` |
| 11 | `api:Empower` |
| 11 | `prompt:after-discard` |
| 10 | `condition:after-changezone` |
| 10 | `expr:ChangeZone.LibraryPosition` |
| 10 | `param:PumpAll.ValidTgts` |
| 10 | `param:RemoveAllAbilities` |
| 9 | `defined:ParentTarget` |
| 9 | `param:ChangeZone.TargetsWithDefinedController` |
| 8 | `condition:after-dealdamage` |
| 8 | `prompt:after-sacrifice` |
| 8 | `pump-param:KW.HIDDEN All creatures able to block CARDNAME do so.` |
| 8 | `static:mode.CantPreventDamage` |
| 7 | `api:AssembleContraption` |
| 7 | `api:ChangeText` |
| 7 | `count:Teamwork` |
| 7 | `expr:DealDamage.DividedAsYouChoose` |
| 7 | `param:Branch.BranchConditionSVar` |
| 7 | `param:ChangeZone.ConditionCheckSVar` |
| 7 | `pump-param:KW.HIDDEN CARDNAME must be blocked if able.` |
| 7 | `static:mode.Continuous` |
| 7 | `valid:Targeted` |
| 6 | `api:DigMultiple` |
| 6 | `count:IfCastInOwnMainPhase` |
| 6 | `count:LastStateBattlefieldWithFallback` |
| 6 | `expr:ChangeZone.ChangeNum` |
| 6 | `expr:Scry.ScryNum` |
| 6 | `expr:Token.TokenAmount` |
| 6 | `param:TgtZone` |
| 6 | `repeat:DealDamage.NumDmg.expr` |
| 6 | `valid:NotDefinedTargeted` |
| 6 | `valid:Permanent` |
| 6 | `valid:Spell` |
| 5 | `api:AssignGroup` |
| 5 | `condition:after-pump` |
| 5 | `count:Revealed` |
| 5 | `expr:Amass.Num` |
| 5 | `param:Destroy.RememberDestroyed` |

### Top 40: Activated abilities and triggers (A: non-SP, T:)

| Faces | Reason |
|---:|---|
| 82 | `trigger:SetInMotion` |
| 45 | `trigger:CrankContraption` |
| 36 | `trigger:Specializes` |
| 32 | `trigger:Mutates` |
| 30 | `param:SubAbility` |
| 27 | `trigger:ChaosEnsues` |
| 25 | `attribute:Prepared` |
| 24 | `targets:none` |
| 19 | `api:Draft` |
| 17 | `param:ActivationLimit` |
| 17 | `targets:many` |
| 15 | `param:Play.nothing-remembered` |
| 14 | `expr:ChangeZone.ChangeNum` |
| 14 | `static:mode.Continuous` |
| 14 | `trigger-param:Phase.IsPresent` |
| 14 | `trigger-param:SpellCast.ValidSA` |
| 14 | `trigger:PlaneswalkedTo` |
| 13 | `defined:PutCounter.TriggeredSourceLKICopy` |
| 13 | `expr:Token.TokenAmount` |
| 13 | `param:AtEOT` |
| 12 | `api:AssembleContraption` |
| 12 | `grants:staticAbilities` |
| 12 | `trigger-param:Phase.CheckSVar` |
| 12 | `trigger:FullyUnlock` |
| 12 | `trigger:ManaExpend` |
| 12 | `valid:blockingTriggeredAttacker` |
| 11 | `api:PutSticker` |
| 11 | `delayed:RememberObjects.TriggeredNewCardLKICopy` |
| 11 | `trigger-param:ChangesZone.CheckSVar` |
| 11 | `valid:Mercenary` |
| 11 | `valid:blockingSource` |
| 11 | `valid:sharesCreatureTypeWith` |
| 10 | `api:OpenAttraction` |
| 10 | `condition:after-putcounter` |
| 10 | `count:TriggeredCard$CastTotalManaSpent` |
| 10 | `defined:DealDamage.TriggeredBlockerLKICopy` |
| 10 | `param:ChangeZone.Attacking` |
| 10 | `param:ChangeZone.WithCounters` |
| 10 | `trigger-param:CounterAddedOnce.ValidSource` |
| 10 | `trigger-valid:Card.!wasCastFromYourHand` |

### Top 40: Statics and replacements (whole face vetoed)

| Faces | Reason |
|---:|---|
| 28 | `static-param:Continuous.AddTrigger` |
| 17 | `static-param:Continuous.AddStaticAbility` |
| 13 | `static:AssignCombatDamageAsUnblocked` |
| 13 | `valid:You` |
| 13 | `zone:Continuous.AffectedZone.Graveyard` |
| 12 | `static:CantBlockBy` |
| 11 | `static:Panharmonicon` |
| 10 | `replacement:DamageDone.DBRemoveCounters` |
| 10 | `static-param:Continuous.AddHiddenKeyword` |
| 10 | `static:IgnoreLandWalk` |
| 9 | `replacement:DamageDone.Counters` |
| 9 | `static-param:Continuous.RemoveAllAbilities` |
| 9 | `static-param:Continuous.SetColor` |
| 9 | `static:CantPreventDamage` |
| 9 | `static:ReduceCost:amount:X` |
| 9 | `static:TapPowerValue` |
| 9 | `zone:Continuous.AffectedZone.Hand` |
| 8 | `replacement:Moved.DBExile` |
| 8 | `replacement:Moved.PayBeforeETB` |
| 8 | `zone:Continuous.AffectedZone.All` |
| 7 | `replacement:CreateToken.TokenReplace` |
| 7 | `replacement:DamageDone.Prevent` |
| 7 | `replacement:Moved.Exile` |
| 7 | `static-param:Continuous.AddAbility.DealDamage` |
| 7 | `static-param:Continuous.Goad` |
| 7 | `static-param:Continuous.RemoveKeyword` |
| 7 | `static:CantBlockUnless` |
| 7 | `static:CantPutCounter` |
| 7 | `static:DisableTriggers` |
| 7 | `static:ManaConvert` |
| 7 | `static:OptionalCost` |
| 6 | `replacement:DamageDone.DBReplace` |
| 6 | `replacement:Untap` |
| 6 | `static:AlternativeCost:cost:Discard` |
| 6 | `static:AlternativeCost:cost:tapXType` |
| 6 | `valid:ChosenCtrl` |
| 6 | `valid:IsMonstrous` |
| 6 | `zone:Continuous.AffectedZone.Stack` |
| 5 | `replacement:DamageDone.DmgTwice` |
| 5 | `replacement:Draw.DrawTwo` |

### Sole blockers grouped by effect API

Spells, abilities, triggers and statics combined; grouped by the API named in the reason.

| Faces | API | Reasons |
|---:|---|---|
| 684 | `(valid)` | `valid:sharesCreatureTypeWith` 14, `valid:You` 13, `valid:blockingTriggeredAttacker` 12 |
| 452 | `(trigger)` | `trigger:SetInMotion` 82, `trigger:CrankContraption` 45, `trigger:Specializes` 36 |
| 410 | `(static)` | `static:mode.Continuous` 21, `static:AssignCombatDamageAsUnblocked` 13, `static:CantBlockBy` 12 |
| 362 | `(defined)` | `defined:ParentTarget` 15, `defined:PutCounter.TriggeredSourceLKICopy` 13, `defined:DealDamage.TriggeredBlockerLKICopy` 10 |
| 306 | `(replacement)` | `replacement:DamageDone.DBRemoveCounters` 10, `replacement:DamageDone.Counters` 9, `replacement:Moved.DBExile` 9 |
| 291 | `(trigger-param)` | `trigger-param:Phase.IsPresent` 14, `trigger-param:SpellCast.ValidSA` 14, `trigger-param:Phase.CheckSVar` 12 |
| 223 | `ChangeZone` | `param:ChangeZone.ConditionCheckSVar` 15, `param:ChangeZone.WithCounters` 12, `param:ChangeZone.Attacking` 10 |
| 184 | `(trigger-valid)` | `trigger-valid:Card.!wasCastFromYourHand` 10, `trigger-valid:Card.hasXCost` 7, `trigger-valid:Card.wasCastFromExile` 7 |
| 178 | `(count)` | `count:TriggeredCard$CastTotalManaSpent` 10, `count:Exiled` 9, `count:TriggeredTarget` 8 |
| 167 | `(expr)` | `expr:ChangeZone.ChangeNum` 20, `expr:Token.TokenAmount` 19, `expr:ChangeZone.LibraryPosition` 17 |
| 155 | `(static-param)` | `static-param:Continuous.AddTrigger` 28, `static-param:Continuous.AddStaticAbility` 17, `static-param:Continuous.AddHiddenKeyword` 10 |
| 143 | `(unless)` | `unless:per-counter` 7, `unless:cost:ExileFromGrave<1/Card>` 5, `unless:cost:Return<1/Land.nonLair/non-Lair land>` 5 |
| 129 | `(pump-param)` | `pump-param:KW.HIDDEN CARDNAME must be blocked if able.` 12, `pump-param:KW.HIDDEN All creatures able to block CARDNAME do so.` 11, `pump-param:KW.Landwalk:Forest` 8 |
| 95 | `(targets)` | `targets:none` 46, `targets:many` 40, `targets:Counter.TargetType.Activated` 8 |
| 86 | `(condition)` | `condition:after-changezone` 15, `condition:after-pump` 10, `condition:after-putcounter` 10 |
| 72 | `(prompt)` | `prompt:after-changezone` 19, `prompt:after-sacrifice` 15, `prompt:after-discard` 11 |
| 69 | `(zone)` | `zone:Continuous.AffectedZone.Graveyard` 13, `zone:Continuous.AffectedZone.Hand` 9, `zone:Continuous.AffectedZone.All` 8 |
| 68 | `(mana-cost)` | `mana-cost:tapXType<1/Creature>` 8, `mana-cost:Mill<1>` 4, `mana-cost:AddCounter<1/LOYALTY>` 3 |
| 54 | `(repeat)` | `repeat:LoseLife.LifeAmount.expr` 10, `repeat:DealDamage.NumDmg.expr` 8, `repeat:Sacrifice.UnlessPayer` 4 |
| 52 | `Pump` | `param:Pump.Activator` 7, `param:Pump.Activation` 6, `param:Pump.CanBlockAmount` 5 |
| 49 | `(token-param)` | `token-param:AtEOT` 8, `token-param:CheckSVar` 6, `token-param:IsPresent` 5 |
| 48 | `DealDamage` | `param:DealDamage.ExcessDamage` 4, `param:DealDamage.TargetsWithDefinedController` 4, `param:DealDamage.Activation` 3 |
| 48 | `Effect` | `param:Effect.RememberObjects.ChosenCard` 7, `param:Effect.TgtZone` 6, `param:Effect.Boon` 5 |
| 45 | `Play` | `param:Play.nothing-remembered` 18, `param:Play.Valid` 6, `param:Play.ValidSA` 6 |
| 43 | `Dig` | `param:Dig.WithMayLook` 10, `param:Dig.Attacking` 4, `param:Dig.Choser` 3 |
| 39 | `Draw` | `param:Draw.Activation` 7, `param:Draw.RememberDrawn` 7, `param:Draw.OptionalDecider` 6 |
| 32 | `(duration)` | `duration:Perpetual` 6, `duration:UntilYourNextEndStep` 6, `duration:AsLongAsControl` 5 |
| 31 | `(delayed)` | `delayed:RememberObjects.TriggeredNewCardLKICopy` 11, `delayed:RememberObjects.TriggeredTargetLKICopy` 5, `delayed:Condition` 4 |
| 31 | `(grants)` | `grants:staticAbilities` 13, `grants:Triggers.targeted` 6, `grants:Replacements` 5 |
| 30 | `(attribute)` | `attribute:Prepared` 25, `attribute:Plotted` 3, `attribute:Saddled` 2 |
| 30 | `SubAbility` | `param:SubAbility` 30 |
| 29 | `Destroy` | `param:Destroy.RememberDestroyed` 7, `param:Destroy.Activator` 3, `param:Destroy.TargetingPlayer` 3 |
| 24 | `CopyPermanent` | `param:CopyPermanent.RememberTokens` 8, `param:CopyPermanent.AtEOTTrig` 4, `param:CopyPermanent.AddColors` 2 |
| 24 | `PumpAll` | `param:PumpAll.ValidTgts` 12, `param:PumpAll.PumpZone` 4, `param:PumpAll.ActivationPhases` 2 |
| 22 | `PutCounter` | `param:PutCounter.PlayerTurn` 3, `param:PutCounter.Activator` 2, `param:PutCounter.ConditionDefined` 2 |
| 20 | `ChangeZoneAll` | `param:ChangeZoneAll.Shuffle` 5, `param:ChangeZoneAll.ExileFaceDown` 4, `param:ChangeZoneAll.Duration` 3 |
| 20 | `Draft` | `api:Draft` 20 |
| 19 | `AssembleContraption` | `api:AssembleContraption` 19 |
| 19 | `Branch` | `param:Branch.BranchConditionSVar` 13, `param:Branch.ValidTgts` 4, `param:Branch.ActivationLimit` 1 |
| 19 | `Empower` | `api:Empower` 19 |

## Keyword lines (`K:`)

18627 `K:` lines on 14633 faces; 5403 have a spec parser, 5193 of those parse completely. Informational: these never veto a face or count toward the automated totals.

| Lines | Parsed | Keyword | Parser reasons |
|---:|---:|---|---|
| 1269 | 1264 | `Enchant` | `keyword:Enchant.selector` 5 |
| 656 | 626 | `Equip` | `keyword:Equip.selector` 14, `keyword:Equip.cost` 9, `keyword:Equip.reducecost` 7 |
| 479 | 457 | `etbCounter` | `keyword:etbCounter.count` 18, `keyword:etbCounter.condition` 3, `keyword:etbCounter.type` 1 |
| 430 | 169 | `ETBReplacement` | `keyword:ETBReplacement.etbcopy:param:AddSVars` 11, `keyword:ETBReplacement.etbcopy:param:Clone.AddSVars` 11, `keyword:ETBReplacement.etbcopy:param:ChoiceZone` 10, `keyword:ETBReplacement.etbcopy:param:Clone.ChoiceZone` 10 |
| 306 | 306 | `Cycling` |  |
| 241 | 239 | `Kicker` | `keyword:Kicker.cost:unknown:Forage` 1, `keyword:Kicker.cost:unknown:XMin1` 1 |
| 222 | 215 | `Protection` | `keyword:Protection.selector` 7 |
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
| 19 | 19 | `Multikicker` |  |

13020 further `K:` lines (211 keyword names) have no spec parser yet.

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

