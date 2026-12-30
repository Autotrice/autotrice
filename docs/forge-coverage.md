Generated 2026-12-28 from develop b41ad99a8 (FORGE_COVERAGE_SHA) against the Forge cardsfolder. Regenerate with FORGE_CARDSFOLDER, FORGE_COVERAGE_SHA and FORGE_COVERAGE_OUT=docs/forge-coverage.md set, running forge_coverage_test.

## Totals

- Fully automated (no blocking reason; includes faces with nothing to do): 33901 (95.6%)
- Partly automated (something automated, something blocked): 463 (1.3%)
- Manual (nothing automated, something blocked): 1107 (3.1%)
- Honest keyword figure: 33901 full faces minus 77 keyword-blocked faces (80 faces flagged, 77 not already blocked) = 33824 of 35471 faces (95.4%)
- Files: 34482, faces: 35471
- Faces with anything automated: 32259 (90.9%)
- Faces with no abilities, statics or replacements: 2102 (5.9%)
- Faces with abilities, all automated: 31799 (89.6%)
- Faces vetoed by a static or replacement: 236 (0.7%)
- Abilities supported: 36714 / 38336 (95.8%)
- Spell abilities (SP$) supported: 7475 / 7774 (96.2%)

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
| 29 | `param:MakeCard.DefinedName` |
| 26 | `trigger:remembered` |
| 22 | `param:PutSticker.Choices` |
| 22 | `param:PutSticker.Defined` |
| 21 | `api:OpenAttraction` |
| 20 | `api:Intensify` |
| 19 | `api:AssembleContraption` |
| 19 | `param:MakeCard.Spellbook` |
| 18 | `api:Abandon` |
| 17 | `makecard:not-conjure` |
| 15 | `count:Intensity` |
| 12 | `param:RepeatEach.RepeatCards:memory` |
| 11 | `param:AnimateAll.Zone` |
| 11 | `param:ChangeZone.DefinedPlayer` |
| 11 | `replacement:Moved.ChangeZone` |
| 11 | `static-param:Continuous.AddTrigger` |
| 11 | `valid:Player` |
| 10 | `param:Draft.RememberDrafted` |

## Sole blockers

944 faces have exactly one blocking reason (fixing it automates the face); 626 have two or more. A reason is counted once per face. Counts only, no card names.

### Top 40: Spells (SP$ abilities)

| Faces | Reason |
|---:|---|
| 12 | `duration:Perpetual` |
| 7 | `api:AssembleContraption` |
| 6 | `param:RepeatEach.RepeatCards:memory` |
| 5 | `param:TwoPiles.DefinedCards` |
| 3 | `param:ChangeZone.DefinedPlayer` |
| 3 | `param:Charm.Chooser` |
| 3 | `param:RollDice.Modifier` |
| 3 | `trigger:remembered` |
| 3 | `unless:cost:ChosenNumber` |
| 2 | `api:Heist` |
| 2 | `api:OpenAttraction` |
| 2 | `branch:after-changezone` |
| 2 | `controlPlayer:no-client` |
| 2 | `defined:Clone.Targeted-moved` |
| 2 | `defined:Collected` |
| 2 | `dig:destination` |
| 2 | `param:ChangeZone.AnnounceType` |
| 2 | `param:ChangeZone.StaticEffect` |
| 2 | `param:Effect.Abilities` |
| 2 | `param:RepeatEach.nested` |
| 2 | `prompt:after-changezone` |
| 2 | `prompt:after-sacrifice` |
| 2 | `replacement:DamageDone.DBTrigger` |
| 2 | `replacement:DamageDone.body:ReplaceDamage` |
| 2 | `replacement:DamageDone.body:ReplaceSplitDamage` |
| 2 | `replacement:chosen-source-imprint` |
| 1 | `amount:after-charm` |
| 1 | `amount:after-repeat` |
| 1 | `amount:after-twopiles` |
| 1 | `api:ExchangeControlVariant` |
| 1 | `api:FlipOntoBattlefield` |
| 1 | `api:MultiplePiles` |
| 1 | `api:RemoveFromGame` |
| 1 | `api:Subgame` |
| 1 | `branch:after-draw` |
| 1 | `condition:after-changezone` |
| 1 | `count:DraftNotesHighest` |
| 1 | `count:PlayerCountPropertyYou` |
| 1 | `count:TargetedObjects` |
| 1 | `count:ValidHand` |

### Top 40: Activated abilities and triggers (A: non-SP, T:)

| Faces | Reason |
|---:|---|
| 82 | `trigger:ChaosEnsues` |
| 82 | `trigger:SetInMotion` |
| 45 | `trigger:CrankContraption` |
| 39 | `trigger:Specializes` |
| 28 | `duration:Perpetual` |
| 15 | `api:Abandon` |
| 14 | `trigger:PlaneswalkedTo` |
| 12 | `api:AssembleContraption` |
| 12 | `api:OpenAttraction` |
| 6 | `api:Heist` |
| 6 | `trigger:StickerPlaced` |
| 6 | `unless:cost:ChosenNumber` |
| 4 | `condition:after-putcounter` |
| 4 | `controlPlayer:no-client` |
| 4 | `param:AnimateAll.Zone` |
| 4 | `param:ChangeZone.AttachedTo` |
| 4 | `param:Mana.TriggersWhenSpent` |
| 4 | `trigger-param:ChangesZone.OptionalDecider` |
| 4 | `trigger:NewGame` |
| 4 | `value:Clone.ChoiceZone` |
| 3 | `mode:Unspecialize` |
| 3 | `param:AddOrRemoveCounter.RemoveConditionSVar` |
| 3 | `param:Assimilate.Defined` |
| 3 | `param:ChangeZone.StaticEffect` |
| 3 | `param:CopyPermanent.RememberTokens` |
| 3 | `param:DealDamage.DamageSource` |
| 3 | `param:ReduceCost` |
| 3 | `trigger-param:AbilityCast.ValidSA` |
| 3 | `trigger:ConjureAll` |
| 3 | `trigger:Enlisted` |
| 3 | `trigger:SeekAll` |
| 2 | `count:CardStickers` |
| 2 | `count:CastSA` |
| 2 | `count:ValidHand` |
| 2 | `count:YouFaceDilemmaThisTurn` |
| 2 | `expr:CopyPermanent.WithCountersAmount` |
| 2 | `expr:GainLife.LifeAmount` |
| 2 | `param:ChangeZone.Announce` |
| 2 | `param:DamageAll.DamageSource` |
| 2 | `param:Mana.SubAbility` |

### Top 40: Statics and replacements (whole face vetoed)

| Faces | Reason |
|---:|---|
| 7 | `replacement:Moved.ChangeZone` |
| 6 | `static:ReduceCost:cond:Relative` |
| 5 | `static:AlternativeCost` |
| 5 | `zone-keyword:Replicate` |
| 4 | `zone-keyword:Demonstrate` |
| 3 | `replacement:DamageDone.body:ReplaceEffect` |
| 3 | `replacement:Untap` |
| 3 | `zone-keyword:Casualty` |
| 3 | `zone-keyword:Conspire` |
| 3 | `zone-keyword:Encore` |
| 2 | `replacement:AddCounter.ReplaceCounter` |
| 2 | `replacement:DamageDone.body:ReplaceDamage` |
| 2 | `replacement:Draw.DiscardOne` |
| 2 | `replacement:Draw.Effect` |
| 2 | `replacement:Draw.PeekAndReveal` |
| 2 | `static-param:Continuous.AddAbility` |
| 2 | `static:Continuous,CantAttack,CantBlock,CantBeActivated:param:Continuous.IgnoreEffectCost` |
| 2 | `zone-keyword:Ninjutsu` |
| 2 | `zone-keyword:Scavenge` |
| 2 | `zone-keyword:Split second` |
| 1 | `count:CardNumAttacksThisGame` |
| 1 | `count:CardStickers` |
| 1 | `keyword:Protection:Creature.NotedType` |
| 1 | `param:Continuous.GainsAbilitiesOfDefined` |
| 1 | `replacement:AssembleContraption.AssembleContraption` |
| 1 | `replacement:BeginTurn.Untap` |
| 1 | `replacement:Counter.ChangeZone` |
| 1 | `replacement:DamageDone.Counters` |
| 1 | `replacement:DamageDone.Prevent` |
| 1 | `replacement:DamageDone.body:RollDice` |
| 1 | `replacement:Destroy.RemoveCounter` |
| 1 | `replacement:Draw.Play` |
| 1 | `replacement:Draw.RepParallelThoughts` |
| 1 | `replacement:Draw.Reveal` |
| 1 | `replacement:Explore.Scry` |
| 1 | `replacement:LifeReduced.SetState` |
| 1 | `replacement:Moved.AlterAttribute` |
| 1 | `replacement:Moved.Animate` |
| 1 | `replacement:Moved.ChooseCard` |
| 1 | `replacement:Moved.Clone` |

### Sole blockers grouped by effect API

Spells, abilities, triggers and statics combined; grouped by the API named in the reason.

| Faces | API | Reasons |
|---:|---|---|
| 296 | `(trigger)` | `trigger:ChaosEnsues` 82, `trigger:SetInMotion` 82, `trigger:CrankContraption` 45 |
| 80 | `(replacement)` | `replacement:Moved.ChangeZone` 9, `replacement:DamageDone.body:ReplaceDamage` 6, `replacement:DamageDone.body:ReplaceEffect` 5 |
| 44 | `(static)` | `static:ReduceCost:cond:Relative` 6, `static:AlternativeCost` 5, `static:Continuous,CantAttack,CantBlock,CantBeActivated:param:Continuous.IgnoreEffectCost` 2 |
| 40 | `(duration)` | `duration:Perpetual` 40 |
| 39 | `(valid)` | `valid:Player` 2, `valid:TriggeredCrew` 2, `valid:!sharesCreatureTypeWith Convoked` 1 |
| 34 | `(zone-keyword)` | `zone-keyword:Replicate` 5, `zone-keyword:Demonstrate` 4, `zone-keyword:Casualty` 3 |
| 26 | `(count)` | `count:CardStickers` 3, `count:ValidHand` 3, `count:CastSA` 2 |
| 22 | `(trigger-param)` | `trigger-param:ChangesZone.OptionalDecider` 4, `trigger-param:AbilityCast.ValidSA` 3, `trigger-param:LosesGame.ValidPlayer` 2 |
| 21 | `ChangeZone` | `param:ChangeZone.AttachedTo` 5, `param:ChangeZone.StaticEffect` 5, `param:ChangeZone.DefinedPlayer` 4 |
| 20 | `(defined)` | `defined:Clone.Targeted-moved` 2, `defined:Collected` 2, `defined:ChangeTargets.SourceFirstSpell` 1 |
| 20 | `(repeat)` | `repeat:Bookkeeping.RememberObjects` 2, `repeat:LoseLife.LifeAmount.after-effect` 2, `repeat:LoseLife.LifeAmount.expr` 2 |
| 19 | `AssembleContraption` | `api:AssembleContraption` 19 |
| 16 | `RepeatEach` | `param:RepeatEach.RepeatCards:memory` 8, `param:RepeatEach.nested` 2, `param:RepeatEach.ClearRemembered` 1 |
| 15 | `Abandon` | `api:Abandon` 15 |
| 14 | `OpenAttraction` | `api:OpenAttraction` 14 |
| 11 | `(unless)` | `unless:cost:ChosenNumber` 9, `unless:cost:Sac<3/Creature> PayLife<3> Draw<3/Player.targetedBy>` 1, `unless:cost:X` 1 |
| 11 | `(zone)` | `zone:ChangeZone.Origin.Exile` 2, `zone:Hand` 2, `zone:ChangeZone.Destination.Ante` 1 |
| 10 | `(expr)` | `expr:CopyPermanent.WithCountersAmount` 2, `expr:Dig.DigNum` 2, `expr:GainLife.LifeAmount` 2 |
| 9 | `(prompt)` | `prompt:after-changezone` 3, `prompt:after-sacrifice` 2, `prompt:after-discard` 1 |
| 9 | `(trigger-valid)` | `trigger-valid:Card.Creature+!sharesCreatureTypeWith Valid Creature.YouCtrl+!sharesCreatureTypeWith ValidGraveyard Creature.YouOwn` 1, `trigger-valid:Card.Creature+!sharesCreatureTypeWith ValidLibrary Creature.YouOwn` 1, `trigger-valid:ValidSource.Ability.Backup` 1 |
| 8 | `(condition)` | `condition:after-putcounter` 4, `condition:after-changezone` 2, `condition:after-choosecard` 1 |
| 8 | `Heist` | `api:Heist` 8 |
| 7 | `CopyPermanent` | `param:CopyPermanent.RememberTokens` 3, `param:CopyPermanent.AttachedTo` 1, `param:CopyPermanent.TokenAttacking` 1 |
| 7 | `Effect` | `param:Effect.Abilities` 3, `param:Effect.RememberObjects.ExiledWithSource` 2, `param:Effect.EffectOwner` 1 |
| 7 | `Mana` | `param:Mana.TriggersWhenSpent` 4, `param:Mana.SubAbility` 2, `param:Mana.Activator` 1 |
| 6 | `(controlPlayer)` | `controlPlayer:no-client` 6 |
| 6 | `(static-param)` | `static-param:Continuous.AddAbility` 2, `static-param:Continuous.AddAbility.Untap` 1, `static-param:Continuous.AddNames` 1 |
| 5 | `AnimateAll` | `param:AnimateAll.Zone` 5 |
| 5 | `Counter` | `param:Counter.DestroyPermanent` 2, `param:Counter.ConditionPresent` 1, `param:Counter.DestinationChoice` 1 |
| 5 | `TwoPiles` | `param:TwoPiles.DefinedCards` 5 |
| 4 | `(branch)` | `branch:after-changezone` 2, `branch:after-draw` 1, `branch:after-putcounter` 1 |
| 4 | `(mana-cost)` | `mana-cost:Forage` 1, `mana-cost:RemoveAnyCounter<X1+/P1P1/Artifact>` 1, `mana-cost:Sac<X/Artifact>` 1 |
| 4 | `(targets)` | `targets:MoveCounter` 1, `targets:TapAll` 1, `targets:many` 1 |
| 4 | `(trigger-cost)` | `trigger-cost:Exile<X/Creature.IsRemembered/Tetravite>` 1, `trigger-cost:RemoveAnyCounter<1/Any/Creature;Planeswalker>` 1, `trigger-cost:RemoveAnyCounter<3/QUEST/Permanent/permanents>` 1 |
| 4 | `(value)` | `value:Clone.ChoiceZone` 4 |
| 4 | `Assimilate` | `param:Assimilate.Defined` 4 |
| 4 | `DealDamage` | `param:DealDamage.DamageSource` 3, `param:DealDamage.NoRedirection` 1 |
| 4 | `RollDice` | `param:RollDice.Modifier` 3, `param:RollDice.ToVisitYourAttractions` 1 |
| 3 | `(amount)` | `amount:after-charm` 1, `amount:after-repeat` 1, `amount:after-twopiles` 1 |
| 3 | `(dig)` | `dig:destination` 3 |

## Keyword lines (`K:`)

18765 `K:` lines on 14640 faces; 8357 have a spec parser, 8132 of those parse completely. Informational: these never veto a face or count toward the automated totals.

| Lines | Parsed | Keyword | Parser reasons |
|---:|---:|---|---|
| 1269 | 1269 | `Enchant` |  |
| 656 | 655 | `Equip` | `keyword:Equip.selector` 1 |
| 609 | 597 | `etbCounter` | `keyword:etbCounter.count` 11, `keyword:etbCounter.type` 1 |
| 430 | 270 | `ETBReplacement` | `keyword:ETBReplacement.variant` 33, `keyword:ETBReplacement.etbchoose:subability` 14, `keyword:ETBReplacement.etbchoose:decision` 11, `keyword:ETBReplacement.etbchoose:player-param` 11 |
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
| 48 | 48 | `StickerSheet` |  |
| 47 | 47 | `Disguise` |  |
| 46 | 46 | `Start your engines` |  |
| 46 | 46 | `You may choose not to untap CARDNAME during your untap step.` |  |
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
| 19 | 19 | `Extort` |  |
| 19 | 19 | `Job select` |  |
| 19 | 19 | `Living Weapon` |  |
| 19 | 19 | `Mentor` |  |
| 19 | 19 | `Multikicker` |  |
| 19 | 15 | `Specialize` | `keyword:Specialize.shape` 4 |
| 18 | 18 | `Double team` |  |
| 18 | 18 | `Fading` |  |
| 18 | 18 | `Retrace` |  |
| 17 | 17 | `Fuse` |  |
| 17 | 17 | `Miracle` |  |
| 17 | 17 | `Teamwork` |  |
| 16 | 16 | `Assist` |  |
| 16 | 16 | `CARDNAME must be blocked if able.` |  |
| 16 | 15 | `Casualty` | `keyword:Casualty.shape` 1 |
| 16 | 16 | `Fabricate` |  |
| 16 | 16 | `Hideaway` |  |
| 16 | 15 | `Mayhem` | `keyword:Mayhem.field:cost` 1 |
| 16 | 14 | `Squad` | `keyword:Squad.squad:cost:Discard` 1, `keyword:Squad.squad:cost:ExileFromGrave` 1 |
| 15 | 15 | `Awaken` |  |
| 15 | 15 | `Cipher` |  |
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
| 10 | 10 | `Beam me up` |  |
| 10 | 10 | `Companion` |  |
| 10 | 7 | `Haunt` | `keyword:Haunt.spell` 3 |
| 10 | 10 | `Increment` |  |
| 10 | 10 | `MayFlashSac` |  |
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
| 6 | 6 | `Demonstrate` |  |
| 6 | 6 | `Impending` |  |
| 5 | 5 | `Epic` |  |
| 5 | 5 | `Paradigm` |  |
| 5 | 5 | `Prevent all damage that would be dealt to CARDNAME.` |  |
| 5 | 5 | `Ripple` |  |
| 5 | 5 | `Undaunted` |  |
| 3 | 3 | `Gravestorm` |  |
| 3 | 3 | `Prevent all combat damage that would be dealt to CARDNAME.` |  |
| 2 | 2 | `AnnouncedCost` |  |
| 2 | 2 | `CARDNAME can't attack or block.` |  |
| 2 | 2 | `Fortify` |  |
| 2 | 2 | `MustBeBlockedByAll` |  |
| 1 | 1 | `After you roll a die, you may pay 1 life. If you do, increase or decrease the result by 1. Do this only once each turn.` |  |
| 1 | 1 | `After you roll a die, you may remove a +1/+1 counter from Xenosquirrels. If you do, increase or decrease the result by 1.` |  |
| 1 | 1 | `As an additional cost to cast creature spells, you may pay any amount of mana. If you do, that creature enters with that many additional +1/+1 counters on it.` |  |
| 1 | 1 | `CARDNAME can only attack alone.` |  |
| 1 | 1 | `CARDNAME can't attack unless a black or green creature also attacks.` |  |
| 1 | 1 | `CARDNAME can't attack unless a creature with greater power also attacks.` |  |
| 1 | 1 | `CARDNAME can't attack unless at least two other creatures attack.` |  |
| 1 | 1 | `CARDNAME can't be destroyed by lethal damage unless lethal damage dealt by a single source is marked on it.` |  |
| 1 | 1 | `CARDNAME can't block alone.` |  |
| 1 | 1 | `CARDNAME can't block unless a creature with greater power also blocks.` |  |
| 1 | 1 | `CARDNAME can't block unless at least two other creatures block.` |  |
| 1 | 1 | `CARDNAME must be blocked by exactly one creature if able.` |  |
| 1 | 1 | `CARDNAME must be blocked by two or more creatures if able.` |  |
| 1 | 1 | `Decayed` |  |
| 1 | 1 | `If CARDNAME is unblocked, you may have it assign its combat damage to a creature defending player controls.` |  |
| 1 | 1 | `Prevent all combat damage that would be dealt to and dealt by CARDNAME.` |  |
| 1 | 1 | `RepeatedCost` |  |
| 1 | 1 | `Transfigure` |  |
| 1 | 1 | `You may assign CARDNAME's combat damage divided as you choose among defending player and/or any number of creatures they control.` |  |

### Keywords the engine runs without a spec parser

Rows of `keywordAutomationTable()`; the level is that table's status.

| Lines | Level | Keyword | Table row |
|---:|---|---|---|
| 3351 | Read | `Flying` | `Flying` |
| 1056 | Read | `Trample` | `Trample` |
| 770 | Read | `Vigilance` | `Vigilance` |
| 696 | Read | `Haste` | `Haste` |
| 645 | Read | `Flash` | `Flash` |
| 451 | Read | `Reach` | `Reach` |
| 431 | Read | `Menace` | `Menace` |
| 396 | Read | `First Strike` | `First Strike` |
| 393 | Read | `Lifelink` | `Lifelink` |
| 359 | Read | `Deathtouch` | `Deathtouch` |
| 313 | Read | `Defender` | `Defender` |
| 248 | Read | `Chapter` | `Chapter` |
| 133 | Read | `Double Strike` | `Double Strike` |
| 114 | Read | `Indestructible` | `Indestructible` |
| 110 | Read | `Hexproof` | `Hexproof` |
| 79 | Ignored | `Partner` | `Partner` |
| 63 | Read | `Changeling` | `Changeling` |
| 45 | Read | `Infect` | `Infect` |
| 40 | Read | `Fear` | `Fear` |
| 39 | Read | `Shadow` | `Shadow` |
| 37 | Read | `Shroud` | `Shroud` |
| 36 | Read | `Daybound` | `Daybound` |
| 36 | Read | `Nightbound` | `Nightbound` |
| 32 | Ignored | `Choose a Background` | `Choose a Background` |
| 32 | Read | `Entwine` | `Entwine` |
| 30 | Partly | `MayEffectFromOpeningHand` | `MayEffectFromOpeningHand` |
| 29 | Read | `Delve` | `Delve` |
| 29 | Read | `Horsemanship` | `Horsemanship` |
| 27 | Ignored | `Doctor's companion` | `Doctor's companion` |
| 27 | Read | `Gift` | `Gift` |
| 27 | Read | `Wither` | `Wither` |
| 24 | Read | `Banding` | `Banding` |
| 24 | Read | `Improvise` | `Improvise` |
| 23 | Read | `Intimidate` | `Intimidate` |
| 23 | Manual | `Visit` | `Visit` |
| 20 | Read | `Renown` | `Renown` |
| 20 | Read | `Strive` | `Strive` |
| 15 | Read | `Skulk` | `Skulk` |
| 14 | Partly | `Hidden agenda` | `Hidden agenda` |
| 13 | Read | `Living metal` | `Living metal` |
| 13 | Read | `Phasing` | `Phasing` |
| 11 | Ignored | `A deck can have any number of cards named CARDNAME.` | `A deck can have any number of cards named CARDNAME.` |
| 11 | Read | `Conspire` | `Conspire` |
| 10 | Read | `Read ahead` | `Read ahead` |
| 9 | Read | `Escalate` | `Escalate` |
| 9 | Ignored | `Remove CARDNAME from your deck before playing if you're not playing for ante.` | `Remove CARDNAME from your deck before playing if you're not playing for ante.` |
| 6 | Manual | `Offering` | `Offering` |
| 5 | Ignored | `CARDNAME can be your commander.` | `CARDNAME can be your commander.` |
| 5 | Ignored | `DeckLimit` | `DeckLimit` |
| 5 | Read | `HandExileDiscount` | `HandExileDiscount` |
| 4 | Manual | `MayEffectFromOpeningDeck` | `MayEffectFromOpeningDeck` |
| 1 | Manual | `Aura swap` | `Aura swap` |
| 1 | Read | `Bands with other` | `Bands with other` |
| 1 | Partly | `Double agenda` | `Double agenda` |
| 1 | Read | `Reflect` | `Reflect` |
| 1 | Read | `Spend only colored mana on X. No more than one mana of each color may be spent this way.` | `Spend only colored mana on X. No more than one mana of each color may be spent this way.` |
| 1 | Partly | `While you're searching your library, you may cast CARDNAME from your library.` | `While you're searching your library, you may cast CARDNAME from your library.` |
| 1 | Ignored | `Your deck can't have basic land cards.` | `Your deck can't have basic land cards.` |
| 1 | Ignored | `Your minimum deck size is reduced by five.` | `Your minimum deck size is reduced by five.` |
| 1 | Ignored | `Your starting hand size is five.` | `Your starting hand size is five.` |

26 further `K:` lines (6 keyword names) have no spec parser yet.

### Top 25 keyword names without a spec parser

| Lines | Keyword |
|---:|---|
| 21 | `Starting intensity` |
| 1 | `Before drawing your opening hand, choose 1, 2, or 3.` |
| 1 | `Once each turn, you may pay {1} to reroll one or more dice you rolled.` |
| 1 | `Prize` |
| 1 | `Space sculptor` |
| 1 | `The number of loyalty counters on CARDNAME is equal to the number of Beebles you control.` |

## Keyword status

Legal notice: see [Legal in the README](../README.md#legal).

From `keywordAutomationTable()`, `stillManualNotes()` and `knownProblems()` in keyword_automation.cpp. Read: the server runs it. Partly: part of it runs. Manual: a player does it by hand. Ignored: deck building only. Cards: Forge card scripts with a `K:` line of that keyword. 208 keywords: 190 Read, 4 Partly, 4 Manual, 10 Ignored.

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
| `As an additional cost to cast creature spells, you may pay any amount of mana. If you do, that creature enters with that many additional +1/+1 counters on it.` | Read | 1 | nothing |
| `Assist` | Read | 16 | nothing |
| `Aura swap` | Manual | 1 | pay and attach / exchange |
| `Awaken` | Read | 15 | nothing |
| `Backup` | Read | 26 | nothing |
| `Banding` | Read | 24 | nothing |
| `Bands with other` | Read | 1 | nothing |
| `Bargain` | Read | 22 | nothing |
| `Battle cry` | Read | 14 | nothing |
| `Beam me up` | Read | 10 | nothing |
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
| `CARDNAME can't be destroyed by lethal damage unless lethal damage dealt by a single source is marked on it.` | Read | 1 | nothing |
| `CARDNAME can't block alone.` | Read | 1 | nothing |
| `CARDNAME can't block unless a creature with greater power also blocks.` | Read | 1 | nothing |
| `CARDNAME can't block unless at least two other creatures block.` | Read | 1 | nothing |
| `CARDNAME must be blocked by exactly one creature if able.` | Read | 1 | nothing |
| `CARDNAME must be blocked by two or more creatures if able.` | Read | 1 | nothing |
| `CARDNAME must be blocked if able.` | Read | 16 | nothing |
| `Casualty` | Read | 16 | nothing |
| `Champion` | Read | 12 | nothing |
| `Changeling` | Read | 63 | nothing |
| `Chapter` | Read | 248 | nothing |
| `Choose a Background` | Ignored | 32 | nothing |
| `Cipher` | Read | 15 | nothing |
| `Companion` | Read | 10 | nothing |
| `Compleated` | Read | 7 | nothing |
| `Conspire` | Read | 11 | nothing |
| `Dash` | Read | 22 | nothing |
| `Daybound` | Read | 36 | nothing |
| `Deathtouch` | Read | 352 | nothing |
| `Decayed` | Read | 1 | nothing |
| `DeckLimit` | Ignored | 5 | nothing |
| `Defender` | Read | 313 | nothing |
| `Delve` | Read | 29 | nothing |
| `Demonstrate` | Read | 6 | make the copies / free casts |
| `Dethrone` | Read | 9 | nothing |
| `Disguise` | Read | 47 | nothing |
| `Disturb` | Read | 32 | nothing |
| `Doctor's companion` | Ignored | 27 | nothing |
| `Double Strike` | Read | 128 | nothing |
| `Double agenda` | Partly | 1 | the server picks the two secret names; turn it face up by hand |
| `Double team` | Read | 18 | nothing |
| `ETBReplacement` | Read | 424 | nothing |
| `Echo` | Read | 52 | nothing |
| `Embalm` | Read | 15 | nothing |
| `Emerge` | Read | 15 | nothing |
| `Encore` | Read | 26 | nothing |
| `Enlist` | Read | 15 | nothing |
| `Entwine` | Read | 32 | nothing |
| `Epic` | Read | 5 | nothing |
| `Escalate` | Read | 9 | nothing |
| `Eternalize` | Read | 12 | nothing |
| `Evoke` | Read | 36 | nothing |
| `Evolve` | Read | 23 | nothing |
| `Exalted` | Read | 35 | nothing |
| `Exploit` | Read | 25 | nothing |
| `Extort` | Read | 18 | nothing |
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
| `Fuse` | Read | 17 | nothing |
| `Gift` | Read | 27 | nothing |
| `Graft` | Read | 13 | nothing |
| `Gravestorm` | Read | 3 | nothing |
| `HandExileDiscount` | Read | 5 | nothing |
| `Haste` | Read | 683 | nothing |
| `Haunt` | Read | 10 | nothing |
| `Hexproof` | Read | 94 | nothing |
| `Hidden agenda` | Partly | 14 | the server picks the secret name (your most numerous creature); turn face up by hand |
| `Hideaway` | Read | 15 | nothing |
| `Horsemanship` | Read | 29 | nothing |
| `If CARDNAME is unblocked, you may have it assign its combat damage to a creature defending player controls.` | Read | 1 | nothing |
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
| `MayEffectFromOpeningHand` | Partly | 30 | only the begin-the-game-on-the-battlefield forms run (Leylines, and Gemstone Caverns' not-the-starting-player counter-and-exile form); reveal it for an effect at the first upkeep (Chancellors) stays manual |
| `MayFlashCost` | Read | 11 | nothing |
| `MayFlashSac` | Read | 10 | nothing |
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
| `Paradigm` | Read | 5 | nothing |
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
| `Reflect` | Read | 1 | nothing |
| `Reinforce` | Read | 11 | nothing |
| `Remove CARDNAME from your deck before playing if you're not playing for ante.` | Ignored | 9 | nothing |
| `Renown` | Read | 20 | nothing |
| `Replicate` | Read | 21 | nothing |
| `Retrace` | Read | 18 | nothing |
| `Riot` | Read | 13 | nothing |
| `Ripple` | Read | 5 | nothing |
| `Scavenge` | Read | 14 | nothing |
| `Shadow` | Read | 39 | nothing |
| `Shroud` | Read | 37 | nothing |
| `Skulk` | Read | 15 | nothing |
| `Sneak` | Read | 27 | nothing |
| `Soulbond` | Read | 25 | nothing |
| `Soulshift` | Read | 26 | nothing |
| `Specialize` | Read | 19 | nothing |
| `Spectacle` | Read | 11 | nothing |
| `Spend only colored mana on X. No more than one mana of each color may be spent this way.` | Read | 1 | nothing |
| `Splice` | Read | 30 | nothing |
| `Split second` | Read | 22 | nothing |
| `Spree` | Read | 21 | nothing |
| `Squad` | Read | 16 | nothing |
| `Station` | Read | 69 | nothing |
| `StickerSheet` | Read | 48 | nothing |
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
| `Tribute` | Read | 11 | nothing |
| `Umbra armor` | Read | 15 | nothing |
| `Undaunted` | Read | 5 | nothing |
| `Undying` | Read | 22 | nothing |
| `Unleash` | Read | 14 | nothing |
| `Vanishing` | Read | 21 | nothing |
| `Vigilance` | Read | 766 | nothing |
| `Visit` | Manual | 23 | attraction deck, roll and visit ability |
| `Warp` | Read | 37 | nothing |
| `Web-slinging` | Read | 10 | nothing |
| `While you're searching your library, you may cast CARDNAME from your library.` | Partly | 1 | pay its mana cost by hand; the search offers the cast and puts it on the stack |
| `Wither` | Read | 27 | nothing |
| `You may assign CARDNAME's combat damage divided as you choose among defending player and/or any number of creatures they control.` | Read | 1 | nothing |
| `You may choose not to untap CARDNAME during your untap step.` | Read | 46 | nothing |
| `Your deck can't have basic land cards.` | Ignored | 1 | nothing |
| `Your minimum deck size is reduced by five.` | Ignored | 1 | nothing |
| `Your starting hand size is five.` | Ignored | 1 | nothing |

### Still manual

No card-specific notes.

### Known problems


