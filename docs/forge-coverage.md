Generated 2026-12-25 from commander-rules 9e268f7b3 (FORGE_COVERAGE_SHA) against the Forge cardsfolder. Regenerate with FORGE_CARDSFOLDER, FORGE_COVERAGE_SHA and FORGE_COVERAGE_OUT=docs/forge-coverage.md set, running forge_coverage_test.

## Totals

- Fully automated (no blocking reason; includes faces with nothing to do): 33592 (94.7%)
- Partly automated (something automated, something blocked): 546 (1.5%)
- Manual (nothing automated, something blocked): 1333 (3.8%)
- Files: 34482, faces: 35471
- Faces with anything automated: 32018 (90.3%)
- Faces with no abilities, statics or replacements: 2117 (6.0%)
- Faces with abilities, all automated: 31475 (88.7%)
- Faces vetoed by a static or replacement: 279 (0.8%)
- Abilities supported: 36295 / 38233 (94.9%)
- Spell abilities (SP$) supported: 7397 / 7774 (95.2%)

## Top 25 refusal reasons by card face

Every blocking reason counted once per face, whether or not it is the only one. These drive the next slices.

| Faces | Reason |
|---:|---|
| 158 | `trigger:ChaosEnsues` |
| 113 | `duration:Perpetual` |
| 84 | `trigger:SetInMotion` |
| 58 | `trigger:PlaneswalkedTo` |
| 56 | `makecard:name` |
| 45 | `trigger:CrankContraption` |
| 42 | `trigger:Specializes` |
| 39 | `trigger:remembered` |
| 34 | `api:PutSticker` |
| 31 | `replacement:Moved.ChangeZone` |
| 29 | `param:MakeCard.DefinedName` |
| 24 | `param:ChangeZone.DefinedPlayer` |
| 24 | `unless:cost:ChosenNumber` |
| 21 | `api:OpenAttraction` |
| 21 | `zone:ChangeZone.Origin.Exile` |
| 20 | `api:Intensify` |
| 20 | `replacement:DamageDone.body:ReplaceEffect` |
| 19 | `api:AssembleContraption` |
| 19 | `param:MakeCard.Spellbook` |
| 19 | `repeat:until.spliced-pass` |
| 19 | `zone:ChangeZone.Origin.Graveyard` |
| 18 | `api:Abandon` |
| 17 | `makecard:not-conjure` |
| 17 | `valid:Player` |
| 15 | `count:Intensity` |

## Sole blockers

1139 faces have exactly one blocking reason (fixing it automates the face); 740 have two or more. A reason is counted once per face. Counts only, no card names.

### Top 40: Spells (SP$ abilities)

| Faces | Reason |
|---:|---|
| 13 | `unless:cost:ChosenNumber` |
| 12 | `duration:Perpetual` |
| 9 | `repeat:until.spliced-pass` |
| 7 | `api:AssembleContraption` |
| 6 | `param:RepeatEach.RepeatCards:memory` |
| 6 | `trigger:remembered` |
| 5 | `param:TwoPiles.DefinedCards` |
| 5 | `replacement:DamageDone.body:ReplaceEffect` |
| 3 | `param:Charm.Chooser` |
| 3 | `param:RollDice.Modifier` |
| 2 | `api:Heist` |
| 2 | `api:OpenAttraction` |
| 2 | `branch:after-changezone` |
| 2 | `condition:after-changezone` |
| 2 | `defined:Clone.Targeted-moved` |
| 2 | `defined:Collected` |
| 2 | `dig:destination` |
| 2 | `param:AlterAttribute.Activate` |
| 2 | `param:ChangeZone.AnnounceType` |
| 2 | `param:ChangeZone.DefinedPlayer` |
| 2 | `param:ChangeZone.WithTotalCMC` |
| 2 | `param:DealDamage.DamageSource` |
| 2 | `param:Effect.Abilities` |
| 2 | `prompt:after-changezone` |
| 2 | `replacement:DamageDone.DBTrigger` |
| 2 | `replacement:DamageDone.body:ReplaceDamage` |
| 2 | `replacement:DamageDone.body:ReplaceSplitDamage` |
| 2 | `replacement:Moved.ChangeZone` |
| 1 | `amount:after-charm` |
| 1 | `amount:after-repeat` |
| 1 | `amount:after-twopiles` |
| 1 | `api:ExchangeControlVariant` |
| 1 | `api:FlipOntoBattlefield` |
| 1 | `api:MultiplePiles` |
| 1 | `api:Planeswalk` |
| 1 | `api:PutSticker` |
| 1 | `api:RemoveFromGame` |
| 1 | `api:Subgame` |
| 1 | `branch:after-draw` |
| 1 | `condition:after-dealdamage` |

### Top 40: Activated abilities and triggers (A: non-SP, T:)

| Faces | Reason |
|---:|---|
| 85 | `trigger:ChaosEnsues` |
| 82 | `trigger:SetInMotion` |
| 45 | `trigger:CrankContraption` |
| 39 | `trigger:Specializes` |
| 27 | `duration:Perpetual` |
| 15 | `api:Abandon` |
| 14 | `trigger:PlaneswalkedTo` |
| 12 | `api:AssembleContraption` |
| 12 | `api:OpenAttraction` |
| 11 | `api:PutSticker` |
| 10 | `unless:cost:ChosenNumber` |
| 8 | `defined:DealDamage.TriggeredDefender.Opponent & Valid Planeswalker.TriggeredDefender` |
| 7 | `param:ChangeZone.AttachedTo` |
| 7 | `replacement:DamageDone.body:ReplaceEffect` |
| 7 | `replacement:Moved.ChangeZone` |
| 6 | `api:Heist` |
| 6 | `grants:staticAbilities` |
| 5 | `condition:after-putcounter` |
| 5 | `param:ChangeZone.DefinedPlayer` |
| 5 | `param:CopyPermanent.RememberTokens` |
| 5 | `param:Mana.SubAbility` |
| 5 | `trigger-zone:Destination.Ante` |
| 5 | `trigger:remembered` |
| 4 | `param:AnimateAll.Zone` |
| 4 | `param:ChangeZone.StaticEffect` |
| 4 | `param:DealDamage.DamageSource` |
| 4 | `repeat:until.spliced-pass` |
| 4 | `trigger-cost:Forage` |
| 4 | `trigger-param:ChangesZone.OptionalDecider` |
| 4 | `trigger:NewGame` |
| 4 | `trigger:StickerPlaced` |
| 4 | `value:Clone.ChoiceZone` |
| 3 | `mode:Unspecialize` |
| 3 | `param:AddOrRemoveCounter.RemoveConditionSVar` |
| 3 | `param:Assimilate.Defined` |
| 3 | `param:Branch.BranchConditionSVar` |
| 3 | `param:ReduceCost` |
| 3 | `param:RepeatEach.RepeatCards:memory` |
| 3 | `prompt:after-discard` |
| 3 | `repeat:RepeatEach.types` |

### Top 40: Statics and replacements (whole face vetoed)

| Faces | Reason |
|---:|---|
| 15 | `replacement:Moved.ChangeZone` |
| 7 | `static:AlternativeCost` |
| 6 | `static:ReduceCost:cond:Relative` |
| 5 | `replacement:DamageDone.body:ReplaceEffect` |
| 5 | `replacement:Moved.PutCounter` |
| 3 | `replacement:CreateToken.ReplaceToken` |
| 3 | `replacement:Moved.ChoosePlayer` |
| 3 | `replacement:Untap` |
| 3 | `static:Activations` |
| 2 | `keyword:Landwalk` |
| 2 | `replacement:AddCounter.ReplaceCounter` |
| 2 | `replacement:DamageDone.Prevent` |
| 2 | `replacement:DamageDone.body:ReplaceDamage` |
| 2 | `replacement:Destroy.Sacrifice` |
| 2 | `replacement:Draw.Discard` |
| 2 | `replacement:Draw.Effect` |
| 2 | `replacement:Draw.LosesGame` |
| 2 | `replacement:Draw.PeekAndReveal` |
| 2 | `replacement:Moved.ChooseType` |
| 2 | `replacement:Moved.Discard` |
| 2 | `static-param:Continuous.AddAbility` |
| 2 | `static:Continuous,CantAttack,CantBlock,CantBeActivated:param:Continuous.IgnoreEffectCost` |
| 2 | `static:ReduceCost:validSpell:Spell.isCastFaceDown` |
| 1 | `cda:param.ExcludeZone` |
| 1 | `count:CardNumAttacksThisGame` |
| 1 | `keyword:ETBReplacement.roll` |
| 1 | `keyword:Protection from NotCommanderColorID` |
| 1 | `keyword:Protection:Creature.NotedType` |
| 1 | `keyword:Read ahead` |
| 1 | `param:Continuous.GainsAbilitiesOfDefined` |
| 1 | `replacement:AssembleContraption.AssembleContraption` |
| 1 | `replacement:Attached.ChooseColor` |
| 1 | `replacement:BeginPhase.GainLife` |
| 1 | `replacement:BeginTurn.Untap` |
| 1 | `replacement:Cascade.ChangeZone` |
| 1 | `replacement:Counter.ChangeZone` |
| 1 | `replacement:DamageDone.Counters` |
| 1 | `replacement:DamageDone.Sac` |
| 1 | `replacement:DamageDone.body:ChoosePlayer` |
| 1 | `replacement:DamageDone.body:RollDice` |

### Sole blockers grouped by effect API

Spells, abilities, triggers and statics combined; grouped by the API named in the reason.

| Faces | API | Reasons |
|---:|---|---|
| 308 | `(trigger)` | `trigger:ChaosEnsues` 85, `trigger:SetInMotion` 82, `trigger:CrankContraption` 45 |
| 139 | `(replacement)` | `replacement:Moved.ChangeZone` 24, `replacement:DamageDone.body:ReplaceEffect` 17, `replacement:DamageDone.body:ReplaceDamage` 6 |
| 56 | `(static)` | `static:AlternativeCost` 7, `static:ReduceCost:cond:Relative` 6, `static:Activations` 3 |
| 46 | `(valid)` | `valid:Player` 5, `valid:EACH Creature & Land` 2, `valid:TriggeredCrew` 2 |
| 43 | `(duration)` | `duration:Perpetual` 39, `duration:ThisTurnAndNextTurn` 1, `duration:UntilAnimatedFaceup` 1 |
| 36 | `ChangeZone` | `param:ChangeZone.AttachedTo` 8, `param:ChangeZone.DefinedPlayer` 7, `param:ChangeZone.StaticEffect` 5 |
| 34 | `(defined)` | `defined:DealDamage.TriggeredDefender.Opponent & Valid Planeswalker.TriggeredDefender` 8, `defined:Clone.Targeted-moved` 2, `defined:Collected` 2 |
| 29 | `(repeat)` | `repeat:until.spliced-pass` 13, `repeat:RepeatEach.types` 3, `repeat:Bookkeeping.RememberObjects` 2 |
| 29 | `(unless)` | `unless:cost:ChosenNumber` 23, `unless:cost:DefinedCost_ChosenCard` 1, `unless:cost:DefinedCost_Remembered_Minus2` 1 |
| 25 | `(count)` | `count:ValidHand` 3, `count:CastSA` 2, `count:PlayerCountPropertyYou` 2 |
| 25 | `(trigger-param)` | `trigger-param:ChangesZone.OptionalDecider` 4, `trigger-param:AbilityCast.ValidSA` 3, `trigger-param:SpellCast.ValidSA` 2 |
| 19 | `AssembleContraption` | `api:AssembleContraption` 19 |
| 17 | `RepeatEach` | `param:RepeatEach.RepeatCards:memory` 9, `param:RepeatEach.RepeatPlayers:.Chosen,You` 1, `param:RepeatEach.RepeatPlayers:NonOpponent` 1 |
| 16 | `(zone)` | `zone:ChangeZone.Origin.Exile` 2, `zone:ChangeZone.Origin.Library` 2, `zone:Hand` 2 |
| 15 | `Abandon` | `api:Abandon` 15 |
| 14 | `(condition)` | `condition:after-putcounter` 5, `condition:after-changezone` 3, `condition:after-dealdamage` 2 |
| 14 | `OpenAttraction` | `api:OpenAttraction` 14 |
| 12 | `(prompt)` | `prompt:after-changezone` 3, `prompt:after-discard` 3, `prompt:after-sacrifice` 2 |
| 12 | `PutSticker` | `api:PutSticker` 12 |
| 9 | `(expr)` | `expr:CopyPermanent.WithCountersAmount` 2, `expr:Animate.Cost` 1, `expr:ChangeZone.ChangeNum` 1 |
| 9 | `(keyword)` | `keyword:Landwalk` 2, `keyword:Bloodthirst:3` 1, `keyword:ETBReplacement.roll` 1 |
| 9 | `(trigger-cost)` | `trigger-cost:Forage` 4, `trigger-cost:CollectEvidence<X>` 1, `trigger-cost:Exile<X/Creature.IsRemembered/Tetravite>` 1 |
| 8 | `(grants)` | `grants:staticAbilities` 6, `grants:Replacements` 2 |
| 8 | `(trigger-valid)` | `trigger-valid:Card.Creature+!sharesCreatureTypeWith Valid Creature.YouCtrl+!sharesCreatureTypeWith ValidGraveyard Creature.YouOwn` 1, `trigger-valid:Card.Creature+!sharesCreatureTypeWith ValidLibrary Creature.YouOwn` 1, `trigger-valid:ValidSource.Ability.Backup` 1 |
| 8 | `CopyPermanent` | `param:CopyPermanent.RememberTokens` 5, `param:CopyPermanent.AttachedTo` 1, `param:CopyPermanent.Controller` 1 |
| 8 | `Heist` | `api:Heist` 8 |
| 7 | `(static-param)` | `static-param:Continuous.AddAbility` 2, `static-param:Continuous.AddAbility.ControlPlayer` 1, `static-param:Continuous.AddAbility.Untap` 1 |
| 7 | `DealDamage` | `param:DealDamage.DamageSource` 6, `param:DealDamage.NoRedirection` 1 |
| 7 | `Effect` | `param:Effect.Abilities` 3, `param:Effect.EffectOwner` 1, `param:Effect.RememberObjects.ChosenCardController` 1 |
| 7 | `Mana` | `param:Mana.SubAbility` 5, `param:Mana.Activator` 1, `param:Mana.TriggersWhenSpent` 1 |
| 6 | `(branch)` | `branch:after-changezone` 2, `branch:after-diguntil` 1, `branch:after-draw` 1 |
| 6 | `(trigger-zone)` | `trigger-zone:Destination.Ante` 5, `trigger-zone:Origin.Ante` 1 |
| 6 | `PutCounter` | `param:PutCounter.RemovePhase` 2, `param:PutCounter.AltChoiceForEach` 1, `param:PutCounter.CounterTypePerDefined` 1 |
| 5 | `(mana-cost)` | `mana-cost:Forage` 1, `mana-cost:Mill` 1, `mana-cost:RemoveAnyCounter<X1+/P1P1/Artifact>` 1 |
| 5 | `(value)` | `value:Clone.ChoiceZone` 4, `value:CopyPermanent.AddStaticAbilities` 1 |
| 5 | `AnimateAll` | `param:AnimateAll.Zone` 5 |
| 5 | `Counter` | `param:Counter.DestroyPermanent` 2, `param:Counter.ConditionPresent` 1, `param:Counter.DestinationChoice` 1 |
| 5 | `TwoPiles` | `param:TwoPiles.DefinedCards` 5 |
| 4 | `(amount)` | `amount:after-charm` 1, `amount:after-dig` 1, `amount:after-repeat` 1 |
| 4 | `(targets)` | `targets:MoveCounter` 1, `targets:TapAll` 1, `targets:many` 1 |

## Keyword lines (`K:`)

18760 `K:` lines on 14635 faces; 8128 have a spec parser, 7848 of those parse completely. Informational: these never veto a face or count toward the automated totals.

| Lines | Parsed | Keyword | Parser reasons |
|---:|---:|---|---|
| 1269 | 1269 | `Enchant` |  |
| 656 | 655 | `Equip` | `keyword:Equip.selector` 1 |
| 609 | 597 | `etbCounter` | `keyword:etbCounter.count` 11, `keyword:etbCounter.type` 1 |
| 430 | 254 | `ETBReplacement` | `keyword:ETBReplacement.variant` 33, `keyword:ETBReplacement.etbchoose:subability` 14, `keyword:ETBReplacement.etbchoose:player-param` 11, `keyword:ETBReplacement.counter` 9 |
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
| 44 | 40 | `AlternateAdditionalCost` | `keyword:AlternateAdditionalCost.cost:Blight` 2, `keyword:AlternateAdditionalCost.cost:unknown` 1, `keyword:AlternateAdditionalCost.field:cost` 1 |
| 44 | 44 | `Toxic` |  |
| 43 | 42 | `Bestow` | `keyword:Bestow.cost:CollectEvidence` 1 |
| 42 | 42 | `Cascade` |  |
| 40 | 40 | `Buyback` |  |
| 37 | 37 | `Bushido` |  |
| 37 | 37 | `Storm` |  |
| 37 | 37 | `Warp` |  |
| 36 | 36 | `Evoke` |  |
| 35 | 35 | `Exalted` |  |
| 35 | 35 | `Rebound` |  |
| 34 | 34 | `Mutate` |  |
| 33 | 32 | `Escape` | `keyword:Escape.escape:exileAmount` 1 |
| 33 | 33 | `Plot` |  |
| 32 | 32 | `Disturb` |  |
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
| 26 | 26 | `Encore` |  |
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
| 22 | 22 | `Dash` |  |
| 22 | 22 | `Split second` |  |
| 22 | 22 | `Undying` |  |
| 21 | 21 | `Offspring` |  |
| 21 | 21 | `Prototype` |  |
| 21 | 20 | `Reconfigure` | `keyword:Reconfigure.cost` 1 |
| 21 | 18 | `Replicate` | `keyword:Replicate.replicate:cost:tapXType` 2, `keyword:Replicate.replicate:cost:PayEnergy` 1 |
| 21 | 21 | `Spree` |  |
| 21 | 21 | `Vanishing` |  |
| 19 | 19 | `Blitz` |  |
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
| 16 | 14 | `Squad` | `keyword:Squad.squad:cost:Discard` 1, `keyword:Squad.squad:cost:ExileFromGrave` 1 |
| 15 | 15 | `Awaken` |  |
| 15 | 15 | `Embalm` |  |
| 15 | 15 | `Emerge` |  |
| 15 | 15 | `Enlist` |  |
| 15 | 15 | `For Mirrodin` |  |
| 15 | 15 | `Mobilize` |  |
| 15 | 15 | `More Than Meets the Eye` |  |
| 15 | 15 | `Rampage` |  |
| 15 | 15 | `Sunburst` |  |
| 15 | 15 | `Umbra armor` |  |
| 14 | 14 | `Annihilator` |  |
| 14 | 14 | `Battle cry` |  |
| 14 | 14 | `Dredge` |  |
| 14 | 12 | `Scavenge` | `keyword:Scavenge.shape` 2 |
| 14 | 14 | `Transmute` |  |
| 14 | 14 | `Unleash` |  |
| 13 | 13 | `Graft` |  |
| 13 | 13 | `Jump-start` |  |
| 13 | 13 | `Melee` |  |
| 13 | 13 | `Riot` |  |
| 12 | 12 | `Champion` |  |
| 12 | 10 | `Eternalize` | `keyword:Eternalize.shape` 2 |
| 12 | 11 | `Freerunning` | `keyword:Freerunning.freerunning:X` 1 |
| 12 | 12 | `Harmonize` |  |
| 12 | 12 | `Outlast` |  |
| 12 | 12 | `Ravenous` |  |
| 12 | 12 | `Training` |  |
| 11 | 11 | `Afterlife` |  |
| 11 | 11 | `All creatures able to block CARDNAME do so.` |  |
| 11 | 9 | `MayFlashCost` | `keyword:MayFlashCost.mayflashcost:Behold<1/Dragon>` 1, `keyword:MayFlashCost.mayflashcost:tapXType<3/Creature.withFlying/creatures with flying>` 1 |
| 11 | 11 | `Reinforce` |  |
| 11 | 11 | `Spectacle` |  |
| 11 | 11 | `Surge` |  |
| 11 | 11 | `Tribute` |  |
| 10 | 10 | `Afflict` |  |
| 10 | 0 | `Companion` | `keyword:Companion.specialaction` 10 |
| 10 | 7 | `Haunt` | `keyword:Haunt.spell` 3 |
| 10 | 10 | `Increment` |  |
| 10 | 10 | `Prowl` |  |
| 10 | 10 | `Web-slinging` |  |
| 9 | 9 | `Amplify` |  |
| 9 | 9 | `Dethrone` |  |
| 9 | 9 | `Ingest` |  |
| 9 | 9 | `Storied` |  |
| 8 | 8 | `Provoke` |  |
| 7 | 7 | `Compleated` |  |
| 7 | 6 | `Recover` | `keyword:Recover.cost` 1 |
| 7 | 7 | `Tiered` |  |
| 6 | 6 | `CARDNAME can't attack alone.` |  |
| 6 | 6 | `CARDNAME can't attack or block alone.` |  |
| 6 | 6 | `Impending` |  |
| 5 | 5 | `Prevent all damage that would be dealt to CARDNAME.` |  |
| 5 | 5 | `Undaunted` |  |
| 3 | 3 | `Gravestorm` |  |
| 3 | 3 | `Prevent all combat damage that would be dealt to CARDNAME.` |  |
| 2 | 2 | `AnnouncedCost` |  |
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
| 1 | 1 | `RepeatedCost` |  |
| 1 | 1 | `Transfigure` |  |

10550 further `K:` lines (85 keyword names) have no spec parser yet.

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
| 40 | `Fear` |
| 39 | `Shadow` |
| 37 | `Shroud` |
| 36 | `Daybound` |
| 36 | `Nightbound` |
| 32 | `Choose a Background` |

## Keyword status

Legal notice: see [Legal in the README](../README.md#legal).

From `keywordAutomationTable()`, `stillManualNotes()` and `knownProblems()` in keyword_automation.cpp. Read: the server runs it. Partly: part of it runs. Manual: a player does it by hand. Ignored: deck building only. Cards: Forge card scripts with a `K:` line of that keyword. 200 keywords: 161 Read, 3 Partly, 26 Manual, 10 Ignored.

| Keyword | Level | Cards | Still done by hand |
|---|---|---:|---|
| `A deck can have any number of cards named CARDNAME.` | Ignored | 11 | nothing |
| `Afflict` | Read | 10 | nothing |
| `Afterlife` | Read | 11 | nothing |
| `Aftermath` | Read | 27 | nothing |
| `All creatures able to block CARDNAME do so.` | Read | 11 | nothing |
| `AlternateAdditionalCost` | Read | 44 | nothing |
| `Amplify` | Read | 9 | nothing |
| `Annihilator` | Read | 14 | nothing |
| `Assist` | Manual | 16 | let another player pay part of the cost |
| `Aura swap` | Manual | 1 | pay and attach / exchange |
| `Awaken` | Read | 15 | nothing |
| `Backup` | Read | 26 | nothing |
| `Banding` | Partly | 24 | form the band, assign and send the combat damage |
| `Bands with other` | Manual | 1 | form the band and assign the combat damage by hand |
| `Bargain` | Read | 22 | nothing |
| `Battle cry` | Read | 14 | nothing |
| `Beam me up` | Manual | 10 | cast from the graveyard with the extra cost (and exile it, except Retrace) |
| `Bestow` | Read | 43 | nothing |
| `Blitz` | Read | 19 | nothing |
| `Bloodthirst` | Read | 23 | nothing |
| `Bushido` | Read | 37 | nothing |
| `CARDNAME can be your commander.` | Ignored | 5 | nothing |
| `CARDNAME can only attack alone.` | Read | 1 | nothing |
| `CARDNAME can't attack alone.` | Read | 6 | nothing |
| `CARDNAME can't attack or block alone.` | Read | 6 | nothing |
| `CARDNAME can't attack or block.` | Read | 2 | nothing |
| `CARDNAME can't attack unless a black or green creature also attacks.` | Read | 1 | nothing |
| `CARDNAME can't attack unless a creature with greater power also attacks.` | Read | 1 | nothing |
| `CARDNAME can't attack unless at least two other creatures attack.` | Read | 1 | nothing |
| `CARDNAME can't block alone.` | Read | 1 | nothing |
| `CARDNAME can't block unless a creature with greater power also blocks.` | Read | 1 | nothing |
| `CARDNAME can't block unless at least two other creatures block.` | Read | 1 | nothing |
| `CARDNAME must be blocked by exactly one creature if able.` | Manual | 1 | enforce the restriction |
| `CARDNAME must be blocked by two or more creatures if able.` | Manual | 1 | enforce the restriction |
| `CARDNAME must be blocked if able.` | Read | 16 | nothing |
| `Casualty` | Manual | 16 | pay the extra cost and copy the spell |
| `Champion` | Read | 12 | nothing |
| `Changeling` | Read | 63 | nothing |
| `Chapter` | Read | 248 | nothing |
| `Choose a Background` | Ignored | 32 | nothing |
| `Cipher` | Manual | 15 | encode it on a creature, copy and cast it on combat damage |
| `Companion` | Partly | 10 | pay {3} and move it to hand |
| `Compleated` | Read | 7 | nothing |
| `Conspire` | Manual | 11 | pay the extra cost and copy the spell |
| `Dash` | Read | 22 | nothing |
| `Daybound` | Read | 36 | nothing |
| `Deathtouch` | Read | 352 | nothing |
| `Decayed` | Read | 1 | nothing |
| `DeckLimit` | Ignored | 5 | nothing |
| `Defender` | Read | 313 | nothing |
| `Delve` | Read | 29 | nothing |
| `Demonstrate` | Manual | 6 | make the copies / free casts |
| `Dethrone` | Read | 9 | nothing |
| `Disguise` | Read | 47 | nothing |
| `Disturb` | Read | 32 | nothing |
| `Doctor's companion` | Ignored | 27 | nothing |
| `Double Strike` | Read | 128 | nothing |
| `Double agenda` | Manual | 1 | name the card(s) secretly before the game and reveal later |
| `Double team` | Manual | 18 | conjure the duplicate on attack and remove the keyword |
| `ETBReplacement` | Read | 424 | nothing |
| `Echo` | Read | 52 | nothing |
| `Embalm` | Read | 15 | nothing |
| `Emerge` | Read | 15 | nothing |
| `Encore` | Read | 26 | nothing |
| `Enlist` | Read | 15 | nothing |
| `Entwine` | Read | 32 | nothing |
| `Epic` | Manual | 5 | exile it / keep it and recast the copy each turn |
| `Escalate` | Read | 9 | nothing |
| `Eternalize` | Read | 12 | nothing |
| `Evoke` | Read | 36 | nothing |
| `Evolve` | Read | 23 | nothing |
| `Exalted` | Read | 35 | nothing |
| `Exploit` | Read | 25 | nothing |
| `Extort` | Manual | 18 | pay {W/B} on each spell and drain |
| `Fading` | Read | 18 | nothing |
| `Fear` | Read | 40 | nothing |
| `Firebending` | Read | 26 | nothing |
| `First Strike` | Read | 387 | nothing |
| `Flanking` | Read | 30 | nothing |
| `Flash` | Read | 644 | nothing |
| `Flying` | Read | 3326 | nothing |
| `For Mirrodin` | Read | 15 | nothing |
| `Foretell` | Read | 55 | nothing |
| `Fortify` | Read | 2 | nothing |
| `Freerunning` | Read | 12 | nothing |
| `Fuse` | Manual | 17 | cast both halves together, pay both, resolve both |
| `Gift` | Read | 27 | nothing |
| `Graft` | Read | 13 | nothing |
| `Gravestorm` | Read | 3 | nothing |
| `Haste` | Read | 683 | nothing |
| `Haunt` | Read | 10 | nothing |
| `Hexproof` | Read | 94 | nothing |
| `Hidden agenda` | Manual | 14 | name the card(s) secretly before the game and reveal later |
| `Hideaway` | Read | 15 | nothing |
| `Horsemanship` | Read | 29 | nothing |
| `Impending` | Read | 6 | nothing |
| `Improvise` | Read | 24 | nothing |
| `Increment` | Read | 10 | nothing |
| `Indestructible` | Read | 114 | nothing |
| `Infect` | Read | 45 | nothing |
| `Ingest` | Read | 9 | nothing |
| `Intimidate` | Read | 23 | nothing |
| `Job select` | Read | 19 | nothing |
| `Jump-start` | Read | 13 | nothing |
| `Level up` | Read | 26 | nothing |
| `Lifelink` | Read | 388 | nothing |
| `Living Weapon` | Read | 19 | nothing |
| `Living metal` | Read | 13 | nothing |
| `Madness` | Read | 62 | nothing |
| `MayEffectFromOpeningDeck` | Manual | 4 | reveal or put it into play before turn one and apply the effect |
| `MayEffectFromOpeningHand` | Manual | 30 | reveal or put it into play before turn one and apply the effect |
| `MayFlashCost` | Read | 11 | nothing |
| `MayFlashSac` | Manual | 10 | work around the refusal; pay the extra mana or sacrifice at clean-up |
| `Melee` | Read | 13 | nothing |
| `Menace` | Read | 425 | nothing |
| `Mentor` | Read | 19 | nothing |
| `Miracle` | Read | 17 | nothing |
| `Modular` | Read | 24 | nothing |
| `More Than Meets the Eye` | Read | 15 | nothing |
| `MustBeBlockedByAll` | Read | 2 | nothing |
| `Mutate` | Read | 34 | nothing |
| `Myriad` | Read | 23 | nothing |
| `Nightbound` | Read | 36 | nothing |
| `Offering` | Manual | 6 | sacrifice the creature and work out the reduced cost |
| `Offspring` | Read | 21 | nothing |
| `Paradigm` | Manual | 5 | exile it / keep it and recast the copy each turn |
| `Partner` | Ignored | 131 | nothing |
| `Persist` | Read | 24 | nothing |
| `Phasing` | Read | 13 | nothing |
| `Plot` | Read | 33 | nothing |
| `Prevent all combat damage that would be dealt to CARDNAME.` | Read | 3 | nothing |
| `Prevent all combat damage that would be dealt to and dealt by CARDNAME.` | Read | 1 | nothing |
| `Prevent all damage that would be dealt to CARDNAME.` | Read | 5 | nothing |
| `Protection` | Read | 198 | nothing |
| `Protection from black` | Read | 0 | nothing |
| `Protection from blue` | Read | 0 | nothing |
| `Protection from each color` | Read | 0 | nothing |
| `Protection from everything` | Read | 0 | nothing |
| `Protection from green` | Read | 0 | nothing |
| `Protection from red` | Read | 0 | nothing |
| `Protection from white` | Read | 0 | nothing |
| `Prototype` | Read | 21 | nothing |
| `Provoke` | Read | 8 | nothing |
| `Prowl` | Read | 10 | nothing |
| `Rampage` | Read | 15 | nothing |
| `Ravenous` | Read | 12 | nothing |
| `Reach` | Read | 443 | nothing |
| `Read ahead` | Read | 10 | nothing |
| `Rebound` | Read | 35 | nothing |
| `Reconfigure` | Read | 21 | nothing |
| `Recover` | Read | 7 | nothing |
| `Reinforce` | Read | 11 | nothing |
| `Remove CARDNAME from your deck before playing if you're not playing for ante.` | Ignored | 9 | nothing |
| `Renown` | Read | 20 | nothing |
| `Replicate` | Read | 21 | nothing |
| `Retrace` | Read | 18 | nothing |
| `Riot` | Read | 13 | nothing |
| `Ripple` | Manual | 5 | make the copies / free casts |
| `Scavenge` | Read | 14 | nothing |
| `Shadow` | Read | 39 | nothing |
| `Shroud` | Read | 37 | nothing |
| `Skulk` | Read | 15 | nothing |
| `Sneak` | Read | 27 | nothing |
| `Soulbond` | Read | 25 | nothing |
| `Soulshift` | Read | 26 | nothing |
| `Specialize` | Manual | 19 | pay, discard and change to the chosen face |
| `Spectacle` | Read | 11 | nothing |
| `Splice` | Read | 30 | nothing |
| `Split second` | Read | 22 | nothing |
| `Spree` | Read | 21 | nothing |
| `Squad` | Read | 16 | nothing |
| `Station` | Read | 69 | nothing |
| `StickerSheet` | Manual | 48 | everything about stickers |
| `Storied` | Read | 9 | nothing |
| `Strive` | Read | 20 | nothing |
| `Sunburst` | Read | 15 | nothing |
| `Surge` | Read | 11 | nothing |
| `Suspend` | Read | 72 | nothing |
| `Teamwork` | Read | 17 | nothing |
| `Tiered` | Read | 7 | nothing |
| `Toxic` | Read | 44 | nothing |
| `Training` | Read | 12 | nothing |
| `Trample` | Read | 1044 | nothing |
| `Transfigure` | Read | 1 | nothing |
| `Transmute` | Read | 14 | nothing |
| `Tribute` | Partly | 11 | with more than one opponent, choose who decides, then put on the counters or do the unpaid effect by hand |
| `Umbra armor` | Read | 15 | nothing |
| `Undaunted` | Read | 5 | nothing |
| `Undying` | Read | 22 | nothing |
| `Unleash` | Read | 14 | nothing |
| `Vanishing` | Read | 21 | nothing |
| `Vigilance` | Read | 766 | nothing |
| `Visit` | Manual | 23 | attraction deck, roll and visit ability |
| `Warp` | Read | 37 | nothing |
| `Web-slinging` | Read | 10 | nothing |
| `Wither` | Read | 27 | nothing |
| `You may choose not to untap CARDNAME during your untap step.` | Manual | 46 | tap it again after the server has untapped it |
| `Your deck can't have basic land cards.` | Ignored | 1 | nothing |
| `Your minimum deck size is reduced by five.` | Ignored | 1 | nothing |
| `Your starting hand size is five.` | Ignored | 1 | nothing |

### Still manual

No card-specific notes.

### Known problems


