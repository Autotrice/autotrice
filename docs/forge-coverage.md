Generated 2026-12-25 from commander-rules 457b2922c (FORGE_COVERAGE_SHA) against the Forge cardsfolder. Regenerate with FORGE_CARDSFOLDER, FORGE_COVERAGE_SHA and FORGE_COVERAGE_OUT=docs/forge-coverage.md set, running forge_coverage_test.

## Totals

- Fully automated (no blocking reason; includes faces with nothing to do): 33357 (94.0%)
- Partly automated (something automated, something blocked): 612 (1.7%)
- Manual (nothing automated, something blocked): 1502 (4.2%)
- Files: 34482, faces: 35471
- Faces with anything automated: 31831 (89.7%)
- Faces with no abilities, statics or replacements: 2135 (6.0%)
- Faces with abilities, all automated: 31222 (88.0%)
- Faces vetoed by a static or replacement: 325 (0.9%)
- Abilities supported: 36008 / 38161 (94.4%)
- Spell abilities (SP$) supported: 7344 / 7774 (94.5%)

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
| 42 | `trigger:remembered` |
| 34 | `api:PutSticker` |
| 32 | `replacement:Moved.ChangeZone` |
| 29 | `param:MakeCard.DefinedName` |
| 27 | `valid:Player` |
| 26 | `unless:cost:ChosenNumber` |
| 24 | `param:ChangeZone.DefinedPlayer` |
| 21 | `api:OpenAttraction` |
| 21 | `zone:ChangeZone.Origin.Exile` |
| 20 | `api:Intensify` |
| 20 | `repeat:until.spliced-pass` |
| 20 | `replacement:DamageDone.body:ReplaceEffect` |
| 19 | `api:AssembleContraption` |
| 19 | `param:MakeCard.Spellbook` |
| 19 | `zone:ChangeZone.Origin.Graveyard` |
| 18 | `api:Abandon` |
| 17 | `makecard:not-conjure` |
| 15 | `count:Intensity` |

## Sole blockers

1312 faces have exactly one blocking reason (fixing it automates the face); 802 have two or more. A reason is counted once per face. Counts only, no card names.

### Top 40: Spells (SP$ abilities)

| Faces | Reason |
|---:|---|
| 13 | `unless:cost:ChosenNumber` |
| 12 | `duration:Perpetual` |
| 10 | `repeat:until.spliced-pass` |
| 7 | `api:AssembleContraption` |
| 6 | `param:RepeatEach.RepeatCards:memory` |
| 6 | `trigger:remembered` |
| 5 | `param:TwoPiles.DefinedCards` |
| 5 | `replacement:DamageDone.body:ReplaceEffect` |
| 3 | `param:ChangeZone.SameNameAsEach` |
| 3 | `param:Charm.Chooser` |
| 3 | `param:RollDice.Modifier` |
| 3 | `trigger-mana:unread` |
| 2 | `api:ControlPlayer` |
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
| 2 | `param:ChooseCard.WithTotalPower` |
| 2 | `param:DealDamage.DamageSource` |
| 2 | `param:Effect.Abilities` |
| 2 | `prompt:after-changezone` |
| 2 | `replacement:DamageDone.DBTrigger` |
| 2 | `replacement:DamageDone.body:ReplaceDamage` |
| 2 | `replacement:DamageDone.body:ReplaceSplitDamage` |
| 2 | `replacement:Moved.ChangeZone` |
| 2 | `targets:many` |
| 2 | `valid:Player` |
| 1 | `amount:after-charm` |
| 1 | `amount:after-repeat` |
| 1 | `amount:after-twopiles` |
| 1 | `api:ExchangeControlVariant` |
| 1 | `api:FlipOntoBattlefield` |
| 1 | `api:MultiplePiles` |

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
| 12 | `unless:cost:ChosenNumber` |
| 11 | `api:PutSticker` |
| 8 | `defined:Animate.TriggeredCardLKICopy` |
| 8 | `defined:DealDamage.TriggeredDefender.Opponent & Valid Planeswalker.TriggeredDefender` |
| 8 | `replacement:Moved.ChangeZone` |
| 7 | `grants:staticAbilities` |
| 7 | `param:ChangeZone.AttachedTo` |
| 7 | `replacement:DamageDone.body:ReplaceEffect` |
| 6 | `api:Heist` |
| 5 | `param:ChangeZone.DefinedPlayer` |
| 5 | `param:CopyPermanent.RememberTokens` |
| 5 | `param:Mana.SubAbility` |
| 5 | `trigger-param:SpellCast.ValidSA` |
| 5 | `trigger-zone:Destination.Ante` |
| 5 | `trigger:remembered` |
| 5 | `valid:Player` |
| 4 | `param:AnimateAll.Zone` |
| 4 | `param:ChangeZone.StaticEffect` |
| 4 | `param:DealDamage.DamageSource` |
| 4 | `repeat:until.spliced-pass` |
| 4 | `trigger-cost:Forage` |
| 4 | `trigger-param:AbilityCast.ValidSA` |
| 4 | `trigger-param:ChangesZone.CheckOnTriggeredCard` |
| 4 | `trigger-param:ChangesZone.OptionalDecider` |
| 4 | `trigger:NewGame` |
| 4 | `trigger:StickerPlaced` |
| 3 | `api:ControlPlayer` |
| 3 | `mode:Unspecialize` |
| 3 | `param:AddOrRemoveCounter.RemoveConditionSVar` |
| 3 | `param:Assimilate.Defined` |
| 3 | `param:Branch.BranchConditionSVar` |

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
| 3 | `replacement:Moved.ChoosePlayer` |
| 3 | `replacement:Moved.StoreSVar` |
| 3 | `replacement:Untap` |
| 3 | `static:ActivateAbilityAsIfHaste` |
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
| 2 | `replacement:ProduceMana.ReplaceMana` |
| 2 | `static-param:Continuous.AddAbility` |
| 2 | `static-param:Continuous.ManaConversion` |
| 2 | `static:CantPlayLand` |
| 2 | `static:Continuous,CantAttack,CantBlock,CantBeActivated:param:Continuous.IgnoreEffectCost` |
| 2 | `static:ReduceCost:validSpell:Spell.isCastFaceDown` |
| 2 | `valid:Player` |
| 2 | `valid:You` |
| 1 | `cda:param.ExcludeZone` |
| 1 | `count:AffectedX` |
| 1 | `count:CardNumAttacksThisGame` |
| 1 | `count:ValidSideboard` |
| 1 | `keyword:Protection from NotCommanderColorID` |
| 1 | `keyword:Protection:Card.cmcChosenEvenOdd,Emblem.cmcChosenEvenOdd:each mana value of chosenEvenOdd.` |
| 1 | `keyword:Protection:Card.cmcNEChosenNumber,Emblem:each mana value other than ChosenNumber` |
| 1 | `keyword:Protection:Creature.NotedType` |
| 1 | `keyword:Read ahead` |

### Sole blockers grouped by effect API

Spells, abilities, triggers and statics combined; grouped by the API named in the reason.

| Faces | API | Reasons |
|---:|---|---|
| 310 | `(trigger)` | `trigger:ChaosEnsues` 85, `trigger:SetInMotion` 82, `trigger:CrankContraption` 45 |
| 154 | `(replacement)` | `replacement:Moved.ChangeZone` 25, `replacement:DamageDone.body:ReplaceEffect` 17, `replacement:CreateToken.ReplaceToken` 6 |
| 69 | `(static)` | `static:AlternativeCost:other-spells` 7, `static:AlternativeCost` 6, `static:ReduceCost:cond:Relative` 6 |
| 61 | `(valid)` | `valid:Player` 9, `valid:You` 3, `valid:EACH Creature & Land` 2 |
| 56 | `(defined)` | `defined:Animate.TriggeredCardLKICopy` 8, `defined:DealDamage.TriggeredDefender.Opponent & Valid Planeswalker.TriggeredDefender` 8, `defined:Animate.TriggeredCard` 2 |
| 44 | `ChangeZone` | `param:ChangeZone.AttachedTo` 8, `param:ChangeZone.DefinedPlayer` 7, `param:ChangeZone.StaticEffect` 5 |
| 43 | `(duration)` | `duration:Perpetual` 39, `duration:ThisTurnAndNextTurn` 1, `duration:UntilAnimatedFaceup` 1 |
| 36 | `(trigger-param)` | `trigger-param:SpellCast.ValidSA` 5, `trigger-param:AbilityCast.ValidSA` 4, `trigger-param:ChangesZone.CheckOnTriggeredCard` 4 |
| 36 | `(unless)` | `unless:cost:ChosenNumber` 25, `unless:cost:DefinedCost_ChosenCard` 1, `unless:cost:DefinedCost_Remembered_Minus2` 1 |
| 31 | `(count)` | `count:ValidHand` 3, `count:CastSA` 2, `count:PlayerCountPropertyYou` 2 |
| 31 | `(repeat)` | `repeat:until.spliced-pass` 14, `repeat:Bookkeeping.RememberObjects` 2, `repeat:Remembered.stale` 2 |
| 23 | `RepeatEach` | `param:RepeatEach.RepeatCards:memory` 9, `param:RepeatEach.ClearRemembered` 1, `param:RepeatEach.RepeatPlayers:.Chosen,You` 1 |
| 19 | `AssembleContraption` | `api:AssembleContraption` 19 |
| 17 | `(zone)` | `zone:ChangeZone.Origin.Exile` 2, `zone:ChangeZone.Origin.Library` 2, `zone:Hand` 2 |
| 15 | `(trigger-valid)` | `trigger-valid:Card.Creature+!sharesCreatureTypeWith Valid Creature.YouCtrl+!sharesCreatureTypeWith ValidGraveyard Creature.YouOwn` 1, `trigger-valid:Card.Creature+!sharesCreatureTypeWith ValidLibrary Creature.YouOwn` 1, `trigger-valid:Card.cmcEQChosen` 1 |
| 15 | `Abandon` | `api:Abandon` 15 |
| 14 | `OpenAttraction` | `api:OpenAttraction` 14 |
| 12 | `(prompt)` | `prompt:after-changezone` 3, `prompt:after-discard` 3, `prompt:after-sacrifice` 2 |
| 12 | `CopyPermanent` | `param:CopyPermanent.RememberTokens` 5, `param:CopyPermanent.AddStaticAbilities` 2, `param:CopyPermanent.AttachedTo` 1 |
| 12 | `PutSticker` | `api:PutSticker` 12 |
| 11 | `(expr)` | `expr:CopyPermanent.WithCountersAmount` 2, `expr:AddTurn.NumTurns` 1, `expr:Animate.Cost` 1 |
| 10 | `(grants)` | `grants:staticAbilities` 7, `grants:Replacements` 2, `grants:Abilities.cost` 1 |
| 10 | `(static-param)` | `static-param:Continuous.AddAbility` 2, `static-param:Continuous.ManaConversion` 2, `static-param:Continuous.AddAbility.Pump` 1 |
| 10 | `(trigger-cost)` | `trigger-cost:Forage` 4, `trigger-cost:CollectEvidence<X>` 1, `trigger-cost:Exile<X/Creature.IsRemembered/Tetravite>` 1 |
| 10 | `Mana` | `param:Mana.SubAbility` 5, `param:Mana.ActivationZone` 3, `param:Mana.Activator` 1 |
| 9 | `(targets)` | `targets:ChangeZoneAll` 4, `targets:many` 2, `targets:MoveCounter` 1 |
| 9 | `DealDamage` | `param:DealDamage.DamageSource` 6, `param:DealDamage.DivideEvenly` 1, `param:DealDamage.NoRedirection` 1 |
| 8 | `(condition)` | `condition:after-changezone` 3, `condition:after-dealdamage` 2, `condition:Remembered` 1 |
| 8 | `(keyword)` | `keyword:Landwalk` 2, `keyword:Enchant:Creature.inZoneGraveyard:creature card in a graveyard` 1, `keyword:Protection from NotCommanderColorID` 1 |
| 8 | `Heist` | `api:Heist` 8 |
| 8 | `TwoPiles` | `param:TwoPiles.DefinedCards` 5, `param:TwoPiles.ValidTgts` 2, `param:TwoPiles.KeepRemembered` 1 |
| 7 | `(branch)` | `branch:after-changezone` 2, `branch:after-dig` 1, `branch:after-diguntil` 1 |
| 7 | `(trigger-mana)` | `trigger-mana:unread` 4, `trigger-mana:param:ManaReflected.SubAbility` 2, `trigger-mana:effect` 1 |
| 7 | `Effect` | `param:Effect.Abilities` 3, `param:Effect.EffectOwner` 1, `param:Effect.RememberObjects.ChosenCardController` 1 |
| 7 | `Pump` | `param:Pump.PumpZone` 2, `param:Pump.SharedKeywordsZone` 2, `param:Pump.ConditionCheckSVar` 1 |
| 6 | `(trigger-zone)` | `trigger-zone:Destination.Ante` 5, `trigger-zone:Origin.Ante` 1 |
| 6 | `ChooseCard` | `param:ChooseCard.WithDifferentPowers` 2, `param:ChooseCard.WithTotalPower` 2, `param:ChooseCard.ControlAndNot` 1 |
| 6 | `Clone` | `param:Clone.CloneZone` 2, `param:Clone.AddStaticAbilities` 1, `param:Clone.CloneTarget` 1 |
| 6 | `PutCounter` | `param:PutCounter.RemovePhase` 2, `param:PutCounter.AltChoiceForEach` 1, `param:PutCounter.CounterTypePerDefined` 1 |
| 5 | `(mana-cost)` | `mana-cost:Forage` 1, `mana-cost:Mill` 1, `mana-cost:RemoveAnyCounter<X1+/P1P1/Artifact>` 1 |

## Keyword lines (`K:`)

18758 `K:` lines on 14634 faces; 7752 have a spec parser, 7483 of those parse completely. Informational: these never veto a face or count toward the automated totals.

| Lines | Parsed | Keyword | Parser reasons |
|---:|---:|---|---|
| 1269 | 1269 | `Enchant` |  |
| 656 | 655 | `Equip` | `keyword:Equip.selector` 1 |
| 609 | 596 | `etbCounter` | `keyword:etbCounter.count` 12, `keyword:etbCounter.type` 1 |
| 430 | 243 | `ETBReplacement` | `keyword:ETBReplacement.variant` 33, `keyword:ETBReplacement.etbchoose:subability` 14, `keyword:ETBReplacement.etbchoose:player-param` 11, `keyword:ETBReplacement.counter` 9 |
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
| 21 | 21 | `Offspring` |  |
| 21 | 20 | `Reconfigure` | `keyword:Reconfigure.cost` 1 |
| 21 | 18 | `Replicate` | `keyword:Replicate.replicate:cost:tapXType` 2, `keyword:Replicate.replicate:cost:PayEnergy` 1 |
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
| 16 | 14 | `Squad` | `keyword:Squad.squad:cost:Discard` 1, `keyword:Squad.squad:cost:ExileFromGrave` 1 |
| 15 | 15 | `Awaken` |  |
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
| 1 | 1 | `RepeatedCost` |  |
| 1 | 1 | `Transfigure` |  |

10914 further `K:` lines (104 keyword names) have no spec parser yet.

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

