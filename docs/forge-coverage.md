Generated 2026-12-18 from commander-rules 547451497 (FORGE_COVERAGE_SHA) against the Forge cardsfolder. Regenerate with FORGE_CARDSFOLDER, FORGE_COVERAGE_SHA and FORGE_COVERAGE_OUT=docs/forge-coverage.md set, running forge_coverage_test.

## Totals

- Fully automated (no blocking reason; includes faces with nothing to do): 28777 (81.1%)
- Partly automated (something automated, something blocked): 1694 (4.8%)
- Manual (nothing automated, something blocked): 5000 (14.1%)
- Files: 34482, faces: 35471
- Faces with anything automated: 28081 (79.2%)
- Faces with no abilities, statics or replacements: 2384 (6.7%)
- Faces with abilities, all automated: 26393 (74.4%)
- Faces vetoed by a static or replacement: 1135 (3.2%)
- Abilities supported: 30550 / 37214 (82.1%)
- Spell abilities (SP$) supported: 6212 / 7774 (79.9%)

## Top 25 refusal reasons by card face

Every blocking reason counted once per face, whether or not it is the only one. These drive the next slices.

| Faces | Reason |
|---:|---|
| 158 | `trigger:ChaosEnsues` |
| 124 | `duration:Perpetual` |
| 85 | `replacement:remembered` |
| 84 | `trigger:SetInMotion` |
| 67 | `makecard:name` |
| 58 | `api:Bookkeeping` |
| 58 | `param:ChangeZone.DefinedPlayer` |
| 58 | `trigger:PlaneswalkedTo` |
| 54 | `static:mode.Continuous` |
| 54 | `targets:none` |
| 49 | `param:ChangeZone.ChangeType` |
| 45 | `trigger:CrankContraption` |
| 44 | `trigger:remembered` |
| 44 | `zone:ChangeZone.Origin.Command` |
| 42 | `static-param:Continuous.AddTrigger` |
| 42 | `trigger:Specializes` |
| 42 | `valid:Player` |
| 41 | `param:MakeCard.DefinedName` |
| 40 | `param:ChangeZone.Hidden` |
| 39 | `api:Draft` |
| 37 | `trigger-param:Phase.IsPresent` |
| 37 | `trigger-param:SpellCast.Static` |
| 35 | `static-param:Continuous.EffectZone` |
| 35 | `trigger-param:Phase.CheckSVar` |
| 34 | `api:PutSticker` |

## Sole blockers

3891 faces have exactly one blocking reason (fixing it automates the face); 2803 have two or more. A reason is counted once per face. Counts only, no card names.

### Top 40: Spells (SP$ abilities)

| Faces | Reason |
|---:|---|
| 10 | `choose:spell-reader` |
| 8 | `param:ChangeZone.RememberChanged` |
| 7 | `api:AssembleContraption` |
| 7 | `count:Teamwork` |
| 7 | `duration:Perpetual` |
| 7 | `param:TgtZone` |
| 6 | `api:Bookkeeping` |
| 6 | `defined:ThisTargetedCard` |
| 6 | `prompt:after-changezone` |
| 5 | `api:AssignGroup` |
| 5 | `expr:ChangeZone.ChangeNum` |
| 5 | `param:Dig.WithMayLook` |
| 5 | `static:keyword` |
| 5 | `static:mode.Continuous` |
| 5 | `targets:many` |
| 5 | `unless:payer:TargetedController` |
| 4 | `api:Airbend` |
| 4 | `api:BecomesBlocked` |
| 4 | `count:Exiled` |
| 4 | `count:Revealed` |
| 4 | `defined:Sacrificed` |
| 4 | `dig:optional-confirm` |
| 4 | `param:Branch.BranchConditionSVar` |
| 4 | `param:HiddenKeywords` |
| 4 | `param:Pump.ReplaceDyingDefined` |
| 4 | `repeat:StoreSVar.UnlessPayer` |
| 4 | `token-param:Condition` |
| 4 | `valid:!CastSaSource` |
| 4 | `valid:Remembered` |
| 4 | `valid:Teamwork` |
| 3 | `api:Balance` |
| 3 | `api:BidLife` |
| 3 | `api:VillainousChoice` |
| 3 | `condition:after-changezoneall` |
| 3 | `count:Bargained` |
| 3 | `count:RevealedCards` |
| 3 | `count:TopOfLibraryCMC` |
| 3 | `count:ValidGraveyard,Exile` |
| 3 | `expr:Dig.DigNum` |
| 3 | `expr:Token.TokenAmount` |

### Top 40: Activated abilities and triggers (A: non-SP, T:)

| Faces | Reason |
|---:|---|
| 82 | `trigger:SetInMotion` |
| 49 | `trigger:ChaosEnsues` |
| 45 | `trigger:CrankContraption` |
| 39 | `trigger:Specializes` |
| 32 | `trigger:Mutates` |
| 29 | `static:mode.Continuous` |
| 23 | `api:Draft` |
| 16 | `trigger-param:Phase.CheckSVar` |
| 14 | `trigger:PlaneswalkedTo` |
| 13 | `param:SubAbility` |
| 12 | `api:AssembleContraption` |
| 11 | `api:Abandon` |
| 11 | `api:PutSticker` |
| 10 | `api:OpenAttraction` |
| 9 | `param:ChangeZone.AttachedTo` |
| 9 | `replacement:prevent:ValidTarget` |
| 9 | `trigger-param:ChangesZone.CheckSVar` |
| 9 | `trigger:Attached` |
| 8 | `api:Airbend` |
| 8 | `param:Dig.WithMayLook` |
| 8 | `trigger:DamageAll` |
| 7 | `api:Meld` |
| 7 | `api:VillainousChoice` |
| 7 | `defined:Animate.TriggeredCardLKICopy` |
| 7 | `defined:DealDamage.TriggeredDefender.Opponent & Valid Planeswalker.TriggeredDefender` |
| 7 | `expr:Token.TokenAmount` |
| 7 | `param:AtEOT` |
| 7 | `param:ChangeZone.RememberChanged` |
| 7 | `param:ChangeZone.StaticEffect` |
| 7 | `param:CopyPermanent.RememberTokens` |
| 7 | `trigger-param:Attacks.Attacked` |
| 7 | `trigger-param:Discarded.ValidCause` |
| 7 | `trigger:FacesDilemma` |
| 7 | `valid:cmcEQX` |
| 6 | `defined:Pump.TriggeredAttackers` |
| 6 | `grants:Replacements` |
| 6 | `param:ChangeZone.AtRandom` |
| 6 | `param:ChangeZone.Transformed` |
| 6 | `token-param:CheckSVar` |
| 6 | `trigger-param:SpellCast.ValidSA` |

### Top 40: Statics and replacements (whole face vetoed)

| Faces | Reason |
|---:|---|
| 13 | `zone:Continuous.AffectedZone.All` |
| 11 | `static:Panharmonicon` |
| 10 | `affected:AttachedBy Self` |
| 9 | `static:IgnoreLegendRule` |
| 8 | `replacement:Moved.PayBeforeETB` |
| 8 | `static:CantPutCounter` |
| 8 | `static:ReduceCost:amount:X` |
| 7 | `replacement:CreateToken.TokenReplace` |
| 7 | `replacement:Moved.DBExile` |
| 7 | `static-param:Continuous.AddStaticAbility` |
| 7 | `static:CantPlayLand` |
| 6 | `replacement:DamageDone.Counters` |
| 6 | `replacement:Untap` |
| 5 | `replacement:Counter` |
| 5 | `replacement:DamageDone.DmgTwice` |
| 5 | `replacement:LifeReduced.ReduceLoss` |
| 5 | `replacement:Moved.Prevent` |
| 5 | `static-param:Continuous.AddAbility.DealDamage` |
| 5 | `static-param:Continuous.CharacteristicDefining` |
| 5 | `static:AlternativeCost` |
| 5 | `static:AlternativeCost:count:PlayerCountOpponents` |
| 5 | `static:CantAttack` |
| 5 | `static:CantDraw` |
| 5 | `static:MayPlay:mayplay:valid-sa` |
| 5 | `static:ReduceCost:cond:Relative` |
| 4 | `replacement:DamageDone.Prevent` |
| 4 | `replacement:Moved.LandTapped` |
| 4 | `replacement:Moved.SurpriseETB` |
| 4 | `static-param:Continuous.AddHiddenKeyword` |
| 4 | `static-param:Continuous.AddReplacementEffect` |
| 4 | `static:AlternativeCost:param:StackDescription` |
| 4 | `static:CanBlockIfShadow` |
| 4 | `static:CantBlock` |
| 4 | `static:CantBlockBy` |
| 4 | `static:MayPlay:mayplay:look-at` |
| 3 | `count:AffectedX` |
| 3 | `replacement:BeginPhase` |
| 3 | `replacement:CreateToken.DBCopy` |
| 3 | `replacement:GainLife.RLoseLife` |
| 3 | `replacement:Moved.DBReveal` |

### Sole blockers grouped by effect API

Spells, abilities, triggers and statics combined; grouped by the API named in the reason.

| Faces | API | Reasons |
|---:|---|---|
| 428 | `(trigger)` | `trigger:SetInMotion` 82, `trigger:ChaosEnsues` 49, `trigger:CrankContraption` 45 |
| 329 | `(static)` | `static:mode.Continuous` 34, `static:Panharmonicon` 11, `static:IgnoreLegendRule` 9 |
| 321 | `(valid)` | `valid:cmcEQX` 10, `valid:suspended` 7, `valid:!CastSaSource` 5 |
| 289 | `(replacement)` | `replacement:prevent:ValidTarget` 12, `replacement:Moved.DBExile` 8, `replacement:Moved.PayBeforeETB` 8 |
| 253 | `(defined)` | `defined:Animate.TriggeredCardLKICopy` 7, `defined:DealDamage.TriggeredDefender.Opponent & Valid Planeswalker.TriggeredDefender` 7, `defined:Pump.TriggeredAttackers` 6 |
| 190 | `(trigger-param)` | `trigger-param:Phase.CheckSVar` 16, `trigger-param:ChangesZone.CheckSVar` 9, `trigger-param:Attacks.Attacked` 7 |
| 167 | `ChangeZone` | `param:ChangeZone.RememberChanged` 15, `param:ChangeZone.AttachedTo` 12, `param:ChangeZone.StaticEffect` 9 |
| 159 | `(count)` | `count:Exiled` 9, `count:Teamwork` 7, `count:TopOfLibraryCMC` 5 |
| 110 | `(trigger-valid)` | `trigger-valid:Card.Self+bargained` 6, `trigger-valid:ValidSource.Spell.Aura` 5, `trigger-valid:Creature.IsGoaded` 4 |
| 79 | `(unless)` | `unless:payer:TriggeredSourceSAController` 6, `unless:cost:Return<1/Land.nonLair/non-Lair land>` 5, `unless:payer:TargetedController` 5 |
| 76 | `(expr)` | `expr:Token.TokenAmount` 10, `expr:ChangeZone.ChangeNum` 7, `expr:DealDamage.NumDmg` 5 |
| 68 | `(repeat)` | `repeat:StoreSVar.UnlessPayer` 5, `repeat:ChooseCard.Choices` 4, `repeat:LoseLife.LifeAmount.expr` 4 |
| 67 | `(zone)` | `zone:Continuous.AffectedZone.All` 13, `zone:ChangeZone.Origin.Exile` 5, `zone:ChangeZone.Origin.(none)` 4 |
| 60 | `(trigger-cost)` | `trigger-cost:Forage` 4, `trigger-cost:Discard<0/Hand>` 3, `trigger-cost:X R` 3 |
| 58 | `(keyword)` | `keyword:Enchant:Creature` 3, `keyword:Equip:2` 3, `keyword:Cumulative upkeep:1` 2 |
| 46 | `(static-param)` | `static-param:Continuous.AddStaticAbility` 7, `static-param:Continuous.AddAbility.DealDamage` 5, `static-param:Continuous.CharacteristicDefining` 5 |
| 44 | `Dig` | `param:Dig.WithMayLook` 13, `param:Dig.RememberRevealed` 4, `param:Dig.Choser` 3 |
| 41 | `(token-param)` | `token-param:CheckSVar` 6, `token-param:IsPresent` 5, `token-param:Condition` 4 |
| 40 | `(pump-param)` | `pump-param:KW.HIDDEN CARDNAME can't attack.` 3, `pump-param:KW.Battle cry` 2, `pump-param:KW.CARDNAME can't block.` 2 |
| 39 | `(condition)` | `condition:after-changezone` 6, `condition:after-putcounter` 5, `condition:Optional` 4 |
| 36 | `Pump` | `param:Pump.CanBlockAmount` 5, `param:Pump.ReplaceDyingDefined` 4, `param:Pump.CanBlockAny` 2 |
| 35 | `Effect` | `param:Effect.ForgetOnCast.shape` 5, `param:Effect.EffectOwner` 4, `param:Effect.SetChosenNumber.reader` 4 |
| 34 | `(mana-cost)` | `mana-cost:Discard<1/Card>` 3, `mana-cost:ExileFromGrave<1/Card>` 3, `mana-cost:Discard<0/Hand>` 2 |
| 33 | `Play` | `param:Play.Valid` 6, `param:Play.PlayCost` 5, `param:Play.ValidSA` 5 |
| 32 | `DealDamage` | `param:DealDamage.DamageSource` 5, `param:DealDamage.ExcessDamage` 4, `param:DealDamage.Radiance` 3 |
| 28 | `CopyPermanent` | `param:CopyPermanent.RememberTokens` 7, `param:CopyPermanent.Controller` 5, `param:CopyPermanent.AtEOTTrig` 4 |
| 25 | `Draft` | `api:Draft` 25 |
| 23 | `Draw` | `param:Draw.RememberDrawn` 7, `param:Draw.Forecast` 2, `param:Draw.NonBasicSpell` 2 |
| 22 | `(grants)` | `grants:Replacements` 7, `grants:Abilities.mana` 6, `grants:staticAbilities` 3 |
| 21 | `CopySpellAbility` | `param:CopySpellAbility.NonLegendary` 5, `param:CopySpellAbility.RememberNewCard` 3, `param:CopySpellAbility.Controller` 2 |
| 20 | `(prompt)` | `prompt:after-changezone` 8, `prompt:after-sacrifice` 3, `prompt:after-token` 3 |
| 20 | `(targets)` | `targets:many` 8, `targets:ChangeZoneAll` 4, `targets:none` 4 |
| 19 | `AssembleContraption` | `api:AssembleContraption` 19 |
| 18 | `ChangeZoneAll` | `param:ChangeZoneAll.ExileFaceDown` 6, `param:ChangeZoneAll.Shuffle` 3, `param:ChangeZoneAll.AtEOT` 2 |
| 18 | `Destroy` | `param:Destroy.RememberLKI` 4, `param:Destroy.CheckSVar` 3, `param:Destroy.Condition` 2 |
| 15 | `(trigger-mana)` | `trigger-mana:unread` 3, `trigger-mana:effect` 2, `trigger-mana:param:Produced` 2 |
| 15 | `PutCounter` | `param:PutCounter.ConditionPresent2` 2, `param:PutCounter.RemovePhase` 2, `param:PutCounter.AltChoiceForEach` 1 |
| 14 | `Sacrifice` | `param:Sacrifice.ChangeNum` 5, `param:Sacrifice.ConditionNotPresent` 2, `param:Sacrifice.Destroy` 2 |
| 13 | `SubAbility` | `param:SubAbility` 13 |
| 12 | `(choose)` | `choose:spell-reader` 10, `choose:color-shape` 1, `choose:name-validcards` 1 |

## Keyword lines (`K:`)

18642 `K:` lines on 14633 faces; 5990 have a spec parser, 5811 of those parse completely. Informational: these never veto a face or count toward the automated totals.

| Lines | Parsed | Keyword | Parser reasons |
|---:|---:|---|---|
| 1269 | 1268 | `Enchant` | `keyword:Enchant.selector` 1 |
| 656 | 639 | `Equip` | `keyword:Equip.cost` 9, `keyword:Equip.reducecost` 7, `keyword:Equip.selector` 1 |
| 479 | 460 | `etbCounter` | `keyword:etbCounter.count` 16, `keyword:etbCounter.condition` 2, `keyword:etbCounter.type` 1 |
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

