Generated 2026-12-20 from commander-rules 1552ef285 (FORGE_COVERAGE_SHA) against the Forge cardsfolder. Regenerate with FORGE_CARDSFOLDER, FORGE_COVERAGE_SHA and FORGE_COVERAGE_OUT=docs/forge-coverage.md set, running forge_coverage_test.

## Totals

- Fully automated (no blocking reason; includes faces with nothing to do): 30864 (87.0%)
- Partly automated (something automated, something blocked): 1210 (3.4%)
- Manual (nothing automated, something blocked): 3397 (9.6%)
- Files: 34482, faces: 35471
- Faces with anything automated: 29687 (83.7%)
- Faces with no abilities, statics or replacements: 2384 (6.7%)
- Faces with abilities, all automated: 28480 (80.3%)
- Faces vetoed by a static or replacement: 763 (2.2%)
- Abilities supported: 32639 / 37214 (87.7%)
- Spell abilities (SP$) supported: 6735 / 7774 (86.6%)

## Top 25 refusal reasons by card face

Every blocking reason counted once per face, whether or not it is the only one. These drive the next slices.

| Faces | Reason |
|---:|---|
| 158 | `trigger:ChaosEnsues` |
| 125 | `duration:Perpetual` |
| 84 | `trigger:SetInMotion` |
| 68 | `makecard:name` |
| 58 | `trigger:PlaneswalkedTo` |
| 45 | `trigger:CrankContraption` |
| 44 | `trigger:remembered` |
| 42 | `trigger:Specializes` |
| 41 | `param:MakeCard.DefinedName` |
| 40 | `api:Draft` |
| 36 | `valid:Player` |
| 34 | `api:PutSticker` |
| 32 | `defined:ChosenCard` |
| 32 | `param:ChangeZone.DefinedPlayer` |
| 32 | `trigger:Mutates` |
| 30 | `targets:none` |
| 28 | `zone:ChangeZone.Origin.Exile` |
| 26 | `condition:Remembered` |
| 26 | `param:ChangeZone.ChangeType` |
| 24 | `static-param:Continuous.AddTrigger` |
| 24 | `static-param:Continuous.EffectZone` |
| 23 | `zone:ChangeZone.Origin.Graveyard` |
| 21 | `api:OpenAttraction` |
| 21 | `zone:ChangeZoneAll.Origin.Graveyard` |
| 20 | `api:Intensify` |

## Sole blockers

2948 faces have exactly one blocking reason (fixing it automates the face); 1659 have two or more. A reason is counted once per face. Counts only, no card names.

### Top 40: Spells (SP$ abilities)

| Faces | Reason |
|---:|---|
| 14 | `choose:spell-reader` |
| 8 | `prompt:after-changezone` |
| 7 | `api:AssembleContraption` |
| 7 | `duration:Perpetual` |
| 7 | `param:Animate.TgtZone` |
| 7 | `repeat:until.spliced-pass` |
| 6 | `unless:payer:TargetedController` |
| 5 | `api:AssignGroup` |
| 5 | `condition:after-changezone` |
| 5 | `count:ValidHand` |
| 5 | `param:Draw.RememberDrawn` |
| 5 | `valid:Teamwork` |
| 5 | `zone:ChangeZone.Shuffle` |
| 4 | `api:BecomesBlocked` |
| 4 | `condition:after-dealdamage` |
| 4 | `defined:Sacrificed` |
| 4 | `param:Branch.BranchConditionSVar` |
| 4 | `param:DealDamage.DamageSource` |
| 4 | `param:TwoPiles.DefinedCards` |
| 4 | `repeat:DealDamage.NumDmg.expr` |
| 4 | `valid:cmcEQX` |
| 3 | `api:Balance` |
| 3 | `api:BidLife` |
| 3 | `api:ControlSpell` |
| 3 | `api:Draft` |
| 3 | `api:VillainousChoice` |
| 3 | `count:Bargained` |
| 3 | `count:LastStateGraveyardWithFallback` |
| 3 | `expr:Dig.DigNum` |
| 3 | `keyword:Debuff.Indestructible` |
| 3 | `param:ChangeText.Duration` |
| 3 | `param:ChangeZone.AtEOT` |
| 3 | `param:ChangeZone.CheckSVar` |
| 3 | `param:ChangeZone.DefinedPlayer` |
| 3 | `param:ChangeZone.SameNameAsEach` |
| 3 | `param:ChangeZone.StaticEffect` |
| 3 | `param:ChangeZone.TargetsWithSameCreatureType` |
| 3 | `param:ChangeZoneAll.Shuffle` |
| 3 | `param:CopyPermanent.AtEOTTrig` |
| 3 | `param:Destroy.CheckSVar` |

### Top 40: Activated abilities and triggers (A: non-SP, T:)

| Faces | Reason |
|---:|---|
| 82 | `trigger:SetInMotion` |
| 69 | `trigger:ChaosEnsues` |
| 45 | `trigger:CrankContraption` |
| 39 | `trigger:Specializes` |
| 32 | `trigger:Mutates` |
| 27 | `api:Draft` |
| 14 | `trigger:PlaneswalkedTo` |
| 12 | `api:Abandon` |
| 12 | `api:AssembleContraption` |
| 12 | `param:ChangeZone.AttachedTo` |
| 11 | `api:PutSticker` |
| 11 | `trigger:endsEffect.mayPlay` |
| 10 | `api:OpenAttraction` |
| 10 | `param:Mana.SubAbility` |
| 8 | `api:VillainousChoice` |
| 8 | `defined:DealDamage.TriggeredDefender.Opponent & Valid Planeswalker.TriggeredDefender` |
| 8 | `defined:Enchanted` |
| 8 | `duration:Perpetual` |
| 8 | `param:ChangeZone.GainControl` |
| 7 | `api:Meld` |
| 7 | `count:ValidHand` |
| 7 | `grants:Replacements` |
| 7 | `param:ChangeZone.StaticEffect` |
| 7 | `param:ChangeZoneAll.ExileFaceDown` |
| 7 | `param:CopyPermanent.RememberTokens` |
| 7 | `param:Pump.PumpZone` |
| 7 | `static:mode.Continuous` |
| 7 | `valid:bargained` |
| 7 | `valid:cmcEQX` |
| 6 | `api:Heist` |
| 6 | `condition:Remembered` |
| 6 | `replacement:prevent:ValidTarget` |
| 6 | `trigger-param:SpellCast.ValidSA` |
| 6 | `trigger:remembered` |
| 6 | `unless:per-counter` |
| 6 | `zone:ChangeZone.Shuffle` |
| 5 | `count:CastSA` |
| 5 | `count:PlayerCountPropertyYou` |
| 5 | `defined:DealDamage.TriggeredActivator` |
| 5 | `defined:Pump.AttachedBy Sacrificed & Valid Creature.sharesCreatureTypeWith AttachedBy Sacrificed` |

### Top 40: Statics and replacements (whole face vetoed)

| Faces | Reason |
|---:|---|
| 8 | `replacement:Moved.PayBeforeETB` |
| 6 | `replacement:DamageDone.Counters` |
| 6 | `static:AlternativeCost:count:PlayerCountOpponents` |
| 6 | `static:CantPlayLand` |
| 6 | `static:ReduceCost:cond:Relative` |
| 5 | `replacement:Moved.SurpriseETB` |
| 5 | `static-param:Continuous.AddAbility.DealDamage` |
| 5 | `static:AlternativeCost` |
| 5 | `static:MayLookAt:maylookat:zone.Hand` |
| 5 | `static:MayPlay:mayplay:valid-sa` |
| 4 | `count:AffectedX` |
| 4 | `keyword:Protection` |
| 4 | `replacement:DamageDone.Prevent` |
| 3 | `count:ValidHand` |
| 3 | `replacement:CreateToken.DBCopy` |
| 3 | `replacement:DamageDone.DmgEnchanted` |
| 3 | `replacement:DamageDone.DmgTwice` |
| 3 | `replacement:Destroy.DBRegeneration` |
| 3 | `replacement:GainLife.RLoseLife` |
| 3 | `replacement:Moved.DBExile` |
| 3 | `replacement:Moved.Exile` |
| 3 | `replacement:Moved.PayLife` |
| 3 | `replacement:TurnFaceUp.AddCounters` |
| 3 | `replacement:Untap` |
| 3 | `static:ActivateAbilityAsIfHaste` |
| 3 | `static:Activations` |
| 3 | `static:CanAttackIfHaste` |
| 3 | `static:CantAttack` |
| 3 | `static:CantBeCast:param:CantBeCast.Caster` |
| 3 | `static:CantBlockBy` |
| 3 | `static:CantPayLife` |
| 3 | `static:ManaRestriction` |
| 3 | `static:MustTarget` |
| 3 | `static:NoCleanupDamage` |
| 3 | `static:ReduceCost:amount:X` |
| 3 | `static:ReduceCost:cond:zone:Hand` |
| 3 | `static:ReduceCost:validSpell:Spell.Bargain` |
| 3 | `static:mode.CantCrew` |
| 3 | `type:AllNonBasicLandType` |
| 3 | `zone-keyword:Improvise` |

### Sole blockers grouped by effect API

Spells, abilities, triggers and statics combined; grouped by the API named in the reason.

| Faces | API | Reasons |
|---:|---|---|
| 354 | `(trigger)` | `trigger:SetInMotion` 82, `trigger:ChaosEnsues` 69, `trigger:CrankContraption` 45 |
| 253 | `(valid)` | `valid:cmcEQX` 11, `valid:Player` 9, `valid:bargained` 7 |
| 238 | `(static)` | `static:mode.Continuous` 8, `static:AlternativeCost:count:PlayerCountOpponents` 6, `static:CantPlayLand` 6 |
| 225 | `(replacement)` | `replacement:prevent:ValidTarget` 9, `replacement:Moved.PayBeforeETB` 8, `replacement:DamageDone` 7 |
| 121 | `(count)` | `count:ValidHand` 15, `count:PlayerCountPropertyYou` 6, `count:CastSA` 5 |
| 120 | `(defined)` | `defined:DealDamage.TriggeredDefender.Opponent & Valid Planeswalker.TriggeredDefender` 8, `defined:Enchanted` 8, `defined:Sacrificed` 6 |
| 117 | `(trigger-param)` | `trigger-param:SpellCast.ValidSA` 6, `trigger-param:ChangesZone.CheckOnTriggeredCard` 5, `trigger-param:Attacks.FirstCombat` 4 |
| 114 | `ChangeZone` | `param:ChangeZone.AttachedTo` 14, `param:ChangeZone.StaticEffect` 10, `param:ChangeZone.DefinedPlayer` 8 |
| 73 | `(repeat)` | `repeat:until.spliced-pass` 9, `repeat:ChooseCard.Choices` 5, `repeat:DealDamage.NumDmg.expr` 5 |
| 68 | `(keyword)` | `keyword:Protection` 4, `keyword:Debuff.Indestructible` 3, `keyword:Equip:2` 3 |
| 55 | `(trigger-valid)` | `trigger-valid:ValidSource.Spell.Aura` 5, `trigger-valid:Card.Adventure` 3, `trigger-valid:Card.EffectSource` 2 |
| 53 | `(unless)` | `unless:payer:TargetedController` 7, `unless:per-counter` 6, `unless:payer:TriggeredTargetController` 3 |
| 49 | `(condition)` | `condition:after-changezone` 9, `condition:Remembered` 6, `condition:after-dealdamage` 5 |
| 47 | `(trigger-cost)` | `trigger-cost:Forage` 4, `trigger-cost:Discard<0/Hand>` 3, `trigger-cost:ExileFromGrave<1/CARDNAME>` 3 |
| 43 | `(zone)` | `zone:ChangeZone.Shuffle` 11, `zone:ChangeZone.Destination.Library` 5, `zone:ChangeZone.Destination.Graveyard` 3 |
| 37 | `(expr)` | `expr:Dig.DigNum` 6, `expr:DealDamage.NumDmg` 4, `expr:ChangeZone.ChangeNum` 3 |
| 33 | `Effect` | `param:Effect.SetChosenNumber.reader` 7, `param:Effect.EffectOwner` 5, `param:Effect.AtEOT` 2 |
| 30 | `Draft` | `api:Draft` 30 |
| 30 | `Pump` | `param:Pump.PumpZone` 7, `param:Pump.CanBlockAmount` 6, `param:Pump.CanBlockAny` 3 |
| 27 | `Animate` | `param:Animate.TgtZone` 11, `param:Animate.RemoveAllAbilities+grants` 5, `param:Animate.Optional` 4 |
| 26 | `(prompt)` | `prompt:after-changezone` 12, `prompt:after-discard` 4, `prompt:after-token` 3 |
| 26 | `CopyPermanent` | `param:CopyPermanent.RememberTokens` 7, `param:CopyPermanent.AtEOTTrig` 4, `param:CopyPermanent.AtEOT` 3 |
| 24 | `(static-param)` | `static-param:Continuous.AddAbility.DealDamage` 5, `static-param:Continuous.AddAbility.Pump` 2, `static-param:Continuous.AddHiddenKeyword` 2 |
| 24 | `CopySpellAbility` | `param:CopySpellAbility.Controller` 6, `param:CopySpellAbility.NonLegendary` 5, `param:CopySpellAbility.RememberNewCard` 5 |
| 22 | `(duration)` | `duration:Perpetual` 15, `duration:Debuff.Permanent` 2, `duration:End of Turn` 1 |
| 22 | `DealDamage` | `param:DealDamage.DamageSource` 8, `param:DealDamage.Radiance` 3, `param:DealDamage.ReplaceDyingDefined` 2 |
| 21 | `(targets)` | `targets:ChangeZoneAll` 7, `targets:many` 4, `targets:DestroyAll` 3 |
| 20 | `(choose)` | `choose:spell-reader` 14, `choose:type-Land` 2, `choose:color-shape` 1 |
| 20 | `Play` | `param:Play.AllowRepeats` 3, `param:Play.Valid` 3, `param:Play.ManaConversion` 2 |
| 19 | `AssembleContraption` | `api:AssembleContraption` 19 |
| 18 | `(grants)` | `grants:Replacements` 8, `grants:staticAbilities` 3, `grants:Abilities.cost` 2 |
| 18 | `Mana` | `param:Mana.SubAbility` 10, `param:Mana.ActivationZone` 3, `param:Mana.CombatMana` 2 |
| 17 | `ChangeZoneAll` | `param:ChangeZoneAll.ExileFaceDown` 8, `param:ChangeZoneAll.Shuffle` 4, `param:ChangeZoneAll.StaticEffect` 2 |
| 16 | `Dig` | `param:Dig.ExileWithCounters` 3, `param:Dig.WithTotalCMC` 3, `param:Dig.DestZone2Optional` 2 |
| 16 | `RepeatEach` | `param:RepeatEach.DefinedCards:ChosenCard` 4, `param:RepeatEach.RepeatOptionalForEachPlayer` 3, `param:RepeatEach.ChooseOrder:targeted` 1 |
| 15 | `Draw` | `param:Draw.RememberDrawn` 8, `param:Draw.ManaRestriction` 1, `param:Draw.PlayerTurn` 1 |
| 14 | `(token-param)` | `token-param:Token.ValidTgts` 3, `token-param:Token.AttachedTo` 2, `token-param:Token.RememberSource` 2 |
| 13 | `(trigger-mana)` | `trigger-mana:unread` 3, `trigger-mana:effect` 2, `trigger-mana:produced:Combo Any` 2 |
| 13 | `(zone-keyword)` | `zone-keyword:Improvise` 3, `zone-keyword:Deathtouch` 1, `zone-keyword:Delve` 1 |
| 13 | `Sacrifice` | `param:Sacrifice.ChangeNum` 5, `param:Sacrifice.Destroy` 2, `param:Sacrifice.Mode` 2 |

## Keyword lines (`K:`)

18627 `K:` lines on 14633 faces; 6082 have a spec parser, 5894 of those parse completely. Informational: these never veto a face or count toward the automated totals.

| Lines | Parsed | Keyword | Parser reasons |
|---:|---:|---|---|
| 1269 | 1269 | `Enchant` |  |
| 656 | 639 | `Equip` | `keyword:Equip.cost` 9, `keyword:Equip.reducecost` 7, `keyword:Equip.selector` 1 |
| 479 | 461 | `etbCounter` | `keyword:etbCounter.count` 16, `keyword:etbCounter.condition` 1, `keyword:etbCounter.type` 1 |
| 430 | 234 | `ETBReplacement` | `keyword:ETBReplacement.variant` 33, `keyword:ETBReplacement.counter` 9, `keyword:ETBReplacement.etbcopy:param:AddTriggers` 8, `keyword:ETBReplacement.etbcopy:param:SubAbility` 7 |
| 306 | 306 | `Cycling` |  |
| 241 | 239 | `Kicker` | `keyword:Kicker.cost:unknown:Forage` 1, `keyword:Kicker.cost:unknown:XMin1` 1 |
| 222 | 219 | `Protection` | `keyword:Protection.selector` 3 |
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
| 28 | 15 | `Backup` | `keyword:Backup.grant` 11, `keyword:Backup.grants:staticAbilities.CombatDamageToughness` 1, `keyword:Backup.repeat:CopyPermanent.Defined` 1, `keyword:Backup.trigger:remembered` 1 |
| 28 | 18 | `Overload` | `keyword:Overload.api:Animate` 4, `keyword:Overload.api:CopyPermanent` 1, `keyword:Overload.api:Counter` 1, `keyword:Overload.api:Discard` 1 |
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

