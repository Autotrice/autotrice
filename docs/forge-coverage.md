Generated 2026-12-23 from commander-rules 8ae60a3bb (FORGE_COVERAGE_SHA) against the Forge cardsfolder. Regenerate with FORGE_CARDSFOLDER, FORGE_COVERAGE_SHA and FORGE_COVERAGE_OUT=docs/forge-coverage.md set, running forge_coverage_test.

## Totals

- Fully automated (no blocking reason; includes faces with nothing to do): 32719 (92.2%)
- Partly automated (something automated, something blocked): 743 (2.1%)
- Manual (nothing automated, something blocked): 2009 (5.7%)
- Files: 34482, faces: 35471
- Faces with anything automated: 31192 (87.9%)
- Faces with no abilities, statics or replacements: 2267 (6.4%)
- Faces with abilities, all automated: 30452 (85.9%)
- Faces vetoed by a static or replacement: 449 (1.3%)
- Abilities supported: 34988 / 37739 (92.7%)
- Spell abilities (SP$) supported: 7193 / 7774 (92.5%)

## Top 25 refusal reasons by card face

Every blocking reason counted once per face, whether or not it is the only one. These drive the next slices.

| Faces | Reason |
|---:|---|
| 158 | `trigger:ChaosEnsues` |
| 126 | `duration:Perpetual` |
| 84 | `trigger:SetInMotion` |
| 68 | `makecard:name` |
| 58 | `trigger:PlaneswalkedTo` |
| 45 | `trigger:CrankContraption` |
| 42 | `trigger:Specializes` |
| 42 | `trigger:remembered` |
| 41 | `param:MakeCard.DefinedName` |
| 40 | `api:Draft` |
| 34 | `api:PutSticker` |
| 32 | `replacement:Moved.ChangeZone` |
| 32 | `valid:Player` |
| 30 | `param:ChangeZone.DefinedPlayer` |
| 23 | `replacement:DamageDone.body:ReplaceEffect` |
| 21 | `api:OpenAttraction` |
| 20 | `api:Intensify` |
| 20 | `param:AnimateAll.Zone` |
| 20 | `repeat:until.spliced-pass` |
| 20 | `zone:ChangeZone.Origin.Exile` |
| 20 | `zone:ChangeZoneAll.Origin.Graveyard` |
| 19 | `api:AssembleContraption` |
| 19 | `param:MakeCard.Spellbook` |
| 19 | `zone:ChangeZone.Origin.Graveyard` |
| 18 | `api:Abandon` |

## Sole blockers

1777 faces have exactly one blocking reason (fixing it automates the face); 975 have two or more. A reason is counted once per face. Counts only, no card names.

### Top 40: Spells (SP$ abilities)

| Faces | Reason |
|---:|---|
| 11 | `duration:Perpetual` |
| 11 | `repeat:until.spliced-pass` |
| 8 | `param:CopySpellAbility.Controller` |
| 7 | `api:AssembleContraption` |
| 6 | `param:RepeatEach.RepeatCards:memory` |
| 6 | `prompt:after-changezone` |
| 6 | `trigger:remembered` |
| 5 | `param:DealDamage.DamageSource` |
| 5 | `param:TwoPiles.DefinedCards` |
| 4 | `param:Branch.BranchConditionSVar` |
| 4 | `param:ChangeZone.DefinedPlayer` |
| 4 | `prompt:after-sacrifice` |
| 4 | `replacement:DamageDone.body:ReplaceEffect` |
| 3 | `api:Draft` |
| 3 | `param:ChangeZone.SameNameAsEach` |
| 3 | `param:Pump.Radiance` |
| 3 | `trigger-mana:unread` |
| 3 | `valid:Player` |
| 2 | `api:ControlPlayer` |
| 2 | `api:Heist` |
| 2 | `api:OpenAttraction` |
| 2 | `branch:after-changezone` |
| 2 | `count:SpellTargeted` |
| 2 | `defined:Collected` |
| 2 | `dig:destination` |
| 2 | `expr:ChangeZone.ChangeNum` |
| 2 | `param:AlterAttribute.Activate` |
| 2 | `param:ChangeZone.AnnounceType` |
| 2 | `param:ChangeZone.AttachedTo` |
| 2 | `param:ChangeZone.StaticEffect` |
| 2 | `param:ChooseCard.WithTotalPower` |
| 2 | `param:CopyPermanent.Controller` |
| 2 | `param:DamageAll.DamageSource` |
| 2 | `param:DealDamage.Radiance` |
| 2 | `param:Effect.Abilities` |
| 2 | `param:Explore.Num` |
| 2 | `param:Pump.CanBlockAmount` |
| 2 | `param:PumpAll.Defined` |
| 2 | `param:RollDice.Modifier` |
| 2 | `replacement:DamageDone.DBTrigger` |

### Top 40: Activated abilities and triggers (A: non-SP, T:)

| Faces | Reason |
|---:|---|
| 82 | `trigger:SetInMotion` |
| 81 | `trigger:ChaosEnsues` |
| 45 | `trigger:CrankContraption` |
| 39 | `trigger:Specializes` |
| 27 | `api:Draft` |
| 24 | `duration:Perpetual` |
| 14 | `trigger:PlaneswalkedTo` |
| 13 | `api:Abandon` |
| 12 | `api:AssembleContraption` |
| 12 | `api:OpenAttraction` |
| 11 | `api:PutSticker` |
| 10 | `param:Mana.SubAbility` |
| 8 | `defined:DealDamage.TriggeredDefender.Opponent & Valid Planeswalker.TriggeredDefender` |
| 8 | `param:ChangeZone.AttachedTo` |
| 8 | `param:ChangeZone.GainControl` |
| 8 | `param:CopyPermanent.RememberTokens` |
| 8 | `valid:Player` |
| 7 | `grants:staticAbilities` |
| 7 | `param:ChangeZone.DefinedPlayer` |
| 7 | `replacement:DamageDone.body:ReplaceEffect` |
| 7 | `replacement:Moved.ChangeZone` |
| 6 | `api:Heist` |
| 6 | `param:DealDamage.DamageSource` |
| 6 | `param:Effect.ValidTgts` |
| 5 | `param:DamageAll.DamageSource` |
| 5 | `repeat:until.spliced-pass` |
| 5 | `replacement:DamageDone` |
| 5 | `trigger-valid:ValidSource.Spell.Aura` |
| 5 | `trigger-zone:Destination.Ante` |
| 4 | `amount:after-dig` |
| 4 | `count:Devoured` |
| 4 | `expr:DealDamage.NumDmg` |
| 4 | `param:CopySpellAbility.Controller` |
| 4 | `param:Pump.CanBlockAmount` |
| 4 | `param:RepeatEach.RepeatCards:memory` |
| 4 | `prompt:after-discard` |
| 4 | `replacement:prevent:ValidTarget` |
| 4 | `trigger-cost:Forage` |
| 4 | `trigger-param:AbilityCast.ValidSA` |
| 4 | `trigger-param:ChangesZone.CheckOnTriggeredCard` |

### Top 40: Statics and replacements (whole face vetoed)

| Faces | Reason |
|---:|---|
| 15 | `replacement:Moved.ChangeZone` |
| 7 | `static:AlternativeCost:other-spells` |
| 6 | `replacement:DamageDone.body:ReplaceEffect` |
| 6 | `static:AlternativeCost` |
| 6 | `static:MayLookAt:maylookat:zone.Hand` |
| 6 | `static:ReduceCost:cond:Relative` |
| 5 | `replacement:CreateToken.ReplaceToken` |
| 5 | `replacement:Moved.PutCounter` |
| 5 | `static:MayPlay:mayplay:valid-sa` |
| 3 | `replacement:DamageDone.Prevent` |
| 3 | `replacement:Moved.ChoosePlayer` |
| 3 | `replacement:Moved.StoreSVar` |
| 3 | `replacement:Untap` |
| 3 | `static:ActivateAbilityAsIfHaste` |
| 3 | `static:Activations` |
| 3 | `static:CanAttackIfHaste` |
| 3 | `static:CantAttack` |
| 3 | `static:CantBeCopied` |
| 3 | `static:IgnoreHexproof` |
| 3 | `static:ManaRestriction` |
| 3 | `static:MayPlay:mayplay:flash-cost-only` |
| 3 | `static:MustTarget` |
| 3 | `static:ReduceCost:cond:zone:Hand` |
| 2 | `count:ValidLibrary` |
| 2 | `keyword:Cumulative upkeep:1` |
| 2 | `keyword:Landwalk` |
| 2 | `replacement:AddCounter.ReplaceCounter` |
| 2 | `replacement:DamageDone.body:ReplaceDamage` |
| 2 | `replacement:DamageDone.body:Sacrifice` |
| 2 | `replacement:Destroy.Sacrifice` |
| 2 | `replacement:Draw.Discard` |
| 2 | `replacement:Draw.Effect` |
| 2 | `replacement:Draw.LosesGame` |
| 2 | `replacement:Moved.ChooseType` |
| 2 | `replacement:Moved.Discard` |
| 2 | `replacement:ProduceMana.ReplaceMana` |
| 2 | `static-param:Continuous.AddHiddenKeyword` |
| 2 | `static-param:Continuous.ManaConversion` |
| 2 | `static:AlternativeCost:param:ManaRestriction` |
| 2 | `static:CantPlayLand` |

### Sole blockers grouped by effect API

Spells, abilities, triggers and statics combined; grouped by the API named in the reason.

| Faces | API | Reasons |
|---:|---|---|
| 306 | `(trigger)` | `trigger:SetInMotion` 82, `trigger:ChaosEnsues` 81, `trigger:CrankContraption` 45 |
| 167 | `(replacement)` | `replacement:Moved.ChangeZone` 24, `replacement:DamageDone.body:ReplaceEffect` 17, `replacement:CreateToken.ReplaceToken` 6 |
| 158 | `(static)` | `static:AlternativeCost:other-spells` 7, `static:AlternativeCost` 6, `static:MayLookAt:maylookat:zone.Hand` 6 |
| 101 | `(valid)` | `valid:Player` 13, `valid:ValidTgts.dealtDamageToYouThisTurn` 4, `valid:You` 3 |
| 74 | `ChangeZone` | `param:ChangeZone.DefinedPlayer` 11, `param:ChangeZone.AttachedTo` 10, `param:ChangeZone.GainControl` 9 |
| 59 | `(count)` | `count:Devoured` 4, `count:Tapped` 3, `count:ValidHand` 3 |
| 47 | `(defined)` | `defined:DealDamage.TriggeredDefender.Opponent & Valid Planeswalker.TriggeredDefender` 8, `defined:Collected` 2, `defined:Pump.You` 2 |
| 44 | `(trigger-param)` | `trigger-param:AbilityCast.ValidSA` 4, `trigger-param:ChangesZone.CheckOnTriggeredCard` 4, `trigger-param:ChangesZone.OptionalDecider` 4 |
| 40 | `(duration)` | `duration:Perpetual` 35, `duration:ThisTurnAndNextTurn` 1, `duration:UntilAnimatedFaceup` 1 |
| 39 | `(repeat)` | `repeat:until.spliced-pass` 16, `repeat:Bookkeeping.RememberObjects` 2, `repeat:ChangeZone.ChangeNum.expr` 2 |
| 30 | `Draft` | `api:Draft` 30 |
| 28 | `(trigger-valid)` | `trigger-valid:ValidSource.Spell.Aura` 5, `trigger-valid:ValidSource.Instant,Sorcery` 2, `trigger-valid:ValidSource.IsGoaded` 2 |
| 28 | `RepeatEach` | `param:RepeatEach.RepeatCards:memory` 10, `param:RepeatEach.NextTurnForEachPlayer` 2, `param:RepeatEach.RepeatPlayers:Targeted` 2 |
| 25 | `(trigger-cost)` | `trigger-cost:Forage` 4, `trigger-cost:CollectEvidence<4>` 3, `trigger-cost:CollectEvidence<3>` 1 |
| 24 | `(prompt)` | `prompt:after-changezone` 8, `prompt:after-discard` 5, `prompt:after-sacrifice` 5 |
| 24 | `Effect` | `param:Effect.ValidTgts` 7, `param:Effect.Abilities` 3, `param:Effect.EffectOwner` 3 |
| 23 | `(expr)` | `expr:DealDamage.NumDmg` 4, `expr:ChangeZone.ChangeNum` 3, `expr:AddTurn.NumTurns` 2 |
| 21 | `CopySpellAbility` | `param:CopySpellAbility.Controller` 12, `param:CopySpellAbility.CopyForEachCanTarget` 4, `param:CopySpellAbility.DefinedTarget` 2 |
| 21 | `DealDamage` | `param:DealDamage.DamageSource` 11, `param:DealDamage.Radiance` 3, `param:DealDamage.Announce` 2 |
| 20 | `(zone)` | `zone:ChangeZone.Origin.All` 2, `zone:ChangeZone.Origin.Library` 2, `zone:Hand` 2 |
| 19 | `AssembleContraption` | `api:AssembleContraption` 19 |
| 18 | `(keyword)` | `keyword:Cumulative upkeep:1` 2, `keyword:Landwalk` 2, `keyword:Protection:Player.Opponent:each of your opponents` 2 |
| 18 | `Mana` | `param:Mana.SubAbility` 10, `param:Mana.ActivationZone` 3, `param:Mana.Activation` 2 |
| 17 | `(condition)` | `condition:after-destroy` 3, `condition:Remembered` 2, `condition:after-changezone` 2 |
| 17 | `(grants)` | `grants:staticAbilities` 7, `grants:Replacements` 4, `grants:Triggers.zone:Exile` 2 |
| 17 | `CopyPermanent` | `param:CopyPermanent.RememberTokens` 8, `param:CopyPermanent.AddStaticAbilities` 2, `param:CopyPermanent.Controller` 2 |
| 16 | `Pump` | `param:Pump.CanBlockAmount` 6, `param:Pump.Radiance` 3, `param:Pump.PumpZone` 2 |
| 15 | `PutCounter` | `param:PutCounter.CounterNumPerDefined` 3, `param:PutCounter.Placer` 3, `param:PutCounter.Chooser` 2 |
| 14 | `OpenAttraction` | `api:OpenAttraction` 14 |
| 13 | `(amount)` | `amount:after-dig` 5, `amount:UrzaAmount` 3, `amount:PreventDamage.target` 1 |
| 13 | `(static-param)` | `static-param:Continuous.AddHiddenKeyword` 2, `static-param:Continuous.ManaConversion` 2, `static-param:Continuous.AddAbility` 1 |
| 13 | `Abandon` | `api:Abandon` 13 |
| 12 | `(unless)` | `unless:cost:DefinedCost_ChosenCard` 1, `unless:cost:DefinedCost_Remembered_Minus2` 1, `unless:cost:DefinedSACost_TriggeredSpellAbility` 1 |
| 12 | `PutSticker` | `api:PutSticker` 12 |
| 10 | `(targets)` | `targets:ChangeZoneAll` 4, `targets:many` 2, `targets:none` 2 |
| 10 | `(token-param)` | `token-param:Token.AttachedTo` 2, `token-param:Token.RememberSource` 2, `token-param:Token.TokenToughness` 2 |
| 8 | `(branch)` | `branch:after-changezone` 2, `branch:after-dig` 1, `branch:after-diguntil` 1 |
| 8 | `Dig` | `param:Dig.WithTotalCMC` 3, `param:Dig.Attacking` 1, `param:Dig.ForEachColorPair` 1 |
| 8 | `Heist` | `api:Heist` 8 |
| 8 | `Play` | `param:Play.WithTotalCMC` 3, `param:Play.ValidSA` 2, `param:Play.RememberObjects` 1 |

## Keyword lines (`K:`)

18664 `K:` lines on 14633 faces; 6963 have a spec parser, 6783 of those parse completely. Informational: these never veto a face or count toward the automated totals.

| Lines | Parsed | Keyword | Parser reasons |
|---:|---:|---|---|
| 1269 | 1269 | `Enchant` |  |
| 656 | 655 | `Equip` | `keyword:Equip.selector` 1 |
| 516 | 503 | `etbCounter` | `keyword:etbCounter.count` 12, `keyword:etbCounter.type` 1 |
| 430 | 236 | `ETBReplacement` | `keyword:ETBReplacement.variant` 33, `keyword:ETBReplacement.counter` 9, `keyword:ETBReplacement.etbcopy:param:AddTriggers` 8, `keyword:ETBReplacement.etbcopy:param:SubAbility` 7 |
| 306 | 306 | `Cycling` |  |
| 241 | 239 | `Kicker` | `keyword:Kicker.cost:unknown:Forage` 1, `keyword:Kicker.cost:unknown:XMin1` 1 |
| 225 | 225 | `Ward` |  |
| 222 | 221 | `Protection` | `keyword:Protection.selector` 1 |
| 218 | 212 | `Flashback` | `keyword:Flashback.field:extra` 6, `keyword:Flashback.cost:unknown:XMin1` 1 |
| 193 | 193 | `Crew` |  |
| 153 | 153 | `Morph` |  |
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
| 47 | 47 | `Disguise` |  |
| 46 | 46 | `Start your engines` |  |
| 45 | 45 | `Ninjutsu` |  |
| 44 | 44 | `Toxic` |  |
| 42 | 42 | `Cascade` |  |
| 40 | 40 | `Buyback` |  |
| 37 | 37 | `Bushido` |  |
| 37 | 37 | `Storm` |  |
| 36 | 36 | `Evoke` |  |
| 35 | 35 | `Exalted` |  |
| 35 | 35 | `Rebound` |  |
| 33 | 32 | `Escape` | `keyword:Escape.escape:exileAmount` 1 |
| 32 | 32 | `Saddle` |  |
| 31 | 31 | `Megamorph` |  |
| 30 | 30 | `Ascend` |  |
| 30 | 30 | `Flanking` |  |
| 28 | 15 | `Backup` | `keyword:Backup.grant` 11, `keyword:Backup.grants:staticAbilities.CombatDamageToughness` 1, `keyword:Backup.trigger:remembered` 1 |
| 28 | 20 | `Overload` | `keyword:Overload.api:Animate` 4, `keyword:Overload.api:CopyPermanent` 1, `keyword:Overload.api:Counter` 1, `keyword:Overload.api:Discard` 1 |
| 27 | 27 | `Sneak` |  |
| 27 | 27 | `Soulshift` |  |
| 26 | 26 | `Firebending` |  |
| 25 | 25 | `Exploit` |  |
| 25 | 25 | `Soulbond` |  |
| 24 | 22 | `Craft` | `keyword:Craft.material:none` 1, `keyword:Craft.selector:Permanent.Other+withSharedCardType` 1 |
| 24 | 23 | `Devour` | `keyword:Devour.count` 1 |
| 24 | 24 | `Persist` |  |
| 23 | 22 | `Bloodthirst` | `keyword:Bloodthirst.amount` 1 |
| 23 | 23 | `Evolve` |  |
| 22 | 22 | `Bargain` |  |
| 22 | 22 | `Undying` |  |
| 21 | 20 | `Reconfigure` | `keyword:Reconfigure.cost` 1 |
| 21 | 21 | `Spree` |  |
| 21 | 21 | `Vanishing` |  |
| 19 | 0 | `Extort` | `keyword:Extort.aflifelost` 19 |
| 19 | 19 | `Job select` |  |
| 19 | 19 | `Living Weapon` |  |
| 19 | 19 | `Mentor` |  |
| 19 | 19 | `Multikicker` |  |
| 18 | 18 | `Fading` |  |
| 18 | 18 | `Retrace` |  |
| 17 | 17 | `Miracle` |  |
| 16 | 16 | `Fabricate` |  |
| 16 | 15 | `Mayhem` | `keyword:Mayhem.field:cost` 1 |
| 15 | 15 | `Awaken` |  |
| 15 | 15 | `For Mirrodin` |  |
| 15 | 15 | `Mobilize` |  |
| 15 | 15 | `Rampage` |  |
| 15 | 15 | `Umbra armor` |  |
| 14 | 14 | `Annihilator` |  |
| 14 | 14 | `Battle cry` |  |
| 14 | 14 | `Dredge` |  |
| 13 | 13 | `Jump-start` |  |
| 12 | 12 | `Harmonize` |  |
| 12 | 12 | `Outlast` |  |
| 12 | 12 | `Training` |  |
| 11 | 11 | `Afterlife` |  |
| 10 | 10 | `Afflict` |  |
| 10 | 0 | `Companion` | `keyword:Companion.specialaction` 10 |
| 10 | 10 | `Increment` |  |
| 10 | 10 | `Prowl` |  |
| 9 | 9 | `Dethrone` |  |
| 9 | 9 | `Ingest` |  |
| 8 | 8 | `Provoke` |  |
| 7 | 6 | `Recover` | `keyword:Recover.cost` 1 |
| 7 | 7 | `Tiered` |  |
| 5 | 5 | `Prevent all damage that would be dealt to CARDNAME.` |  |
| 5 | 5 | `Undaunted` |  |
| 3 | 3 | `Prevent all combat damage that would be dealt to CARDNAME.` |  |
| 2 | 0 | `MustBeBlockedByAll` | `keyword:MustBeBlockedBy.selector` 2 |
| 1 | 1 | `Prevent all combat damage that would be dealt to and dealt by CARDNAME.` |  |

11584 further `K:` lines (151 keyword names) have no spec parser yet.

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
| 43 | `Bestow` |
| 40 | `Fear` |
| 39 | `Shadow` |

