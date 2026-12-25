Generated 2026-12-24 from commander-rules 7b6f71d20 (FORGE_COVERAGE_SHA) against the Forge cardsfolder. Regenerate with FORGE_CARDSFOLDER, FORGE_COVERAGE_SHA and FORGE_COVERAGE_OUT=docs/forge-coverage.md set, running forge_coverage_test.

## Totals

- Fully automated (no blocking reason; includes faces with nothing to do): 33029 (93.1%)
- Partly automated (something automated, something blocked): 684 (1.9%)
- Manual (nothing automated, something blocked): 1758 (5.0%)
- Files: 34482, faces: 35471
- Faces with anything automated: 31554 (89.0%)
- Faces with no abilities, statics or replacements: 2156 (6.1%)
- Faces with abilities, all automated: 30873 (87.0%)
- Faces vetoed by a static or replacement: 393 (1.1%)
- Abilities supported: 35593 / 38048 (93.5%)
- Spell abilities (SP$) supported: 7266 / 7774 (93.5%)

## Top 25 refusal reasons by card face

Every blocking reason counted once per face, whether or not it is the only one. These drive the next slices.

| Faces | Reason |
|---:|---|
| 158 | `trigger:ChaosEnsues` |
| 126 | `duration:Perpetual` |
| 84 | `trigger:SetInMotion` |
| 69 | `makecard:name` |
| 58 | `trigger:PlaneswalkedTo` |
| 45 | `trigger:CrankContraption` |
| 42 | `param:MakeCard.DefinedName` |
| 42 | `trigger:Specializes` |
| 42 | `trigger:remembered` |
| 34 | `api:PutSticker` |
| 32 | `replacement:Moved.ChangeZone` |
| 32 | `valid:Player` |
| 24 | `param:ChangeZone.DefinedPlayer` |
| 21 | `api:OpenAttraction` |
| 20 | `api:Intensify` |
| 20 | `param:AnimateAll.Zone` |
| 20 | `repeat:until.spliced-pass` |
| 20 | `replacement:DamageDone.body:ReplaceEffect` |
| 20 | `zone:ChangeZone.Origin.Exile` |
| 20 | `zone:ChangeZoneAll.Origin.Graveyard` |
| 19 | `api:AssembleContraption` |
| 19 | `param:MakeCard.Spellbook` |
| 19 | `zone:ChangeZone.Origin.Graveyard` |
| 18 | `api:Abandon` |
| 17 | `makecard:not-conjure` |

## Sole blockers

1540 faces have exactly one blocking reason (fixing it automates the face); 902 have two or more. A reason is counted once per face. Counts only, no card names.

### Top 40: Spells (SP$ abilities)

| Faces | Reason |
|---:|---|
| 12 | `duration:Perpetual` |
| 10 | `repeat:until.spliced-pass` |
| 7 | `api:AssembleContraption` |
| 6 | `param:RepeatEach.RepeatCards:memory` |
| 6 | `prompt:after-changezone` |
| 6 | `trigger:remembered` |
| 5 | `param:DealDamage.DamageSource` |
| 5 | `param:TwoPiles.DefinedCards` |
| 3 | `param:Branch.BranchConditionSVar` |
| 3 | `param:ChangeZone.SameNameAsEach` |
| 3 | `param:Pump.Radiance` |
| 3 | `param:RollDice.Modifier` |
| 3 | `replacement:DamageDone.body:ReplaceEffect` |
| 3 | `trigger-mana:unread` |
| 2 | `api:ControlPlayer` |
| 2 | `api:Heist` |
| 2 | `api:OpenAttraction` |
| 2 | `branch:after-changezone` |
| 2 | `condition:after-changezone` |
| 2 | `count:SpellTargeted` |
| 2 | `defined:Collected` |
| 2 | `dig:destination` |
| 2 | `param:AlterAttribute.Activate` |
| 2 | `param:ChangeZone.AnnounceType` |
| 2 | `param:ChangeZone.DefinedPlayer` |
| 2 | `param:ChangeZone.StaticEffect` |
| 2 | `param:ChooseCard.WithTotalPower` |
| 2 | `param:DamageAll.DamageSource` |
| 2 | `param:DealDamage.Radiance` |
| 2 | `param:Effect.Abilities` |
| 2 | `param:PutCounter.Placer` |
| 2 | `param:TapAll.TapperController` |
| 2 | `prompt:after-sacrifice` |
| 2 | `repeat:TwoPiles.ValidCards` |
| 2 | `replacement:DamageDone.DBTrigger` |
| 2 | `replacement:DamageDone.body:ReplaceDamage` |
| 2 | `replacement:DamageDone.body:ReplaceSplitDamage` |
| 2 | `replacement:Moved.ChangeZone` |
| 2 | `targets:many` |
| 2 | `valid:Player` |

### Top 40: Activated abilities and triggers (A: non-SP, T:)

| Faces | Reason |
|---:|---|
| 84 | `trigger:ChaosEnsues` |
| 82 | `trigger:SetInMotion` |
| 45 | `trigger:CrankContraption` |
| 39 | `trigger:Specializes` |
| 26 | `duration:Perpetual` |
| 15 | `api:Abandon` |
| 14 | `trigger:PlaneswalkedTo` |
| 12 | `api:AssembleContraption` |
| 12 | `api:OpenAttraction` |
| 11 | `api:PutSticker` |
| 8 | `defined:DealDamage.TriggeredDefender.Opponent & Valid Planeswalker.TriggeredDefender` |
| 8 | `valid:Player` |
| 7 | `replacement:DamageDone.body:ReplaceEffect` |
| 7 | `replacement:Moved.ChangeZone` |
| 6 | `api:Heist` |
| 6 | `grants:staticAbilities` |
| 6 | `param:ChangeZone.AttachedTo` |
| 6 | `param:DealDamage.DamageSource` |
| 6 | `param:Effect.ValidTgts` |
| 5 | `param:CopyPermanent.RememberTokens` |
| 5 | `param:DamageAll.DamageSource` |
| 5 | `param:Mana.SubAbility` |
| 5 | `replacement:DamageDone` |
| 5 | `trigger-zone:Destination.Ante` |
| 4 | `amount:after-dig` |
| 4 | `count:Devoured` |
| 4 | `expr:DealDamage.NumDmg` |
| 4 | `param:ChangeZone.DefinedPlayer` |
| 4 | `param:Draft.RememberDrafted` |
| 4 | `param:RepeatEach.RepeatCards:memory` |
| 4 | `repeat:until.spliced-pass` |
| 4 | `trigger-cost:Forage` |
| 4 | `trigger-param:AbilityCast.ValidSA` |
| 4 | `trigger-param:ChangesZone.CheckOnTriggeredCard` |
| 4 | `trigger-param:ChangesZone.OptionalDecider` |
| 4 | `trigger-param:SpellCast.ValidSA` |
| 4 | `trigger:NewGame` |
| 4 | `trigger:StickerPlaced` |
| 4 | `trigger:remembered` |
| 3 | `amount:UrzaAmount` |

### Top 40: Statics and replacements (whole face vetoed)

| Faces | Reason |
|---:|---|
| 15 | `replacement:Moved.ChangeZone` |
| 7 | `static:AlternativeCost:other-spells` |
| 6 | `static:AlternativeCost` |
| 6 | `static:ReduceCost:cond:Relative` |
| 5 | `replacement:CreateToken.ReplaceToken` |
| 5 | `replacement:DamageDone.body:ReplaceEffect` |
| 5 | `replacement:Moved.PutCounter` |
| 3 | `replacement:DamageDone.Prevent` |
| 3 | `replacement:Moved.ChoosePlayer` |
| 3 | `replacement:Moved.StoreSVar` |
| 3 | `replacement:Untap` |
| 3 | `static:ActivateAbilityAsIfHaste` |
| 3 | `static:Activations` |
| 3 | `static:CanAttackIfHaste` |
| 3 | `static:CantBeCopied` |
| 3 | `static:MayPlay:mayplay:flash-cost-only` |
| 3 | `static:MayPlay:mayplay:valid-sa` |
| 3 | `static:MustTarget` |
| 2 | `keyword:Cumulative upkeep:1` |
| 2 | `keyword:Landwalk` |
| 2 | `replacement:AddCounter.ReplaceCounter` |
| 2 | `replacement:DamageDone.body:ReplaceDamage` |
| 2 | `replacement:Destroy.Sacrifice` |
| 2 | `replacement:Draw.Discard` |
| 2 | `replacement:Draw.Effect` |
| 2 | `replacement:Draw.LosesGame` |
| 2 | `replacement:Moved.ChooseType` |
| 2 | `replacement:Moved.Discard` |
| 2 | `replacement:ProduceMana.ReplaceMana` |
| 2 | `static-param:Continuous.ManaConversion` |
| 2 | `static:AlternativeCost:param:ManaRestriction` |
| 2 | `static:CantPlayLand` |
| 2 | `static:CombatDamageNegatePower` |
| 2 | `static:CountersRemain` |
| 2 | `static:MayPlay:valid:ExiledByYou` |
| 2 | `static:PlayerMustAttack` |
| 2 | `static:ReduceCost:amount:X` |
| 2 | `static:ReduceCost:validSpell:Spell.isCastFaceDown` |
| 2 | `valid:Player` |
| 2 | `valid:You` |

### Sole blockers grouped by effect API

Spells, abilities, triggers and statics combined; grouped by the API named in the reason.

| Faces | API | Reasons |
|---:|---|---|
| 309 | `(trigger)` | `trigger:ChaosEnsues` 84, `trigger:SetInMotion` 82, `trigger:CrankContraption` 45 |
| 158 | `(replacement)` | `replacement:Moved.ChangeZone` 24, `replacement:DamageDone.body:ReplaceEffect` 15, `replacement:CreateToken.ReplaceToken` 6 |
| 118 | `(static)` | `static:AlternativeCost:other-spells` 7, `static:AlternativeCost` 6, `static:ReduceCost:cond:Relative` 6 |
| 89 | `(valid)` | `valid:Player` 12, `valid:ValidTgts.dealtDamageToYouThisTurn` 4, `valid:You` 3 |
| 54 | `ChangeZone` | `param:ChangeZone.AttachedTo` 7, `param:ChangeZone.DefinedPlayer` 6, `param:ChangeZone.StaticEffect` 5 |
| 51 | `(count)` | `count:Devoured` 4, `count:Tapped` 3, `count:ValidHand` 3 |
| 50 | `(defined)` | `defined:DealDamage.TriggeredDefender.Opponent & Valid Planeswalker.TriggeredDefender` 8, `defined:Collected` 2, `defined:CopyPermanent.` 2 |
| 43 | `(duration)` | `duration:Perpetual` 38, `duration:ThisTurnAndNextTurn` 1, `duration:UntilAnimatedFaceup` 1 |
| 40 | `(repeat)` | `repeat:until.spliced-pass` 14, `repeat:TwoPiles.ValidCards` 3, `repeat:Bookkeeping.RememberObjects` 2 |
| 36 | `(trigger-param)` | `trigger-param:AbilityCast.ValidSA` 4, `trigger-param:ChangesZone.CheckOnTriggeredCard` 4, `trigger-param:ChangesZone.OptionalDecider` 4 |
| 26 | `RepeatEach` | `param:RepeatEach.RepeatCards:memory` 10, `param:RepeatEach.NextTurnForEachPlayer` 2, `param:RepeatEach.ClearRemembered` 1 |
| 25 | `(trigger-cost)` | `trigger-cost:Forage` 4, `trigger-cost:CollectEvidence<4>` 3, `trigger-cost:CollectEvidence<3>` 1 |
| 23 | `Effect` | `param:Effect.ValidTgts` 7, `param:Effect.EffectOwner` 4, `param:Effect.Abilities` 3 |
| 22 | `(prompt)` | `prompt:after-changezone` 8, `prompt:after-discard` 3, `prompt:after-sacrifice` 3 |
| 20 | `(expr)` | `expr:DealDamage.NumDmg` 4, `expr:AddTurn.NumTurns` 2, `expr:CopyPermanent.WithCountersAmount` 2 |
| 19 | `AssembleContraption` | `api:AssembleContraption` 19 |
| 18 | `(keyword)` | `keyword:Cumulative upkeep:1` 2, `keyword:Landwalk` 2, `keyword:Protection:Player.Opponent:each of your opponents` 2 |
| 18 | `(trigger-valid)` | `trigger-valid:ValidSource.IsGoaded` 2, `trigger-valid:Card.Creature+!sharesCreatureTypeWith Valid Creature.YouCtrl+!sharesCreatureTypeWith ValidGraveyard Creature.YouOwn` 1, `trigger-valid:Card.Creature+!sharesCreatureTypeWith ValidLibrary Creature.YouOwn` 1 |
| 17 | `DealDamage` | `param:DealDamage.DamageSource` 11, `param:DealDamage.Radiance` 3, `param:DealDamage.NoRedirection` 1 |
| 15 | `(condition)` | `condition:after-changezone` 4, `condition:after-destroy` 3, `condition:Remembered` 2 |
| 15 | `Abandon` | `api:Abandon` 15 |
| 14 | `(zone)` | `zone:ChangeZone.Origin.Library` 2, `zone:ChangeZone.Destination.Ante` 1, `zone:ChangeZone.Origin.(none)` 1 |
| 14 | `OpenAttraction` | `api:OpenAttraction` 14 |
| 13 | `(amount)` | `amount:after-dig` 5, `amount:UrzaAmount` 3, `amount:PreventDamage.target` 1 |
| 13 | `(grants)` | `grants:staticAbilities` 6, `grants:Replacements` 4, `grants:staticAbilities.CantSacrifice` 2 |
| 13 | `CopyPermanent` | `param:CopyPermanent.RememberTokens` 5, `param:CopyPermanent.AddStaticAbilities` 2, `param:CopyPermanent.AtEOTCondition` 1 |
| 12 | `PutCounter` | `param:PutCounter.CounterNumPerDefined` 3, `param:PutCounter.Placer` 2, `param:PutCounter.RemovePhase` 2 |
| 12 | `PutSticker` | `api:PutSticker` 12 |
| 11 | `(static-param)` | `static-param:Continuous.ManaConversion` 2, `static-param:Continuous.AddAbility` 1, `static-param:Continuous.AddAbility.Pump` 1 |
| 11 | `(unless)` | `unless:cost:DefinedCost_ChosenCard` 1, `unless:cost:DefinedCost_Remembered_Minus2` 1, `unless:cost:DefinedSACost_TriggeredSpellAbility` 1 |
| 11 | `Mana` | `param:Mana.SubAbility` 5, `param:Mana.ActivationZone` 3, `param:Mana.Activator` 1 |
| 10 | `Pump` | `param:Pump.Radiance` 3, `param:Pump.PumpZone` 2, `param:Pump.SharedKeywordsZone` 2 |
| 9 | `(targets)` | `targets:ChangeZoneAll` 4, `targets:many` 2, `targets:MoveCounter` 1 |
| 8 | `(branch)` | `branch:after-changezone` 2, `branch:after-dig` 1, `branch:after-diguntil` 1 |
| 8 | `Dig` | `param:Dig.WithTotalCMC` 3, `param:Dig.Attacking` 1, `param:Dig.ForEachColorPair` 1 |
| 8 | `Heist` | `api:Heist` 8 |
| 8 | `Play` | `param:Play.WithTotalCMC` 3, `param:Play.ValidSA` 2, `param:Play.RememberObjects` 1 |
| 8 | `TwoPiles` | `param:TwoPiles.DefinedCards` 5, `param:TwoPiles.ValidTgts` 2, `param:TwoPiles.DefinedPiles` 1 |
| 7 | `(trigger-mana)` | `trigger-mana:unread` 3, `trigger-mana:effect` 2, `trigger-mana:param:ManaReflected.SubAbility` 2 |
| 7 | `DamageAll` | `param:DamageAll.DamageSource` 7 |

## Keyword lines (`K:`)

18751 `K:` lines on 14633 faces; 7626 have a spec parser, 7371 of those parse completely. Informational: these never veto a face or count toward the automated totals.

| Lines | Parsed | Keyword | Parser reasons |
|---:|---:|---|---|
| 1269 | 1269 | `Enchant` |  |
| 656 | 655 | `Equip` | `keyword:Equip.selector` 1 |
| 603 | 590 | `etbCounter` | `keyword:etbCounter.count` 12, `keyword:etbCounter.type` 1 |
| 430 | 250 | `ETBReplacement` | `keyword:ETBReplacement.variant` 33, `keyword:ETBReplacement.etbchoose:player-param` 11, `keyword:ETBReplacement.counter` 9, `keyword:ETBReplacement.etbcopy:param:AddTriggers` 8 |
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
| 52 | 52 | `Echo` |  |
| 52 | 52 | `Partner with` |  |
| 47 | 47 | `Disguise` |  |
| 46 | 46 | `Start your engines` |  |
| 46 | 0 | `You may choose not to untap CARDNAME during your untap step.` | `keyword:You may choose not to untap CARDNAME during your untap step..manual` 46 |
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
| 33 | 33 | `Plot` |  |
| 32 | 32 | `Saddle` |  |
| 31 | 31 | `Megamorph` |  |
| 30 | 30 | `Ascend` |  |
| 30 | 30 | `Flanking` |  |
| 30 | 25 | `Splice` | `keyword:Splice.splice:cost:ExileFromGrave` 1, `keyword:Splice.splice:cost:GainLife` 1, `keyword:Splice.splice:cost:Return` 1, `keyword:Splice.splice:cost:Sac` 1 |
| 28 | 15 | `Backup` | `keyword:Backup.grant` 11, `keyword:Backup.grants:staticAbilities.CombatDamageToughness` 1, `keyword:Backup.trigger:remembered` 1 |
| 28 | 20 | `Overload` | `keyword:Overload.api:Animate` 4, `keyword:Overload.api:CopyPermanent` 1, `keyword:Overload.api:Counter` 1, `keyword:Overload.api:Discard` 1 |
| 27 | 27 | `Aftermath` |  |
| 27 | 27 | `Sneak` |  |
| 27 | 27 | `Soulshift` |  |
| 26 | 26 | `Firebending` |  |
| 26 | 26 | `Level up` |  |
| 25 | 25 | `Exploit` |  |
| 25 | 25 | `Soulbond` |  |
| 24 | 22 | `Craft` | `keyword:Craft.material:none` 1, `keyword:Craft.selector:Permanent.Other+withSharedCardType` 1 |
| 24 | 23 | `Devour` | `keyword:Devour.count` 1 |
| 24 | 24 | `Modular` |  |
| 24 | 24 | `Myriad` |  |
| 24 | 24 | `Persist` |  |
| 23 | 23 | `Bloodthirst` |  |
| 23 | 23 | `Evolve` |  |
| 22 | 22 | `Bargain` |  |
| 22 | 22 | `Split second` |  |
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
| 17 | 17 | `Teamwork` |  |
| 16 | 0 | `Assist` | `keyword:Assist.payment` 16 |
| 16 | 16 | `CARDNAME must be blocked if able.` |  |
| 16 | 16 | `Fabricate` |  |
| 16 | 16 | `Hideaway` |  |
| 16 | 15 | `Mayhem` | `keyword:Mayhem.field:cost` 1 |
| 15 | 15 | `Awaken` |  |
| 15 | 15 | `Enlist` |  |
| 15 | 15 | `For Mirrodin` |  |
| 15 | 15 | `Mobilize` |  |
| 15 | 15 | `Rampage` |  |
| 15 | 15 | `Sunburst` |  |
| 15 | 15 | `Umbra armor` |  |
| 14 | 14 | `Annihilator` |  |
| 14 | 14 | `Battle cry` |  |
| 14 | 14 | `Dredge` |  |
| 14 | 14 | `Transmute` |  |
| 14 | 14 | `Unleash` |  |
| 13 | 13 | `Graft` |  |
| 13 | 13 | `Jump-start` |  |
| 13 | 13 | `Melee` |  |
| 13 | 13 | `Riot` |  |
| 12 | 12 | `Champion` |  |
| 12 | 12 | `Harmonize` |  |
| 12 | 12 | `Outlast` |  |
| 12 | 12 | `Ravenous` |  |
| 12 | 12 | `Training` |  |
| 11 | 11 | `Afterlife` |  |
| 11 | 11 | `All creatures able to block CARDNAME do so.` |  |
| 11 | 11 | `Reinforce` |  |
| 11 | 11 | `Surge` |  |
| 11 | 11 | `Tribute` |  |
| 10 | 10 | `Afflict` |  |
| 10 | 0 | `Companion` | `keyword:Companion.specialaction` 10 |
| 10 | 10 | `Increment` |  |
| 10 | 10 | `Prowl` |  |
| 9 | 9 | `Amplify` |  |
| 9 | 9 | `Dethrone` |  |
| 9 | 9 | `Ingest` |  |
| 8 | 8 | `Provoke` |  |
| 7 | 6 | `Recover` | `keyword:Recover.cost` 1 |
| 7 | 7 | `Tiered` |  |
| 6 | 6 | `CARDNAME can't attack alone.` |  |
| 6 | 6 | `CARDNAME can't attack or block alone.` |  |
| 5 | 5 | `Prevent all damage that would be dealt to CARDNAME.` |  |
| 5 | 5 | `Undaunted` |  |
| 3 | 3 | `Gravestorm` |  |
| 3 | 3 | `Prevent all combat damage that would be dealt to CARDNAME.` |  |
| 2 | 2 | `CARDNAME can't attack or block.` |  |
| 2 | 2 | `Fortify` |  |
| 2 | 2 | `MustBeBlockedByAll` |  |
| 1 | 1 | `CARDNAME can only attack alone.` |  |
| 1 | 1 | `CARDNAME can't attack unless a black or green creature also attacks.` |  |
| 1 | 1 | `CARDNAME can't attack unless a creature with greater power also attacks.` |  |
| 1 | 1 | `CARDNAME can't attack unless at least two other creatures attack.` |  |
| 1 | 1 | `CARDNAME can't block alone.` |  |
| 1 | 1 | `CARDNAME can't block unless a creature with greater power also blocks.` |  |
| 1 | 1 | `CARDNAME can't block unless at least two other creatures block.` |  |
| 1 | 1 | `Decayed` |  |
| 1 | 1 | `Prevent all combat damage that would be dealt to and dealt by CARDNAME.` |  |
| 1 | 1 | `Transfigure` |  |

11033 further `K:` lines (110 keyword names) have no spec parser yet.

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
| 48 | `StickerSheet` |
| 45 | `Infect` |
| 44 | `AlternateAdditionalCost` |
| 43 | `Bestow` |
| 40 | `Fear` |
| 39 | `Shadow` |
| 37 | `Shroud` |
| 37 | `Warp` |

