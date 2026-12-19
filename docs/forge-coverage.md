Generated 2026-12-19 from commander-rules c16ca65b3 (FORGE_COVERAGE_SHA) against the Forge cardsfolder. Regenerate with FORGE_CARDSFOLDER, FORGE_COVERAGE_SHA and FORGE_COVERAGE_OUT=docs/forge-coverage.md set, running forge_coverage_test.

## Totals

- Fully automated (no blocking reason; includes faces with nothing to do): 29519 (83.2%)
- Partly automated (something automated, something blocked): 1554 (4.4%)
- Manual (nothing automated, something blocked): 4398 (12.4%)
- Files: 34482, faces: 35471
- Faces with anything automated: 28686 (80.9%)
- Faces with no abilities, statics or replacements: 2384 (6.7%)
- Faces with abilities, all automated: 27135 (76.5%)
- Faces vetoed by a static or replacement: 936 (2.6%)
- Abilities supported: 31258 / 37214 (84.0%)
- Spell abilities (SP$) supported: 6389 / 7774 (82.2%)

## Top 25 refusal reasons by card face

Every blocking reason counted once per face, whether or not it is the only one. These drive the next slices.

| Faces | Reason |
|---:|---|
| 158 | `trigger:ChaosEnsues` |
| 124 | `duration:Perpetual` |
| 84 | `trigger:SetInMotion` |
| 68 | `makecard:name` |
| 58 | `api:Bookkeeping` |
| 58 | `trigger:PlaneswalkedTo` |
| 48 | `replacement:remembered` |
| 45 | `trigger:CrankContraption` |
| 44 | `trigger:remembered` |
| 42 | `trigger:Specializes` |
| 41 | `param:MakeCard.DefinedName` |
| 40 | `valid:Player` |
| 39 | `api:Draft` |
| 35 | `param:ChangeZone.DefinedPlayer` |
| 35 | `static-param:Continuous.AddTrigger` |
| 34 | `api:PutSticker` |
| 33 | `param:ChangeZone.Hidden` |
| 32 | `trigger:Mutates` |
| 31 | `defined:ChosenCard` |
| 30 | `targets:none` |
| 29 | `trigger-param:Phase.IsPresent` |
| 28 | `trigger-param:Phase.CheckSVar` |
| 27 | `static-param:Continuous.IsPresent` |
| 26 | `param:ChangeZone.ChangeType` |
| 25 | `static-param:Continuous.EffectZone` |

## Sole blockers

3609 faces have exactly one blocking reason (fixing it automates the face); 2343 have two or more. A reason is counted once per face. Counts only, no card names.

### Top 40: Spells (SP$ abilities)

| Faces | Reason |
|---:|---|
| 11 | `choose:spell-reader` |
| 7 | `api:AssembleContraption` |
| 7 | `duration:Perpetual` |
| 7 | `param:TgtZone` |
| 7 | `valid:Remembered` |
| 6 | `api:Bookkeeping` |
| 6 | `prompt:after-changezone` |
| 6 | `targets:many` |
| 6 | `unless:payer:TargetedController` |
| 5 | `api:AssignGroup` |
| 5 | `replacement:DamageDone` |
| 5 | `static:keyword` |
| 5 | `valid:Teamwork` |
| 4 | `api:Airbend` |
| 4 | `api:BecomesBlocked` |
| 4 | `condition:after-changezone` |
| 4 | `count:Revealed` |
| 4 | `defined:Sacrificed` |
| 4 | `param:Branch.BranchConditionSVar` |
| 4 | `param:HiddenKeywords` |
| 4 | `param:Pump.ReplaceDyingDefined` |
| 4 | `repeat:until.spliced-pass` |
| 4 | `token-param:Condition` |
| 4 | `valid:cmcEQX` |
| 3 | `api:Balance` |
| 3 | `api:BidLife` |
| 3 | `api:VillainousChoice` |
| 3 | `count:Bargained` |
| 3 | `count:RevealedCards` |
| 3 | `count:ValidGraveyard,Exile` |
| 3 | `expr:Dig.DigNum` |
| 3 | `expr:Token.TokenAmount` |
| 3 | `param:AtEOT` |
| 3 | `param:ChangeZone.AtEOT` |
| 3 | `param:ChangeZone.CheckSVar` |
| 3 | `param:ChangeZone.DefinedPlayer` |
| 3 | `param:ChangeZone.NonBasicSpell` |
| 3 | `param:ChangeZone.RememberChanged` |
| 3 | `param:ChangeZone.SameNameAsEach` |
| 3 | `param:ChangeZone.TargetsWithSameCreatureType` |

### Top 40: Activated abilities and triggers (A: non-SP, T:)

| Faces | Reason |
|---:|---|
| 82 | `trigger:SetInMotion` |
| 58 | `trigger:ChaosEnsues` |
| 45 | `trigger:CrankContraption` |
| 39 | `trigger:Specializes` |
| 32 | `trigger:Mutates` |
| 23 | `api:Draft` |
| 14 | `trigger:PlaneswalkedTo` |
| 12 | `api:AssembleContraption` |
| 11 | `api:Abandon` |
| 11 | `api:PutSticker` |
| 11 | `param:SubAbility` |
| 11 | `trigger:endsEffect.mayPlay` |
| 10 | `api:OpenAttraction` |
| 10 | `trigger-param:Phase.CheckSVar` |
| 9 | `defined:Counter.TriggeredSourceSA` |
| 9 | `trigger-param:ChangesZone.CheckSVar` |
| 9 | `trigger:DayTimeChanges` |
| 8 | `api:Airbend` |
| 8 | `defined:DealDamage.TriggeredDefender.Opponent & Valid Planeswalker.TriggeredDefender` |
| 8 | `defined:Enchanted` |
| 8 | `param:AtEOT` |
| 8 | `valid:cmcEQX` |
| 7 | `api:Meld` |
| 7 | `api:VillainousChoice` |
| 7 | `defined:Animate.TriggeredCardLKICopy` |
| 7 | `defined:TriggeredAttackerLKICopy` |
| 7 | `expr:Token.TokenAmount` |
| 7 | `param:ChangeZone.StaticEffect` |
| 7 | `param:CopyPermanent.RememberTokens` |
| 7 | `trigger-param:Attacks.Attacked` |
| 7 | `trigger-param:Discarded.ValidCause` |
| 7 | `trigger:FacesDilemma` |
| 7 | `zone:ChangeZone.Origin.Exile` |
| 6 | `api:Heist` |
| 6 | `defined:Pump.TriggeredAttackers` |
| 6 | `grants:Replacements` |
| 6 | `param:ChangeZone.AttachedTo` |
| 6 | `replacement:prevent:ValidTarget` |
| 6 | `static:mode.Continuous` |
| 6 | `trigger-param:SpellCast.ValidSA` |

### Top 40: Statics and replacements (whole face vetoed)

| Faces | Reason |
|---:|---|
| 8 | `replacement:Moved.PayBeforeETB` |
| 7 | `replacement:Moved.DBExile` |
| 6 | `replacement:DamageDone.Counters` |
| 6 | `replacement:Untap` |
| 6 | `static:AlternativeCost:count:PlayerCountOpponents` |
| 6 | `static:CantPlayLand` |
| 6 | `static:ReduceCost:amount:X` |
| 6 | `static:ReduceCost:cond:Relative` |
| 5 | `replacement:DamageDone.DmgTwice` |
| 5 | `replacement:Moved.Prevent` |
| 5 | `static-param:Continuous.AddAbility.DealDamage` |
| 5 | `static-param:Continuous.CharacteristicDefining` |
| 5 | `static:AlternativeCost` |
| 5 | `static:CantAttack` |
| 5 | `static:MayLookAt:maylookat:zone.Hand` |
| 5 | `static:MayPlay:mayplay:valid-sa` |
| 4 | `count:AffectedX` |
| 4 | `keyword:Protection` |
| 4 | `replacement:DamageDone.Prevent` |
| 4 | `replacement:LoseMana.ConvertMana` |
| 4 | `replacement:Moved.SurpriseETB` |
| 4 | `static-param:Continuous.AddReplacementEffect` |
| 4 | `static:CanBlockIfShadow` |
| 4 | `static:CantBlockBy` |
| 3 | `replacement:CreateToken.DBCopy` |
| 3 | `replacement:GainLife.RLoseLife` |
| 3 | `replacement:Moved.DBReveal` |
| 3 | `replacement:Moved.ETBTapped` |
| 3 | `replacement:Moved.Exile` |
| 3 | `replacement:Moved.PayLife` |
| 3 | `replacement:TurnFaceUp.AddCounters` |
| 3 | `static-param:Continuous.AddStaticAbility` |
| 3 | `static:ActivateAbilityAsIfHaste` |
| 3 | `static:Activations` |
| 3 | `static:AttackRequirement` |
| 3 | `static:CantBeCast:param:Caster` |
| 3 | `static:CantPayLife` |
| 3 | `static:ManaRestriction` |
| 3 | `static:MayPlay:mayplay:look-at` |
| 3 | `static:MustAttack` |

### Sole blockers grouped by effect API

Spells, abilities, triggers and statics combined; grouped by the API named in the reason.

| Faces | API | Reasons |
|---:|---|---|
| 439 | `(trigger)` | `trigger:SetInMotion` 82, `trigger:ChaosEnsues` 58, `trigger:CrankContraption` 45 |
| 283 | `(replacement)` | `replacement:DamageDone` 9, `replacement:Moved.DBExile` 9, `replacement:prevent:ValidTarget` 9 |
| 270 | `(defined)` | `defined:Counter.TriggeredSourceSA` 9, `defined:DealDamage.TriggeredDefender.Opponent & Valid Planeswalker.TriggeredDefender` 8, `defined:Enchanted` 8 |
| 265 | `(static)` | `static:mode.CantBeActivated` 8, `static:mode.CantRegenerate` 7, `static:mode.Continuous` 7 |
| 264 | `(valid)` | `valid:cmcEQX` 12, `valid:Remembered` 8, `valid:Player` 5 |
| 187 | `(trigger-param)` | `trigger-param:Phase.CheckSVar` 10, `trigger-param:ChangesZone.CheckSVar` 9, `trigger-param:Attacks.Attacked` 7 |
| 127 | `(count)` | `count:AffectedX` 4, `count:Devoured` 4, `count:Random` 4 |
| 124 | `ChangeZone` | `param:ChangeZone.StaticEffect` 9, `param:ChangeZone.AttachedTo` 8, `param:ChangeZone.DefinedPlayer` 8 |
| 102 | `(trigger-valid)` | `trigger-valid:Card.Self+bargained` 6, `trigger-valid:ValidSource.Spell.Aura` 5, `trigger-valid:Creature.IsGoaded` 4 |
| 65 | `(expr)` | `expr:Token.TokenAmount` 10, `expr:Dig.DigNum` 5, `expr:DealDamage.NumDmg` 4 |
| 65 | `(zone)` | `zone:ChangeZone.Origin.Exile` 9, `zone:ChangeZone.Origin.Graveyard,Exile` 5, `zone:ChangeZoneAll.Origin.Graveyard,Exile` 5 |
| 61 | `(keyword)` | `keyword:Protection` 4, `keyword:Equip:2` 3, `keyword:Crew:2` 2 |
| 59 | `(repeat)` | `repeat:until.spliced-pass` 5, `repeat:ChooseCard.Choices` 4, `repeat:LoseLife.LifeAmount.expr` 4 |
| 53 | `(unless)` | `unless:payer:TargetedController` 6, `unless:per-counter` 6, `unless:payer:TriggeredTargetController` 3 |
| 46 | `(trigger-cost)` | `trigger-cost:Forage` 4, `trigger-cost:Discard<0/Hand>` 3, `trigger-cost:X R` 3 |
| 44 | `(pump-param)` | `pump-param:KW.Suspend` 6, `pump-param:KW.HIDDEN CARDNAME can't attack.` 3, `pump-param:KW.Battle cry` 2 |
| 43 | `(condition)` | `condition:after-changezone` 8, `condition:Optional` 5, `condition:after-putcounter` 4 |
| 41 | `Effect` | `param:Effect.ForgetOnCast.shape` 5, `param:Effect.SetChosenNumber.reader` 5, `param:Effect.EffectOwner` 4 |
| 37 | `Pump` | `param:Pump.CanBlockAmount` 5, `param:Pump.ReplaceDyingDefined` 4, `param:Pump.CanBlockAny` 2 |
| 34 | `(static-param)` | `static-param:Continuous.AddAbility.DealDamage` 5, `static-param:Continuous.CharacteristicDefining` 5, `static-param:Continuous.AddReplacementEffect` 4 |
| 30 | `Dig` | `param:Dig.RememberRevealed` 4, `param:Dig.Choser` 3, `param:Dig.PrimaryPrompt` 3 |
| 29 | `(token-param)` | `token-param:Condition` 4, `token-param:RememberOriginalTokens` 4, `token-param:ValidTgts` 3 |
| 27 | `DealDamage` | `param:DealDamage.DamageSource` 5, `param:DealDamage.Radiance` 3, `param:DealDamage.AlternateCost` 2 |
| 25 | `Draft` | `api:Draft` 25 |
| 24 | `CopyPermanent` | `param:CopyPermanent.RememberTokens` 7, `param:CopyPermanent.AtEOTTrig` 4, `param:CopyPermanent.AddColors` 2 |
| 24 | `Draw` | `param:Draw.RememberDrawn` 7, `param:Draw.Forecast` 2, `param:Draw.NonBasicSpell` 2 |
| 23 | `ChangeZoneAll` | `param:ChangeZoneAll.ExileFaceDown` 6, `param:ChangeZoneAll.ForgetChanged` 3, `param:ChangeZoneAll.ForgetOtherRemembered` 3 |
| 22 | `(grants)` | `grants:Replacements` 7, `grants:Abilities.mana` 6, `grants:staticAbilities` 3 |
| 22 | `CopySpellAbility` | `param:CopySpellAbility.NonLegendary` 5, `param:CopySpellAbility.RememberNewCard` 4, `param:CopySpellAbility.Controller` 2 |
| 20 | `(targets)` | `targets:many` 9, `targets:ChangeZoneAll` 4, `targets:none` 3 |
| 20 | `Play` | `param:Play.Valid` 3, `param:Play.AllowRepeats` 2, `param:Play.ImprintPlayed` 2 |
| 19 | `(prompt)` | `prompt:after-changezone` 9, `prompt:after-destroy` 2, `prompt:after-discard` 2 |
| 19 | `AssembleContraption` | `api:AssembleContraption` 19 |
| 19 | `PutCounter` | `param:PutCounter.RememberAmount` 3, `param:PutCounter.ConditionPresent2` 2, `param:PutCounter.RemovePhase` 2 |
| 18 | `Destroy` | `param:Destroy.RememberLKI` 4, `param:Destroy.CheckSVar` 3, `param:Destroy.Condition` 2 |
| 15 | `(choose)` | `choose:spell-reader` 11, `choose:color-shape` 1, `choose:name-excludechosen` 1 |
| 14 | `Sacrifice` | `param:Sacrifice.ChangeNum` 5, `param:Sacrifice.ConditionNotPresent` 2, `param:Sacrifice.Destroy` 2 |
| 13 | `(duration)` | `duration:Perpetual` 11, `duration:Debuff.Permanent` 1, `duration:UntilEndOfCombatYourNextTurn` 1 |
| 12 | `(delayed)` | `delayed:ability-line` 4, `delayed:RememberObjects.TriggeredCard` 2, `delayed:ChangesZone.Origin` 1 |
| 12 | `(mana-cost)` | `mana-cost:AddCounter<0/LOYALTY>` 1, `mana-cost:CollectEvidence<3>` 1, `mana-cost:Exile<1/Creature>` 1 |

## Keyword lines (`K:`)

18642 `K:` lines on 14633 faces; 5990 have a spec parser, 5813 of those parse completely. Informational: these never veto a face or count toward the automated totals.

| Lines | Parsed | Keyword | Parser reasons |
|---:|---:|---|---|
| 1269 | 1268 | `Enchant` | `keyword:Enchant.selector` 1 |
| 656 | 639 | `Equip` | `keyword:Equip.cost` 9, `keyword:Equip.reducecost` 7, `keyword:Equip.selector` 1 |
| 479 | 462 | `etbCounter` | `keyword:etbCounter.count` 15, `keyword:etbCounter.condition` 1, `keyword:etbCounter.type` 1 |
| 430 | 233 | `ETBReplacement` | `keyword:ETBReplacement.variant` 33, `keyword:ETBReplacement.counter` 9, `keyword:ETBReplacement.etbcopy:param:AddTriggers` 8, `keyword:ETBReplacement.etbcopy:param:Clone.AddTriggers` 8 |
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
| 28 | 14 | `Overload` | `keyword:Overload.api:Animate` 4, `keyword:Overload.param:PumpAll.RememberPumped` 2, `keyword:Overload.param:PutCounterAll.RememberPut` 2, `keyword:Overload.api:CopyPermanent` 1 |
| 25 | 25 | `Exploit` |  |
| 25 | 25 | `Soulbond` |  |
| 24 | 23 | `Devour` | `keyword:Devour.count` 1 |
| 22 | 22 | `Bargain` |  |
| 21 | 20 | `Reconfigure` | `keyword:Reconfigure.cost` 1 |
| 21 | 21 | `Spree` |  |
| 19 | 19 | `Multikicker` |  |
| 17 | 17 | `Miracle` |  |
| 16 | 16 | `Fabricate` |  |
| 15 | 15 | `Awaken` |  |
| 15 | 14 | `Mobilize` | `keyword:Mobilize.amount` 1 |
| 14 | 14 | `Dredge` |  |
| 10 | 10 | `Prowl` |  |
| 7 | 7 | `Tiered` |  |
| 5 | 5 | `Undaunted` |  |

12535 further `K:` lines (194 keyword names) have no spec parser yet.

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

