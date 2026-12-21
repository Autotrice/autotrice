Generated 2026-12-21 from commander-rules 5566f1b22 (FORGE_COVERAGE_SHA) against the Forge cardsfolder. Regenerate with FORGE_CARDSFOLDER, FORGE_COVERAGE_SHA and FORGE_COVERAGE_OUT=docs/forge-coverage.md set, running forge_coverage_test.

## Totals

- Fully automated (no blocking reason; includes faces with nothing to do): 31843 (89.8%)
- Partly automated (something automated, something blocked): 978 (2.8%)
- Manual (nothing automated, something blocked): 2650 (7.5%)
- Files: 34482, faces: 35471
- Faces with anything automated: 30434 (85.8%)
- Faces with no abilities, statics or replacements: 2384 (6.7%)
- Faces with abilities, all automated: 29459 (83.1%)
- Faces vetoed by a static or replacement: 588 (1.7%)
- Abilities supported: 33640 / 37233 (90.3%)
- Spell abilities (SP$) supported: 6975 / 7774 (89.7%)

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
| 39 | `valid:Player` |
| 34 | `api:PutSticker` |
| 28 | `param:ChangeZone.DefinedPlayer` |
| 28 | `zone:ChangeZone.Origin.Exile` |
| 23 | `static-param:Continuous.AddTrigger` |
| 23 | `zone:ChangeZone.Origin.Graveyard` |
| 21 | `api:OpenAttraction` |
| 21 | `condition:Remembered` |
| 21 | `zone:ChangeZoneAll.Origin.Graveyard` |
| 20 | `api:Intensify` |
| 20 | `param:AnimateAll.Zone` |
| 20 | `param:ChangeZone.GainControl` |
| 20 | `repeat:until.spliced-pass` |
| 19 | `api:AssembleContraption` |
| 19 | `param:MakeCard.Spellbook` |

## Sole blockers

2327 faces have exactly one blocking reason (fixing it automates the face); 1301 have two or more. A reason is counted once per face. Counts only, no card names.

### Top 40: Spells (SP$ abilities)

| Faces | Reason |
|---:|---|
| 10 | `duration:Perpetual` |
| 9 | `repeat:until.spliced-pass` |
| 8 | `param:CopySpellAbility.Controller` |
| 7 | `api:AssembleContraption` |
| 6 | `choose:spell-reader` |
| 5 | `api:AssignGroup` |
| 5 | `param:DealDamage.DamageSource` |
| 4 | `condition:after-changezone` |
| 4 | `condition:after-dealdamage` |
| 4 | `defined:Sacrificed` |
| 4 | `param:Branch.BranchConditionSVar` |
| 4 | `param:ChangeZone.AtRandom` |
| 4 | `param:TwoPiles.DefinedCards` |
| 4 | `repeat:DealDamage.NumDmg.expr` |
| 4 | `valid:Player` |
| 3 | `api:ControlSpell` |
| 3 | `api:Draft` |
| 3 | `count:Bargained` |
| 3 | `count:ValidHand` |
| 3 | `expr:Dig.DigNum` |
| 3 | `param:ChangeText.Duration` |
| 3 | `param:ChangeZone.DefinedPlayer` |
| 3 | `param:ChangeZone.SameNameAsEach` |
| 3 | `param:ChangeZoneAll.ExileFaceDown` |
| 3 | `param:ChangeZoneAll.Shuffle` |
| 3 | `param:CopyPermanent.AtEOTTrig` |
| 3 | `param:Pump.CanBlockAny` |
| 3 | `param:Pump.Radiance` |
| 3 | `param:RepeatEach.RepeatOptionalForEachPlayer` |
| 3 | `param:RollDice.Modifier` |
| 3 | `prompt:after-changezone` |
| 3 | `repeat:ChangeZone.ChangeType` |
| 3 | `replacement:GameWin` |
| 3 | `replacement:prevent:ValidTarget` |
| 3 | `targets:ChangeZoneAll` |
| 3 | `trigger-mana:unread` |
| 2 | `api:ControlPlayer` |
| 2 | `api:Heist` |
| 2 | `api:OpenAttraction` |
| 2 | `branch:after-changezone` |

### Top 40: Activated abilities and triggers (A: non-SP, T:)

| Faces | Reason |
|---:|---|
| 82 | `trigger:SetInMotion` |
| 76 | `trigger:ChaosEnsues` |
| 45 | `trigger:CrankContraption` |
| 39 | `trigger:Specializes` |
| 27 | `api:Draft` |
| 25 | `duration:Perpetual` |
| 14 | `trigger:PlaneswalkedTo` |
| 13 | `api:Abandon` |
| 12 | `api:AssembleContraption` |
| 12 | `api:OpenAttraction` |
| 11 | `api:PutSticker` |
| 11 | `param:ChangeZone.AtRandom` |
| 9 | `param:Mana.SubAbility` |
| 8 | `defined:DealDamage.TriggeredDefender.Opponent & Valid Planeswalker.TriggeredDefender` |
| 8 | `param:ChangeZone.GainControl` |
| 8 | `param:CopyPermanent.RememberTokens` |
| 7 | `grants:Replacements` |
| 7 | `param:ChangeZone.AttachedTo` |
| 7 | `param:ChangeZoneAll.ExileFaceDown` |
| 7 | `param:Effect.SetChosenNumber.reader` |
| 7 | `param:Pump.PumpZone` |
| 7 | `static:mode.Continuous` |
| 7 | `trigger:remembered` |
| 7 | `unless:per-counter` |
| 6 | `api:Heist` |
| 6 | `replacement:prevent:ValidTarget` |
| 6 | `valid:Player` |
| 6 | `valid:cmcEQX` |
| 5 | `count:PlayerCountPropertyYou` |
| 5 | `defined:Pump.AttachedBy Sacrificed & Valid Creature.sharesCreatureTypeWith AttachedBy Sacrificed` |
| 5 | `grants:staticAbilities` |
| 5 | `param:ChangeZone.DefinedPlayer` |
| 5 | `param:CopySpellAbility.RememberNewCard` |
| 5 | `param:DamageAll.DamageSource` |
| 5 | `param:DealDamage.DamageSource` |
| 5 | `param:Effect.ValidTgts` |
| 5 | `replacement:DamageDone` |
| 5 | `replacement:DamageDone.SelflessDmg` |
| 5 | `trigger-param:ChangesZone.CheckOnTriggeredCard` |
| 5 | `trigger-valid:ValidSource.Spell.Aura` |

### Top 40: Statics and replacements (whole face vetoed)

| Faces | Reason |
|---:|---|
| 6 | `replacement:DamageDone.Counters` |
| 6 | `static:MayLookAt:maylookat:zone.Hand` |
| 6 | `static:ReduceCost:cond:Relative` |
| 5 | `replacement:Moved.SurpriseETB` |
| 5 | `static-param:Continuous.AddAbility.DealDamage` |
| 5 | `static:AlternativeCost` |
| 5 | `static:MayPlay:mayplay:valid-sa` |
| 4 | `replacement:Moved.Exile` |
| 4 | `static:CantPlayLand` |
| 4 | `valid:Creature.ExiledWithSource` |
| 3 | `replacement:CreateToken.DBCopy` |
| 3 | `replacement:DamageDone.DmgTwice` |
| 3 | `replacement:DamageDone.Prevent` |
| 3 | `replacement:Destroy.DBRegeneration` |
| 3 | `replacement:Moved.DBExile` |
| 3 | `replacement:Moved.PayLife` |
| 3 | `replacement:TurnFaceUp.AddCounters` |
| 3 | `replacement:Untap` |
| 3 | `static:ActivateAbilityAsIfHaste` |
| 3 | `static:Activations` |
| 3 | `static:CanAttackIfHaste` |
| 3 | `static:CantAttack` |
| 3 | `static:IgnoreHexproof` |
| 3 | `static:ManaRestriction` |
| 3 | `static:MayPlay:mayplay:flash-cost-only` |
| 3 | `static:MustTarget` |
| 3 | `static:ReduceCost:amount:X` |
| 3 | `static:ReduceCost:cond:zone:Hand` |
| 3 | `static:ReduceCost:validSpell:Spell.Bargain` |
| 3 | `static:mode.CantCrew` |
| 3 | `type:AllNonBasicLandType` |
| 2 | `keyword:Landwalk` |
| 2 | `replacement:BeginTurn` |
| 2 | `replacement:Draw.DiscardOne` |
| 2 | `replacement:Moved.DBChooseOpp` |
| 2 | `replacement:Moved.MoveExile` |
| 2 | `replacement:ProduceMana.ProduceAny` |
| 2 | `replacement:TurnFaceUp` |
| 2 | `static-param:Continuous.AddAbility.Pump` |
| 2 | `static-param:Continuous.AddHiddenKeyword` |

### Sole blockers grouped by effect API

Spells, abilities, triggers and statics combined; grouped by the API named in the reason.

| Faces | API | Reasons |
|---:|---|---|
| 303 | `(trigger)` | `trigger:SetInMotion` 82, `trigger:ChaosEnsues` 76, `trigger:CrankContraption` 45 |
| 207 | `(replacement)` | `replacement:prevent:ValidTarget` 9, `replacement:DamageDone` 7, `replacement:DamageDone.Counters` 7 |
| 200 | `(static)` | `static:mode.Continuous` 8, `static:MayLookAt:maylookat:zone.Hand` 6, `static:ReduceCost:cond:Relative` 6 |
| 182 | `(valid)` | `valid:Player` 12, `valid:cmcEQX` 7, `valid:Creature.ExiledWithSource` 4 |
| 102 | `(defined)` | `defined:DealDamage.TriggeredDefender.Opponent & Valid Planeswalker.TriggeredDefender` 8, `defined:Sacrificed` 6, `defined:Pump.AttachedBy Sacrificed & Valid Creature.sharesCreatureTypeWith AttachedBy Sacrificed` 5 |
| 97 | `(trigger-param)` | `trigger-param:ChangesZone.CheckOnTriggeredCard` 5, `trigger-param:AbilityCast.ValidSA` 4, `trigger-param:ChangesZone.OptionalDecider` 4 |
| 95 | `ChangeZone` | `param:ChangeZone.AtRandom` 15, `param:ChangeZone.AttachedTo` 9, `param:ChangeZone.GainControl` 9 |
| 86 | `(count)` | `count:PlayerCountPropertyYou` 6, `count:ValidHand` 5, `count:Devoured` 4 |
| 65 | `(repeat)` | `repeat:until.spliced-pass` 13, `repeat:ChangeZone.ChangeType` 4, `repeat:DealDamage.NumDmg.expr` 4 |
| 40 | `(condition)` | `condition:after-changezone` 6, `condition:after-dealdamage` 5, `condition:Optional` 4 |
| 40 | `(duration)` | `duration:Perpetual` 35, `duration:End of Turn` 1, `duration:ThisTurnAndNextTurn` 1 |
| 37 | `(trigger-valid)` | `trigger-valid:ValidSource.Spell.Aura` 5, `trigger-valid:Card.cmcEQX` 2, `trigger-valid:ValidCard.Card.OwnedBy Player.EnchantedBy` 2 |
| 31 | `(expr)` | `expr:Dig.DigNum` 5, `expr:DealDamage.NumDmg` 4, `expr:ChangeZone.ChangeNum` 3 |
| 30 | `Draft` | `api:Draft` 30 |
| 29 | `Effect` | `param:Effect.SetChosenNumber.reader` 9, `param:Effect.ValidTgts` 5, `param:Effect.AtEOT` 2 |
| 28 | `(unless)` | `unless:per-counter` 7, `unless:cost:AddCounter<1/M1M1/Creature.YouCtrl/a creature you control>` 2, `unless:cost:RemoveAnyCounter<1/Any/Permanent>` 2 |
| 27 | `(static-param)` | `static-param:Continuous.AddAbility.DealDamage` 5, `static-param:Continuous.AddAbility.Pump` 2, `static-param:Continuous.AddHiddenKeyword` 2 |
| 27 | `Pump` | `param:Pump.PumpZone` 7, `param:Pump.CanBlockAmount` 6, `param:Pump.CanBlockAny` 3 |
| 25 | `CopySpellAbility` | `param:CopySpellAbility.Controller` 12, `param:CopySpellAbility.RememberNewCard` 5, `param:CopySpellAbility.CopyForEachCanTarget` 2 |
| 24 | `(trigger-cost)` | `trigger-cost:Forage` 4, `trigger-cost:Behold<1/Dragon>` 1, `trigger-cost:Behold<1/Planeswalker>` 1 |
| 24 | `(zone)` | `zone:ChangeZone.Origin.All` 2, `zone:ChangeZone.Origin.Exile` 2, `zone:Hand` 2 |
| 22 | `DealDamage` | `param:DealDamage.DamageSource` 10, `param:DealDamage.Radiance` 3, `param:DealDamage.TargetsWithDefinedController` 2 |
| 21 | `CopyPermanent` | `param:CopyPermanent.RememberTokens` 8, `param:CopyPermanent.AtEOTTrig` 4, `param:CopyPermanent.AddColors` 2 |
| 20 | `(grants)` | `grants:Replacements` 8, `grants:staticAbilities` 5, `grants:Abilities.restricted` 2 |
| 20 | `(targets)` | `targets:ChangeZoneAll` 7, `targets:many` 5, `targets:DestroyAll` 3 |
| 19 | `AssembleContraption` | `api:AssembleContraption` 19 |
| 19 | `Mana` | `param:Mana.SubAbility` 9, `param:Mana.ActivationZone` 3, `param:Mana.Activation` 2 |
| 18 | `ChangeZoneAll` | `param:ChangeZoneAll.ExileFaceDown` 10, `param:ChangeZoneAll.Shuffle` 4, `param:ChangeZoneAll.StaticEffect` 2 |
| 15 | `(keyword)` | `keyword:Landwalk` 2, `keyword:Protection:Player.Opponent:each of your opponents` 2, `keyword:Enchant:Creature.inZoneGraveyard:creature card in a graveyard` 1 |
| 14 | `OpenAttraction` | `api:OpenAttraction` 14 |
| 14 | `PutCounter` | `param:PutCounter.CounterNumPerDefined` 3, `param:PutCounter.Chooser` 2, `param:PutCounter.RemovePhase` 2 |
| 13 | `Abandon` | `api:Abandon` 13 |
| 13 | `RepeatEach` | `param:RepeatEach.RepeatOptionalForEachPlayer` 3, `param:RepeatEach.NextTurnForEachPlayer` 2, `param:RepeatEach.ChooseOrder:targeted` 1 |
| 12 | `(token-param)` | `token-param:Token.AttachedTo` 2, `token-param:Token.RememberSource` 2, `token-param:Token.TokenToughness` 2 |
| 12 | `Play` | `param:Play.Valid` 3, `param:Play.WithTotalCMC` 3, `param:Play.ValidSA` 2 |
| 12 | `PutSticker` | `api:PutSticker` 12 |
| 11 | `(choose)` | `choose:spell-reader` 6, `choose:defined` 2, `choose:color-shape` 1 |
| 11 | `(prompt)` | `prompt:after-changezone` 4, `prompt:after-sacrifice` 3, `prompt:after-copypermanent` 1 |
| 10 | `(mana-cost)` | `mana-cost:CollectEvidence<3>` 1, `mana-cost:Exile<1/Creature>` 1, `mana-cost:Forage` 1 |
| 10 | `(trigger-mana)` | `trigger-mana:unread` 3, `trigger-mana:effect` 2, `trigger-mana:param:ManaReflected.SubAbility` 1 |

## Keyword lines (`K:`)

18627 `K:` lines on 14633 faces; 6535 have a spec parser, 6375 of those parse completely. Informational: these never veto a face or count toward the automated totals.

| Lines | Parsed | Keyword | Parser reasons |
|---:|---:|---|---|
| 1269 | 1269 | `Enchant` |  |
| 656 | 655 | `Equip` | `keyword:Equip.selector` 1 |
| 479 | 463 | `etbCounter` | `keyword:etbCounter.count` 15, `keyword:etbCounter.type` 1 |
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
| 35 | 35 | `Rebound` |  |
| 33 | 32 | `Escape` | `keyword:Escape.escape:exileAmount` 1 |
| 32 | 32 | `Saddle` |  |
| 31 | 31 | `Megamorph` |  |
| 30 | 30 | `Ascend` |  |
| 28 | 15 | `Backup` | `keyword:Backup.grant` 11, `keyword:Backup.grants:staticAbilities.CombatDamageToughness` 1, `keyword:Backup.repeat:CopyPermanent.Defined` 1, `keyword:Backup.trigger:remembered` 1 |
| 28 | 18 | `Overload` | `keyword:Overload.api:Animate` 4, `keyword:Overload.api:CopyPermanent` 1, `keyword:Overload.api:Counter` 1, `keyword:Overload.api:Discard` 1 |
| 27 | 27 | `Sneak` |  |
| 27 | 27 | `Soulshift` |  |
| 26 | 22 | `Firebending` | `keyword:Firebending.amount` 4 |
| 25 | 25 | `Exploit` |  |
| 25 | 25 | `Soulbond` |  |
| 24 | 21 | `Craft` | `keyword:Craft.material:none` 1, `keyword:Craft.selector:Permanent.Other+nonLand+hasAbility Activated` 1, `keyword:Craft.selector:Permanent.Other+withSharedCardType` 1 |
| 24 | 23 | `Devour` | `keyword:Devour.count` 1 |
| 23 | 22 | `Bloodthirst` | `keyword:Bloodthirst.amount` 1 |
| 22 | 22 | `Bargain` |  |
| 21 | 20 | `Reconfigure` | `keyword:Reconfigure.cost` 1 |
| 21 | 21 | `Spree` |  |
| 19 | 19 | `Living Weapon` |  |
| 19 | 19 | `Multikicker` |  |
| 17 | 17 | `Miracle` |  |
| 16 | 16 | `Fabricate` |  |
| 16 | 15 | `Mayhem` | `keyword:Mayhem.field:cost` 1 |
| 15 | 15 | `Awaken` |  |
| 15 | 15 | `Mobilize` |  |
| 15 | 15 | `Umbra armor` |  |
| 14 | 14 | `Annihilator` |  |
| 14 | 14 | `Dredge` |  |
| 12 | 12 | `Harmonize` |  |
| 12 | 12 | `Outlast` |  |
| 10 | 10 | `Prowl` |  |
| 7 | 7 | `Tiered` |  |
| 5 | 5 | `Prevent all damage that would be dealt to CARDNAME.` |  |
| 5 | 5 | `Undaunted` |  |
| 3 | 3 | `Prevent all combat damage that would be dealt to CARDNAME.` |  |
| 2 | 0 | `MustBeBlockedByAll` | `keyword:MustBeBlockedBy.selector` 2 |
| 1 | 1 | `Prevent all combat damage that would be dealt to and dealt by CARDNAME.` |  |

11975 further `K:` lines (175 keyword names) have no spec parser yet.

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

