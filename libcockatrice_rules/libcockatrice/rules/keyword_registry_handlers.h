// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_KEYWORD_REGISTRY_HANDLERS_H
#define COCKATRICE_RULES_KEYWORD_REGISTRY_HANDLERS_H

// Internal declarations linking CardScript's expanders and script_support's diagnosers into KeywordRegistry.
// Include only from card_script.cpp, script_support.cpp, and keyword_registry.cpp.

class QString;

namespace rules
{

struct CardScript;
struct KeywordLine;

namespace detail
{

// Expansion passes (defined in card_script.cpp).
void expandEvoke(CardScript &script, const QString &text);
void expandStoredChosenAmount(CardScript &script, const QString &text);
void expandSpectacle(CardScript &script, const QString &text);
void expandEmerge(CardScript &script, const QString &text);
void expandMutate(CardScript &script, const QString &text);
void expandBeginPhaseOptional(CardScript &script, const QString &text);
void expandBlitz(CardScript &script, const QString &text);
void expandDash(CardScript &script, const QString &text);
void expandImpending(CardScript &script, const QString &text);
void expandBestow(CardScript &script, const QString &text);
void expandWarp(CardScript &script, const QString &text);
void expandPrototype(CardScript &script, const QString &text);
void expandOverload(CardScript &script, const QString &text);
void expandAwaken(CardScript &script, const QString &text);
void expandPseudoKicker(CardScript &script, const QString &text);
void expandAnnouncedCost(CardScript &script, const QString &text);
void expandHandExileDiscount(CardScript &script, const QString &text);
void expandEvolve(CardScript &script, const QString &text);
void expandLivingWeapon(CardScript &script, const QString &text);
void expandLivingMetal(CardScript &script, const QString &text);
void expandExploit(CardScript &script, const QString &text);
void expandSoulbond(CardScript &script, const QString &text);
void expandFabricate(CardScript &script, const QString &text);
void expandChampion(CardScript &script, const QString &text);
void expandHandSelfCost(CardScript &script, const QString &text);
void expandSpecialize(CardScript &script, const QString &text);
void expandScavenge(CardScript &script, const QString &text);
void expandGraveTokenCopy(CardScript &script, const QString &text);
void expandEncore(CardScript &script, const QString &text);
void expandNinjutsu(CardScript &script, const QString &text);
void expandCumulativeUpkeep(CardScript &script, const QString &text);
void expandCumulativeUpkeepGrant(CardScript &script, const QString &text);
void expandEcho(CardScript &script, const QString &text);
void expandVanishingFading(CardScript &script, const QString &text);
void expandPersistUndying(CardScript &script, const QString &text);
void expandAfterlife(CardScript &script, const QString &text);
void expandSplitSecond(CardScript &script, const QString &text);
void expandSoulshift(CardScript &script, const QString &text);
void expandRecover(CardScript &script, const QString &text);
void expandStorm(CardScript &script, const QString &text);
void expandReplicate(CardScript &script, const QString &text);
void expandCasualty(CardScript &script, const QString &text);
void expandConspire(CardScript &script, const QString &text);
void expandDemonstrate(CardScript &script, const QString &text);
void expandSquadOffspring(CardScript &script, const QString &text);
void expandReflect(CardScript &script, const QString &text);
void expandGravestorm(CardScript &script, const QString &text);
void expandClass(CardScript &script, const QString &text);
void expandProwess(CardScript &script, const QString &text);
void expandCombatSentence(CardScript &script, const QString &text);
void expandCounterEntry(CardScript &script, const QString &text);
void expandRiot(CardScript &script, const QString &text);
void expandUnleash(CardScript &script, const QString &text);
void expandTribute(CardScript &script, const QString &text);
void expandExalted(CardScript &script, const QString &text);
void expandIngest(CardScript &script, const QString &text);
void expandExtort(CardScript &script, const QString &text);
void expandIncrement(CardScript &script, const QString &text);
void expandBushido(CardScript &script, const QString &text);
void expandRampage(CardScript &script, const QString &text);
void expandHideaway(CardScript &script, const QString &text);
void expandHaunt(CardScript &script, const QString &text);
void expandCipher(CardScript &script, const QString &text);
void expandEpic(CardScript &script, const QString &text);
void expandFlanking(CardScript &script, const QString &text);
void expandProvoke(CardScript &script, const QString &text);
void expandPartnerWith(CardScript &script, const QString &text);
void expandMobilize(CardScript &script, const QString &text);
void expandFirebending(CardScript &script, const QString &text);
void expandRollAdjust(CardScript &script, const QString &text);
void expandAttackTriggers(CardScript &script, const QString &text);
void expandDoubleTeam(CardScript &script, const QString &text);
void expandMyriad(CardScript &script, const QString &text);
void expandEnlist(CardScript &script, const QString &text);
void expandCascade(CardScript &script, const QString &text);
void expandRipple(CardScript &script, const QString &text);
void expandStackCascadeStatics(CardScript &script, const QString &text);
void expandRebound(CardScript &script, const QString &text);
void expandParadigm(CardScript &script, const QString &text);
void expandAmplify(CardScript &script, const QString &text);
void expandSuspend(CardScript &script, const QString &text);
void expandDelayedAbilityLine(CardScript &script, const QString &text);
void expandNameCardLine(CardScript &script, const QString &text);
void expandCopyAddedTrigger(CardScript &script, const QString &text);

// Diagnosis checks (defined in script_support.cpp).
bool diagnoseEnchant(KeywordLine &k);
bool diagnoseEquipShape(KeywordLine &k);
bool diagnoseEquip(KeywordLine &k);
bool diagnoseMorph(KeywordLine &k);
bool diagnoseAltCast(KeywordLine &k);
bool diagnoseETBReplacement(KeywordLine &k);
bool diagnoseEtbOtherCounter(KeywordLine &k);
bool diagnoseEtbPrepared(KeywordLine &k);
bool diagnoseEtbChoose(KeywordLine &k);
bool diagnoseEvoke(KeywordLine &k);
bool diagnoseOverload(KeywordLine &k);
bool diagnoseAwaken(KeywordLine &k);
bool diagnoseExploit(KeywordLine &k);
bool diagnoseFabricate(KeywordLine &k);
bool diagnoseChampion(KeywordLine &k);
bool diagnoseCumulativeUpkeep(KeywordLine &k);
bool diagnoseEcho(KeywordLine &k);
bool diagnoseVanishing(KeywordLine &k);
bool diagnoseAffinity(KeywordLine &k);
bool diagnoseUndaunted(KeywordLine &k);
bool diagnoseConvoke(KeywordLine &k);
bool diagnoseSuspend(KeywordLine &k);
bool diagnoseReconfigure(KeywordLine &k);
bool diagnoseNinjutsu(KeywordLine &k);
bool diagnoseReplicate(KeywordLine &k);
bool diagnoseRepeatedCost(KeywordLine &k);
bool diagnoseAnnouncedCost(KeywordLine &k);
bool diagnoseStorm(KeywordLine &k);
bool diagnoseDemonstrate(KeywordLine &k);
bool diagnoseDevoid(KeywordLine &k);
bool diagnoseMobilize(KeywordLine &k);
bool diagnoseStickerSheet(KeywordLine &k);
bool diagnoseRollAdjust(KeywordLine &k);
bool diagnoseFirebending(KeywordLine &k);
bool diagnosePartnerWith(KeywordLine &k);
bool diagnoseCombatSentence(KeywordLine &k);
bool diagnoseDamageAssignmentSentence(KeywordLine &k);
bool diagnoseProwess(KeywordLine &k);
bool diagnoseExalted(KeywordLine &k);
bool diagnoseEnlist(KeywordLine &k);
bool diagnoseBushido(KeywordLine &k);
bool diagnoseRampage(KeywordLine &k);
bool diagnoseFlanking(KeywordLine &k);
bool diagnoseProvoke(KeywordLine &k);
bool diagnoseStartYourEngines(KeywordLine &k);
bool diagnoseCrew(KeywordLine &k);
bool diagnoseSaddle(KeywordLine &k);
bool diagnoseOutlast(KeywordLine &k);
bool diagnoseWard(KeywordLine &k);
bool diagnoseStation(KeywordLine &k);
bool diagnoseCraft(KeywordLine &k);
bool diagnoseSoulbond(KeywordLine &k);
bool diagnoseRipple(KeywordLine &k);
bool diagnoseCascade(KeywordLine &k);
bool diagnoseRebound(KeywordLine &k);
bool diagnoseParadigm(KeywordLine &k);
bool diagnoseEpic(KeywordLine &k);
bool diagnoseCipher(KeywordLine &k);
bool diagnoseDevour(KeywordLine &k);
bool diagnoseAmplify(KeywordLine &k);
bool diagnoseBackup(KeywordLine &k);
bool diagnoseProtection(KeywordLine &k);
bool diagnoseEtbCounter(KeywordLine &k);
bool diagnoseLevelUp(KeywordLine &k);
bool diagnoseScavenge(KeywordLine &k);
bool diagnoseEmbalm(KeywordLine &k);
bool diagnoseSpecialize(KeywordLine &k);
bool diagnoseClass(KeywordLine &k);
bool diagnoseLandwalk(KeywordLine &k);
bool diagnoseAnnihilator(KeywordLine &k);
bool diagnoseDoubleTeam(KeywordLine &k);
bool diagnoseMyriad(KeywordLine &k);
bool diagnosePersist(KeywordLine &k);
bool diagnoseAfterlife(KeywordLine &k);
bool diagnoseRecover(KeywordLine &k);
bool diagnoseUmbraArmor(KeywordLine &k);
bool diagnoseRiot(KeywordLine &k);
bool diagnoseTribute(KeywordLine &k);
bool diagnoseUnleash(KeywordLine &k);
bool diagnoseHideaway(KeywordLine &k);
bool diagnoseHaunt(KeywordLine &k);
bool diagnoseIngest(KeywordLine &k);
bool diagnoseEvolve(KeywordLine &k);
bool diagnoseBloodthirst(KeywordLine &k);
bool diagnoseModular(KeywordLine &k);
bool diagnoseCastForCost(KeywordLine &k);
bool diagnoseEncore(KeywordLine &k);
bool diagnoseAlternateAdditionalCost(KeywordLine &k);
bool diagnoseMayFlashSac(KeywordLine &k);
bool diagnoseMayFlashCost(KeywordLine &k);
bool diagnoseCompleated(KeywordLine &k);
bool diagnoseCombatText(KeywordLine &k);
bool diagnoseAscend(KeywordLine &k);
bool diagnoseCompanion(KeywordLine &k);
bool diagnoseBargain(KeywordLine &k);
bool diagnoseCasualty(KeywordLine &k);
bool diagnoseTeamwork(KeywordLine &k);
bool diagnoseDredge(KeywordLine &k);
bool diagnoseAssist(KeywordLine &k);
bool diagnoseSpree(KeywordLine &k);

} // namespace detail

} // namespace rules

#endif // COCKATRICE_RULES_KEYWORD_REGISTRY_HANDLERS_H
