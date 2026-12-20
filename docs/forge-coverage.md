Generated 2026-12-20 from commander-rules 06a2def19 (FORGE_COVERAGE_SHA) against the Forge cardsfolder. Regenerate with FORGE_CARDSFOLDER, FORGE_COVERAGE_SHA and FORGE_COVERAGE_OUT=docs/forge-coverage.md set, running forge_coverage_test.

## Totals

- Fully automated (no blocking reason; includes faces with nothing to do): 30280 (85.4%)
- Partly automated (something automated, something blocked): 1357 (3.8%)
- Manual (nothing automated, something blocked): 3834 (10.8%)
- Files: 34482, faces: 35471
- Faces with anything automated: 29250 (82.5%)
- Faces with no abilities, statics or replacements: 2384 (6.7%)
- Faces with abilities, all automated: 27896 (78.6%)
- Faces vetoed by a static or replacement: 908 (2.6%)
- Abilities supported: 32077 / 37214 (86.2%)
- Spell abilities (SP$) supported: 6620 / 7774 (85.2%)

## Top 25 refusal reasons by card face

Every blocking reason counted once per face, whether or not it is the only one. These drive the next slices.

| Faces | Reason |
|---:|---|
| 158 | `trigger:ChaosEnsues` |
| 124 | `duration:Perpetual` |
| 84 | `trigger:SetInMotion` |
| 68 | `makecard:name` |
| 60 | `api:Bookkeeping` |
| 58 | `trigger:PlaneswalkedTo` |
| 45 | `trigger:CrankContraption` |
| 44 | `trigger:remembered` |
| 42 | `trigger:Specializes` |
| 41 | `param:MakeCard.DefinedName` |
| 41 | `valid:Player` |
| 41 | `zone:ChangeZone.Origin.Exile` |
| 40 | `api:Draft` |
| 34 | `api:PutSticker` |
| 33 | `param:ChangeZone.Hidden` |
| 32 | `defined:ChosenCard` |
| 32 | `param:ChangeZone.DefinedPlayer` |
| 32 | `trigger:Mutates` |
| 30 | `targets:none` |
| 26 | `condition:Remembered` |
| 26 | `param:ChangeZone.ChangeType` |
| 26 | `static-param:Continuous.AddTrigger` |
| 25 | `static-param:Continuous.EffectZone` |
| 25 | `zone:Continuous.AffectedZone.Stack` |
| 23 | `static-param:Continuous.Condition` |

## Sole blockers

3256 faces have exactly one blocking reason (fixing it automates the face); 1935 have two or more. A reason is counted once per face. Counts only, no card names.

### Top 40: Spells (SP$ abilities)

| Faces | Reason |
|---:|---|
| 12 | `choose:spell-reader` |
| 8 | `prompt:after-changezone` |
| 7 | `api:AssembleContraption` |
| 7 | `api:Bookkeeping` |
| 7 | `duration:Perpetual` |
| 7 | `param:Animate.TgtZone` |
| 7 | `repeat:until.spliced-pass` |
| 6 | `unless:payer:TargetedController` |
| 5 | `api:AssignGroup` |
| 5 | `param:ChangeZone.AlreadyRevealed` |
| 5 | `param:Counter.RememberCountered` |
| 5 | `replacement:DamageDone` |
| 5 | `static:mode.CantRegenerate` |
| 5 | `valid:Teamwork` |
| 4 | `api:Airbend` |
| 4 | `api:BecomesBlocked` |
| 4 | `condition:after-changezone` |
| 4 | `condition:after-dealdamage` |
| 4 | `defined:Sacrificed` |
| 4 | `param:Branch.BranchConditionSVar` |
| 4 | `param:DealDamage.DamageSource` |
| 4 | `param:Destroy.RememberLKI` |
| 4 | `param:Dig.RememberRevealed` |
| 4 | `param:Draw.RememberDrawn` |
| 4 | `valid:cmcEQX` |
| 4 | `zone:ChangeZone.Shuffle` |
| 3 | `api:Balance` |
| 3 | `api:BidLife` |
| 3 | `api:VillainousChoice` |
| 3 | `count:Bargained` |
| 3 | `count:LastStateGraveyardWithFallback` |
| 3 | `expr:Dig.DigNum` |
| 3 | `param:ChangeZone.AtEOT` |
| 3 | `param:ChangeZone.CheckSVar` |
| 3 | `param:ChangeZone.DefinedPlayer` |
| 3 | `param:ChangeZone.SameNameAsEach` |
| 3 | `param:ChangeZone.StaticEffect` |
| 3 | `param:ChangeZone.TargetsWithSameCreatureType` |
| 3 | `param:ChangeZoneAll.Shuffle` |
| 3 | `param:CopyPermanent.AtEOTTrig` |

### Top 40: Activated abilities and triggers (A: non-SP, T:)

| Faces | Reason |
|---:|---|
| 82 | `trigger:SetInMotion` |
| 64 | `trigger:ChaosEnsues` |
| 45 | `trigger:CrankContraption` |
| 39 | `trigger:Specializes` |
| 32 | `trigger:Mutates` |
| 24 | `api:Draft` |
| 14 | `trigger:PlaneswalkedTo` |
| 12 | `api:AssembleContraption` |
| 12 | `param:Mana.SubAbility` |
| 11 | `api:Abandon` |
| 11 | `api:PutSticker` |
| 11 | `trigger:endsEffect.mayPlay` |
| 10 | `api:OpenAttraction` |
| 9 | `defined:Pump.TriggeredCard` |
| 8 | `api:Airbend` |
| 8 | `defined:DealDamage.TriggeredDefender.Opponent & Valid Planeswalker.TriggeredDefender` |
| 8 | `defined:Enchanted` |
| 7 | `api:Bookkeeping` |
| 7 | `api:Meld` |
| 7 | `api:VillainousChoice` |
| 7 | `condition:Remembered` |
| 7 | `defined:Animate.TriggeredCardLKICopy` |
| 7 | `defined:TriggeredAttackerLKICopy` |
| 7 | `param:ChangeZone.AttachedTo` |
| 7 | `param:ChangeZone.StaticEffect` |
| 7 | `param:ChangeZoneAll.ExileFaceDown` |
| 7 | `param:CopyPermanent.RememberTokens` |
| 7 | `valid:bargained` |
| 7 | `valid:cmcEQX` |
| 7 | `zone:ChangeZone.Origin.Exile` |
| 6 | `api:Heist` |
| 6 | `defined:Pump.TriggeredAttackers` |
| 6 | `duration:Perpetual` |
| 6 | `grants:Replacements` |
| 6 | `replacement:prevent:ValidTarget` |
| 6 | `static:mode.CantBeActivated` |
| 6 | `static:mode.Continuous` |
| 6 | `trigger-param:SpellCast.ValidSA` |
| 6 | `trigger:remembered` |
| 6 | `unless:per-counter` |

### Top 40: Statics and replacements (whole face vetoed)

| Faces | Reason |
|---:|---|
| 12 | `static-param:Continuous.CharacteristicDefining` |
| 8 | `replacement:Moved.PayBeforeETB` |
| 7 | `replacement:Moved.DBExile` |
| 6 | `replacement:DamageDone.Counters` |
| 6 | `replacement:Untap` |
| 6 | `static:AlternativeCost:count:PlayerCountOpponents` |
| 6 | `static:CantPlayLand` |
| 6 | `static:ReduceCost:cond:Relative` |
| 5 | `replacement:DamageDone.DmgTwice` |
| 5 | `replacement:Moved.Prevent` |
| 5 | `replacement:Moved.SurpriseETB` |
| 5 | `static-param:Continuous.AddAbility.DealDamage` |
| 5 | `static:AlternativeCost` |
| 5 | `static:CantAttack` |
| 5 | `static:MayLookAt:maylookat:zone.Hand` |
| 5 | `static:MayPlay:mayplay:valid-sa` |
| 4 | `count:AffectedX` |
| 4 | `keyword:Protection` |
| 4 | `replacement:DamageDone.Prevent` |
| 4 | `replacement:LoseMana.ConvertMana` |
| 4 | `replacement:Moved.Exile` |
| 4 | `static-param:Continuous.AddReplacementEffect` |
| 4 | `static:CanBlockIfShadow` |
| 4 | `static:CantBlockBy` |
| 3 | `replacement:CreateToken.DBCopy` |
| 3 | `replacement:GainLife.RLoseLife` |
| 3 | `replacement:Moved.DBReveal` |
| 3 | `replacement:Moved.ETBTapped` |
| 3 | `replacement:Moved.PayLife` |
| 3 | `replacement:TurnFaceUp.AddCounters` |
| 3 | `static-param:Continuous.AddStaticAbility` |
| 3 | `static:ActivateAbilityAsIfHaste` |
| 3 | `static:Activations` |
| 3 | `static:AttackRequirement` |
| 3 | `static:CanAttackIfHaste` |
| 3 | `static:CantBeCast:param:CantBeCast.Caster` |
| 3 | `static:CantPayLife` |
| 3 | `static:ManaRestriction` |
| 3 | `static:MayPlay:mayplay:look-at` |
| 3 | `static:MustAttack` |

### Sole blockers grouped by effect API

Spells, abilities, triggers and statics combined; grouped by the API named in the reason.

| Faces | API | Reasons |
|---:|---|---|
| 385 | `(trigger)` | `trigger:SetInMotion` 82, `trigger:ChaosEnsues` 64, `trigger:CrankContraption` 45 |
| 328 | `(valid)` | `valid:cmcEQX` 11, `valid:bargained` 7, `valid:Player` 5 |
| 309 | `(replacement)` | `replacement:DamageDone` 10, `replacement:Moved.DBExile` 9, `replacement:prevent:ValidTarget` 9 |
| 268 | `(static)` | `static:mode.CantRegenerate` 10, `static:mode.CantBeActivated` 9, `static:mode.Continuous` 7 |
| 184 | `(defined)` | `defined:Pump.TriggeredCard` 11, `defined:DealDamage.TriggeredDefender.Opponent & Valid Planeswalker.TriggeredDefender` 8, `defined:Enchanted` 8 |
| 118 | `(trigger-param)` | `trigger-param:SpellCast.ValidSA` 6, `trigger-param:ChangesZone.CheckOnTriggeredCard` 5, `trigger-param:Attacks.FirstCombat` 4 |
| 111 | `ChangeZone` | `param:ChangeZone.StaticEffect` 10, `param:ChangeZone.AttachedTo` 9, `param:ChangeZone.DefinedPlayer` 8 |
| 102 | `(count)` | `count:PlayerCountPropertyYou` 6, `count:CastSA` 5, `count:AffectedX` 4 |
| 73 | `(repeat)` | `repeat:until.spliced-pass` 9, `repeat:ChooseCard.Choices` 5, `repeat:DealDamage.NumDmg.expr` 4 |
| 61 | `(keyword)` | `keyword:Protection` 4, `keyword:Equip:2` 3, `keyword:Crew:2` 2 |
| 58 | `(trigger-valid)` | `trigger-valid:ValidSource.Spell.Aura` 5, `trigger-valid:Card.Adventure` 3, `trigger-valid:Card.EffectSource` 2 |
| 54 | `(zone)` | `zone:ChangeZone.Origin.Exile` 9, `zone:ChangeZone.Shuffle` 9, `zone:ChangeZone.Destination.Library` 5 |
| 53 | `(unless)` | `unless:payer:TargetedController` 6, `unless:per-counter` 6, `unless:payer:TriggeredTargetController` 3 |
| 47 | `(condition)` | `condition:after-changezone` 8, `condition:Remembered` 7, `condition:after-dealdamage` 5 |
| 47 | `(trigger-cost)` | `trigger-cost:Forage` 4, `trigger-cost:Discard<0/Hand>` 3, `trigger-cost:ExileFromGrave<1/CARDNAME>` 3 |
| 41 | `(static-param)` | `static-param:Continuous.CharacteristicDefining` 12, `static-param:Continuous.AddAbility.DealDamage` 5, `static-param:Continuous.AddReplacementEffect` 4 |
| 36 | `Effect` | `param:Effect.EffectOwner` 5, `param:Effect.ForgetOnCast.shape` 5, `param:Effect.SetChosenNumber.reader` 5 |
| 32 | `(expr)` | `expr:Dig.DigNum` 5, `expr:DealDamage.NumDmg` 4, `expr:StoreSVar.CountSVar` 3 |
| 26 | `Draft` | `api:Draft` 26 |
| 25 | `(grants)` | `grants:Replacements` 7, `grants:Abilities.mana` 6, `grants:staticAbilities` 3 |
| 24 | `(prompt)` | `prompt:after-changezone` 12, `prompt:after-discard` 3, `prompt:after-destroy` 2 |
| 24 | `Animate` | `param:Animate.TgtZone` 10, `param:Animate.RemoveAllAbilities+grants` 4, `param:Animate.AtEOT` 3 |
| 24 | `CopyPermanent` | `param:CopyPermanent.RememberTokens` 7, `param:CopyPermanent.AtEOTTrig` 4, `param:CopyPermanent.AtEOT` 3 |
| 23 | `CopySpellAbility` | `param:CopySpellAbility.Controller` 6, `param:CopySpellAbility.NonLegendary` 5, `param:CopySpellAbility.RememberNewCard` 4 |
| 23 | `Dig` | `param:Dig.RememberRevealed` 5, `param:Dig.ExileWithCounters` 3, `param:Dig.WithTotalCMC` 3 |
| 23 | `Pump` | `param:Pump.CanBlockAmount` 5, `param:Pump.Radiance` 3, `param:Pump.CanBlockAny` 2 |
| 21 | `DealDamage` | `param:DealDamage.DamageSource` 8, `param:DealDamage.Radiance` 3, `param:DealDamage.TargetsWithDefinedController` 2 |
| 20 | `Mana` | `param:Mana.SubAbility` 12, `param:Mana.ActivationZone` 3, `param:Mana.CombatMana` 2 |
| 20 | `Play` | `param:Play.AllowRepeats` 3, `param:Play.Valid` 3, `param:Play.ManaConversion` 2 |
| 19 | `AssembleContraption` | `api:AssembleContraption` 19 |
| 18 | `ChangeZoneAll` | `param:ChangeZoneAll.ExileFaceDown` 8, `param:ChangeZoneAll.Shuffle` 4, `param:ChangeZoneAll.StaticEffect` 2 |
| 17 | `(choose)` | `choose:spell-reader` 12, `choose:type-Land` 2, `choose:color-shape` 1 |
| 17 | `(targets)` | `targets:ChangeZoneAll` 7, `targets:many` 3, `targets:none` 3 |
| 16 | `(token-param)` | `token-param:Token.RememberOriginalTokens` 4, `token-param:Token.ValidTgts` 3, `token-param:Token.RememberSource` 2 |
| 16 | `Destroy` | `param:Destroy.RememberLKI` 6, `param:Destroy.CheckSVar` 3, `param:Destroy.ForgetOtherTargets` 2 |
| 15 | `(duration)` | `duration:Perpetual` 13, `duration:Debuff.Permanent` 1, `duration:UntilEndOfCombatYourNextTurn` 1 |
| 15 | `Counter` | `param:Counter.RememberCountered` 8, `param:Counter.DestroyPermanent` 2, `param:Counter.RememberForCounter` 2 |
| 14 | `Bookkeeping` | `api:Bookkeeping` 14 |
| 14 | `Draw` | `param:Draw.RememberDrawn` 7, `param:Draw.ManaRestriction` 1, `param:Draw.PlayerTurn` 1 |
| 14 | `PutCounter` | `param:PutCounter.RememberAmount` 3, `param:PutCounter.Chooser` 2, `param:PutCounter.RemovePhase` 2 |

## Keyword lines (`K:`)

18642 `K:` lines on 14633 faces; 6097 have a spec parser, 5900 of those parse completely. Informational: these never veto a face or count toward the automated totals.

| Lines | Parsed | Keyword | Parser reasons |
|---:|---:|---|---|
| 1269 | 1268 | `Enchant` | `keyword:Enchant.selector` 1 |
| 656 | 639 | `Equip` | `keyword:Equip.cost` 9, `keyword:Equip.reducecost` 7, `keyword:Equip.selector` 1 |
| 479 | 462 | `etbCounter` | `keyword:etbCounter.count` 15, `keyword:etbCounter.condition` 1, `keyword:etbCounter.type` 1 |
| 430 | 234 | `ETBReplacement` | `keyword:ETBReplacement.variant` 33, `keyword:ETBReplacement.counter` 9, `keyword:ETBReplacement.etbcopy:param:AddTriggers` 8, `keyword:ETBReplacement.etbcopy:param:SubAbility` 7 |
| 306 | 306 | `Cycling` |  |
| 256 | 254 | `Kicker` | `keyword:Kicker.cost:unknown:Forage` 1, `keyword:Kicker.cost:unknown:XMin1` 1 |
| 222 | 218 | `Protection` | `keyword:Protection.selector` 4 |
| 218 | 212 | `Flashback` | `keyword:Flashback.field:extra` 6, `keyword:Flashback.cost:unknown:XMin1` 1 |
| 193 | 193 | `Crew` |  |
| 153 | 142 | `Morph` | `keyword:Morph.morph:cost:Reveal` 5, `keyword:Morph.morph:cost:Discard` 2, `keyword:Morph.morph:cost:Return` 2, `keyword:Morph.morph:cost:Sac` 2 |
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
| 52 | 52 | `Partner with` |  |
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
| 31 | 31 | `Megamorph` |  |
| 30 | 30 | `Ascend` |  |
| 28 | 11 | `Backup` | `keyword:Backup.grant` 11, `keyword:Backup.grants:sVars` 5, `keyword:Backup.grants:staticAbilities.CombatDamageToughness` 1, `keyword:Backup.repeat:CopyPermanent.Defined` 1 |
| 28 | 14 | `Overload` | `keyword:Overload.api:Animate` 4, `keyword:Overload.param:PumpAll.RememberPumped` 2, `keyword:Overload.param:PutCounterAll.RememberPut` 2, `keyword:Overload.api:CopyPermanent` 1 |
| 27 | 27 | `Sneak` |  |
| 25 | 25 | `Exploit` |  |
| 25 | 25 | `Soulbond` |  |
| 24 | 21 | `Craft` | `keyword:Craft.material:none` 1, `keyword:Craft.selector:Permanent.Other+nonLand+hasAbility Activated` 1, `keyword:Craft.selector:Permanent.Other+withSharedCardType` 1 |
| 24 | 23 | `Devour` | `keyword:Devour.count` 1 |
| 22 | 22 | `Bargain` |  |
| 21 | 20 | `Reconfigure` | `keyword:Reconfigure.cost` 1 |
| 21 | 21 | `Spree` |  |
| 19 | 19 | `Multikicker` |  |
| 17 | 17 | `Miracle` |  |
| 16 | 16 | `Fabricate` |  |
| 16 | 15 | `Mayhem` | `keyword:Mayhem.field:cost` 1 |
| 15 | 15 | `Awaken` |  |
| 15 | 14 | `Mobilize` | `keyword:Mobilize.amount` 1 |
| 14 | 14 | `Dredge` |  |
| 12 | 12 | `Harmonize` |  |
| 10 | 10 | `Prowl` |  |
| 7 | 7 | `Tiered` |  |
| 5 | 5 | `Undaunted` |  |

12428 further `K:` lines (189 keyword names) have no spec parser yet.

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
| 48 | `StickerSheet` |
| 46 | `You may choose not to untap CARDNAME during your untap step.` |
| 45 | `Infect` |
| 44 | `AlternateAdditionalCost` |
| 44 | `Toxic` |
| 43 | `Bestow` |

