Generated 2026-12-20 from commander-rules 9995c4a2a (FORGE_COVERAGE_SHA) against the Forge cardsfolder. Regenerate with FORGE_CARDSFOLDER, FORGE_COVERAGE_SHA and FORGE_COVERAGE_OUT=docs/forge-coverage.md set, running forge_coverage_test.

## Totals

- Fully automated (no blocking reason; includes faces with nothing to do): 30561 (86.2%)
- Partly automated (something automated, something blocked): 1263 (3.6%)
- Manual (nothing automated, something blocked): 3647 (10.3%)
- Files: 34482, faces: 35471
- Faces with anything automated: 29437 (83.0%)
- Faces with no abilities, statics or replacements: 2384 (6.7%)
- Faces with abilities, all automated: 28177 (79.4%)
- Faces vetoed by a static or replacement: 874 (2.5%)
- Abilities supported: 32367 / 37214 (87.0%)
- Spell abilities (SP$) supported: 6676 / 7774 (85.9%)

## Top 25 refusal reasons by card face

Every blocking reason counted once per face, whether or not it is the only one. These drive the next slices.

| Faces | Reason |
|---:|---|
| 158 | `trigger:ChaosEnsues` |
| 124 | `duration:Perpetual` |
| 84 | `trigger:SetInMotion` |
| 68 | `makecard:name` |
| 58 | `trigger:PlaneswalkedTo` |
| 45 | `trigger:CrankContraption` |
| 44 | `trigger:remembered` |
| 42 | `trigger:Specializes` |
| 41 | `param:MakeCard.DefinedName` |
| 41 | `valid:Player` |
| 41 | `zone:ChangeZone.Origin.Exile` |
| 40 | `api:Draft` |
| 34 | `api:PutSticker` |
| 32 | `defined:ChosenCard` |
| 32 | `param:ChangeZone.DefinedPlayer` |
| 32 | `trigger:Mutates` |
| 30 | `targets:none` |
| 26 | `condition:Remembered` |
| 26 | `param:ChangeZone.ChangeType` |
| 25 | `static-param:Continuous.AddTrigger` |
| 25 | `static-param:Continuous.EffectZone` |
| 25 | `zone:Continuous.AffectedZone.Stack` |
| 23 | `static-param:Continuous.Condition` |
| 23 | `zone:ChangeZone.Origin.Graveyard` |
| 21 | `api:OpenAttraction` |

## Sole blockers

3133 faces have exactly one blocking reason (fixing it automates the face); 1777 have two or more. A reason is counted once per face. Counts only, no card names.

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
| 5 | `replacement:DamageDone` |
| 5 | `static:mode.CantBeActivated` |
| 5 | `static:mode.CantRegenerate` |
| 5 | `valid:Teamwork` |
| 5 | `zone:ChangeZone.Shuffle` |
| 4 | `api:Airbend` |
| 4 | `api:BecomesBlocked` |
| 4 | `condition:after-dealdamage` |
| 4 | `defined:Sacrificed` |
| 4 | `param:Branch.BranchConditionSVar` |
| 4 | `param:DealDamage.DamageSource` |
| 4 | `param:TwoPiles.DefinedCards` |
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

### Top 40: Activated abilities and triggers (A: non-SP, T:)

| Faces | Reason |
|---:|---|
| 82 | `trigger:SetInMotion` |
| 65 | `trigger:ChaosEnsues` |
| 45 | `trigger:CrankContraption` |
| 39 | `trigger:Specializes` |
| 32 | `trigger:Mutates` |
| 26 | `api:Draft` |
| 14 | `trigger:PlaneswalkedTo` |
| 12 | `api:AssembleContraption` |
| 11 | `api:Abandon` |
| 11 | `api:PutSticker` |
| 11 | `trigger:endsEffect.mayPlay` |
| 10 | `api:OpenAttraction` |
| 10 | `param:Mana.SubAbility` |
| 8 | `api:Airbend` |
| 8 | `defined:DealDamage.TriggeredDefender.Opponent & Valid Planeswalker.TriggeredDefender` |
| 8 | `defined:Enchanted` |
| 7 | `api:Meld` |
| 7 | `api:VillainousChoice` |
| 7 | `count:ValidHand` |
| 7 | `duration:Perpetual` |
| 7 | `grants:Replacements` |
| 7 | `param:ChangeZone.AttachedTo` |
| 7 | `param:ChangeZone.GainControl` |
| 7 | `param:ChangeZone.StaticEffect` |
| 7 | `param:ChangeZoneAll.ExileFaceDown` |
| 7 | `param:CopyPermanent.RememberTokens` |
| 7 | `param:Pump.PumpZone` |
| 7 | `valid:bargained` |
| 7 | `valid:cmcEQX` |
| 7 | `zone:ChangeZone.Origin.Exile` |
| 6 | `api:Heist` |
| 6 | `condition:Remembered` |
| 6 | `replacement:prevent:ValidTarget` |
| 6 | `static:mode.CantBeActivated` |
| 6 | `static:mode.Continuous` |
| 6 | `trigger-param:SpellCast.ValidSA` |
| 6 | `trigger:remembered` |
| 6 | `unless:per-counter` |
| 5 | `count:CastSA` |
| 5 | `count:PlayerCountPropertyYou` |

### Top 40: Statics and replacements (whole face vetoed)

| Faces | Reason |
|---:|---|
| 12 | `static-param:Continuous.CharacteristicDefining` |
| 8 | `replacement:Moved.PayBeforeETB` |
| 6 | `replacement:DamageDone.Counters` |
| 6 | `replacement:Untap` |
| 6 | `static:AlternativeCost:count:PlayerCountOpponents` |
| 6 | `static:CantPlayLand` |
| 6 | `static:ReduceCost:cond:Relative` |
| 5 | `replacement:DamageDone.DmgTwice` |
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
| 4 | `static-param:Continuous.AddReplacementEffect` |
| 4 | `static:CanBlockIfShadow` |
| 3 | `count:ValidHand` |
| 3 | `replacement:CreateToken.DBCopy` |
| 3 | `replacement:GainLife.RLoseLife` |
| 3 | `replacement:Moved.DBExile` |
| 3 | `replacement:Moved.DBReveal` |
| 3 | `replacement:Moved.ETBTapped` |
| 3 | `replacement:Moved.Exile` |
| 3 | `replacement:Moved.PayLife` |
| 3 | `replacement:TurnFaceUp.AddCounters` |
| 3 | `static-param:Continuous.AddStaticAbility` |
| 3 | `static:ActivateAbilityAsIfHaste` |
| 3 | `static:Activations` |
| 3 | `static:AttackRequirement` |
| 3 | `static:CanAttackIfHaste` |
| 3 | `static:CantBeCast:param:CantBeCast.Caster` |
| 3 | `static:CantBlockBy` |
| 3 | `static:CantPayLife` |
| 3 | `static:ManaRestriction` |
| 3 | `static:MayPlay:mayplay:look-at` |
| 3 | `static:MustAttack` |

### Sole blockers grouped by effect API

Spells, abilities, triggers and statics combined; grouped by the API named in the reason.

| Faces | API | Reasons |
|---:|---|---|
| 386 | `(trigger)` | `trigger:SetInMotion` 82, `trigger:ChaosEnsues` 65, `trigger:CrankContraption` 45 |
| 302 | `(valid)` | `valid:cmcEQX` 11, `valid:Player` 7, `valid:bargained` 7 |
| 286 | `(replacement)` | `replacement:DamageDone` 10, `replacement:prevent:ValidTarget` 9, `replacement:Moved.PayBeforeETB` 8 |
| 270 | `(static)` | `static:mode.CantBeActivated` 11, `static:mode.CantRegenerate` 10, `static:mode.Continuous` 7 |
| 120 | `(count)` | `count:ValidHand` 15, `count:PlayerCountPropertyYou` 6, `count:CastSA` 5 |
| 116 | `(trigger-param)` | `trigger-param:SpellCast.ValidSA` 6, `trigger-param:ChangesZone.CheckOnTriggeredCard` 5, `trigger-param:Attacks.FirstCombat` 4 |
| 112 | `(defined)` | `defined:DealDamage.TriggeredDefender.Opponent & Valid Planeswalker.TriggeredDefender` 8, `defined:Enchanted` 8, `defined:Sacrificed` 6 |
| 108 | `ChangeZone` | `param:ChangeZone.StaticEffect` 10, `param:ChangeZone.AttachedTo` 9, `param:ChangeZone.DefinedPlayer` 8 |
| 75 | `(repeat)` | `repeat:until.spliced-pass` 9, `repeat:ChooseCard.Choices` 5, `repeat:DealDamage.NumDmg.expr` 4 |
| 63 | `(keyword)` | `keyword:Protection` 4, `keyword:Debuff.Indestructible` 3, `keyword:Equip:2` 3 |
| 58 | `(trigger-valid)` | `trigger-valid:ValidSource.Spell.Aura` 5, `trigger-valid:Card.Adventure` 3, `trigger-valid:Card.EffectSource` 2 |
| 55 | `(zone)` | `zone:ChangeZone.Shuffle` 10, `zone:ChangeZone.Origin.Exile` 9, `zone:ChangeZone.Destination.Library` 5 |
| 54 | `(unless)` | `unless:payer:TargetedController` 7, `unless:per-counter` 6, `unless:payer:TriggeredTargetController` 3 |
| 49 | `(condition)` | `condition:after-changezone` 9, `condition:Remembered` 6, `condition:after-dealdamage` 5 |
| 47 | `(trigger-cost)` | `trigger-cost:Forage` 4, `trigger-cost:Discard<0/Hand>` 3, `trigger-cost:ExileFromGrave<1/CARDNAME>` 3 |
| 41 | `(static-param)` | `static-param:Continuous.CharacteristicDefining` 12, `static-param:Continuous.AddAbility.DealDamage` 5, `static-param:Continuous.AddReplacementEffect` 4 |
| 36 | `Effect` | `param:Effect.SetChosenNumber.reader` 6, `param:Effect.EffectOwner` 5, `param:Effect.ForgetOnCast.shape` 5 |
| 35 | `(expr)` | `expr:Dig.DigNum` 6, `expr:DealDamage.NumDmg` 4, `expr:ChangeZone.ChangeNum` 3 |
| 29 | `Draft` | `api:Draft` 29 |
| 28 | `Pump` | `param:Pump.PumpZone` 7, `param:Pump.CanBlockAmount` 5, `param:Pump.Radiance` 3 |
| 26 | `(grants)` | `grants:Replacements` 8, `grants:Abilities.mana` 6, `grants:staticAbilities` 3 |
| 26 | `Animate` | `param:Animate.TgtZone` 11, `param:Animate.Optional` 4, `param:Animate.RemoveAllAbilities+grants` 4 |
| 25 | `(prompt)` | `prompt:after-changezone` 12, `prompt:after-discard` 4, `prompt:after-destroy` 2 |
| 24 | `CopyPermanent` | `param:CopyPermanent.RememberTokens` 7, `param:CopyPermanent.AtEOTTrig` 4, `param:CopyPermanent.AtEOT` 3 |
| 24 | `CopySpellAbility` | `param:CopySpellAbility.Controller` 6, `param:CopySpellAbility.NonLegendary` 5, `param:CopySpellAbility.RememberNewCard` 5 |
| 20 | `DealDamage` | `param:DealDamage.DamageSource` 8, `param:DealDamage.Radiance` 3, `param:DealDamage.TargetsWithDefinedController` 2 |
| 20 | `Play` | `param:Play.AllowRepeats` 3, `param:Play.Valid` 3, `param:Play.ManaConversion` 2 |
| 19 | `(choose)` | `choose:spell-reader` 14, `choose:type-Land` 2, `choose:color-shape` 1 |
| 19 | `(duration)` | `duration:Perpetual` 14, `duration:Debuff.Permanent` 2, `duration:End of Turn` 1 |
| 19 | `(targets)` | `targets:ChangeZoneAll` 7, `targets:many` 4, `targets:none` 3 |
| 19 | `AssembleContraption` | `api:AssembleContraption` 19 |
| 18 | `Mana` | `param:Mana.SubAbility` 10, `param:Mana.ActivationZone` 3, `param:Mana.CombatMana` 2 |
| 17 | `ChangeZoneAll` | `param:ChangeZoneAll.ExileFaceDown` 8, `param:ChangeZoneAll.Shuffle` 4, `param:ChangeZoneAll.StaticEffect` 2 |
| 16 | `(token-param)` | `token-param:Token.RememberOriginalTokens` 4, `token-param:Token.ValidTgts` 3, `token-param:Token.RememberSource` 2 |
| 16 | `Dig` | `param:Dig.ExileWithCounters` 3, `param:Dig.WithTotalCMC` 3, `param:Dig.DestZone2Optional` 2 |
| 15 | `Draw` | `param:Draw.RememberDrawn` 8, `param:Draw.ManaRestriction` 1, `param:Draw.PlayerTurn` 1 |
| 13 | `(trigger-mana)` | `trigger-mana:unread` 3, `trigger-mana:effect` 2, `trigger-mana:produced:Combo Any` 2 |
| 13 | `ImmediateTrigger` | `param:ImmediateTrigger.RememberSVarAmount` 6, `param:ImmediateTrigger.RememberObjects` 2, `param:ImmediateTrigger.Secondary` 2 |
| 13 | `Sacrifice` | `param:Sacrifice.ChangeNum` 5, `param:Sacrifice.Destroy` 2, `param:Sacrifice.Mode` 2 |
| 12 | `(mana-cost)` | `mana-cost:AddCounter<0/LOYALTY>` 1, `mana-cost:CollectEvidence<3>` 1, `mana-cost:Exile<1/Creature>` 1 |

## Keyword lines (`K:`)

18642 `K:` lines on 14633 faces; 6097 have a spec parser, 5901 of those parse completely. Informational: these never veto a face or count toward the automated totals.

| Lines | Parsed | Keyword | Parser reasons |
|---:|---:|---|---|
| 1269 | 1268 | `Enchant` | `keyword:Enchant.selector` 1 |
| 656 | 639 | `Equip` | `keyword:Equip.cost` 9, `keyword:Equip.reducecost` 7, `keyword:Equip.selector` 1 |
| 479 | 461 | `etbCounter` | `keyword:etbCounter.count` 16, `keyword:etbCounter.condition` 1, `keyword:etbCounter.type` 1 |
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
| 28 | 16 | `Overload` | `keyword:Overload.api:Animate` 4, `keyword:Overload.param:PutCounterAll.RememberPut` 2, `keyword:Overload.api:CopyPermanent` 1, `keyword:Overload.api:Counter` 1 |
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

