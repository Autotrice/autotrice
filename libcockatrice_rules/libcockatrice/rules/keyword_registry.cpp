// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#include "keyword_registry.h"

#include "keyword_registry_handlers.h"

namespace rules
{

namespace
{

using K = KeywordKind;

struct KeywordPassSpec
{
    const char *name;
    KeywordExpander expand;
    bool shapeOnly = false;
};

struct KeywordCheckSpec
{
    const char *name;
    KeywordDiagnoser diagnose;
    bool shapeOnly = false;
};

struct EntryOptions
{
    const char *hint = "";
    bool listed = true;
    QList<KeywordExpander> expanders = {};
    QList<KeywordDiagnoser> diagnosers = {};
};

// Execution order of CardScript::parse's keyword passes (ability indices depend on this order).
QList<KeywordPassSpec> passOrder()
{
    return {
        {"Evoke", &detail::expandEvoke},
        {"StoredChosenAmount", &detail::expandStoredChosenAmount, true},
        {"Spectacle", &detail::expandSpectacle},
        {"Emerge", &detail::expandEmerge},
        {"Mutate", &detail::expandMutate},
        {"BeginPhaseOptional", &detail::expandBeginPhaseOptional, true},
        {"Blitz", &detail::expandBlitz},
        {"Dash", &detail::expandDash},
        {"Impending", &detail::expandImpending},
        {"Bestow", &detail::expandBestow},
        {"Warp", &detail::expandWarp},
        {"Prototype", &detail::expandPrototype},
        {"Overload", &detail::expandOverload},
        {"Awaken", &detail::expandAwaken},
        {"PseudoKicker", &detail::expandPseudoKicker, true},
        {"AnnouncedCost", &detail::expandAnnouncedCost},
        {"HandExileDiscount", &detail::expandHandExileDiscount},
        {"Evolve", &detail::expandEvolve},
        {"LivingWeapon", &detail::expandLivingWeapon},
        {"LivingMetal", &detail::expandLivingMetal},
        {"Exploit", &detail::expandExploit},
        {"Soulbond", &detail::expandSoulbond},
        {"Fabricate", &detail::expandFabricate},
        {"Champion", &detail::expandChampion},
        {"HandSelfCost", &detail::expandHandSelfCost},
        {"Specialize", &detail::expandSpecialize},
        {"Scavenge", &detail::expandScavenge},
        {"GraveTokenCopy", &detail::expandGraveTokenCopy},
        {"Encore", &detail::expandEncore},
        {"Ninjutsu", &detail::expandNinjutsu},
        {"CumulativeUpkeep", &detail::expandCumulativeUpkeep},
        {"CumulativeUpkeepGrant", &detail::expandCumulativeUpkeepGrant},
        {"Echo", &detail::expandEcho},
        {"VanishingFading", &detail::expandVanishingFading},
        {"PersistUndying", &detail::expandPersistUndying},
        {"Afterlife", &detail::expandAfterlife},
        {"SplitSecond", &detail::expandSplitSecond},
        {"Soulshift", &detail::expandSoulshift},
        {"Recover", &detail::expandRecover},
        {"Storm", &detail::expandStorm},
        {"Replicate", &detail::expandReplicate},
        {"Casualty", &detail::expandCasualty},
        {"Conspire", &detail::expandConspire},
        {"Demonstrate", &detail::expandDemonstrate},
        {"SquadOffspring", &detail::expandSquadOffspring},
        {"Reflect", &detail::expandReflect},
        {"Gravestorm", &detail::expandGravestorm},
        {"Class", &detail::expandClass},
        {"Prowess", &detail::expandProwess},
        {"CombatSentence", &detail::expandCombatSentence, true},
        {"CounterEntry", &detail::expandCounterEntry},
        {"Riot", &detail::expandRiot},
        {"Unleash", &detail::expandUnleash},
        {"Tribute", &detail::expandTribute},
        {"Exalted", &detail::expandExalted},
        {"Ingest", &detail::expandIngest},
        {"Extort", &detail::expandExtort},
        {"Increment", &detail::expandIncrement},
        {"Bushido", &detail::expandBushido},
        {"Rampage", &detail::expandRampage},
        {"Hideaway", &detail::expandHideaway},
        {"Haunt", &detail::expandHaunt},
        {"Cipher", &detail::expandCipher},
        {"Epic", &detail::expandEpic},
        {"Flanking", &detail::expandFlanking},
        {"Provoke", &detail::expandProvoke},
        {"PartnerWith", &detail::expandPartnerWith},
        {"Mobilize", &detail::expandMobilize},
        {"Firebending", &detail::expandFirebending},
        {"RollAdjust", &detail::expandRollAdjust, true},
        {"AttackTriggers", &detail::expandAttackTriggers},
        {"DoubleTeam", &detail::expandDoubleTeam},
        {"Myriad", &detail::expandMyriad},
        {"Enlist", &detail::expandEnlist},
        {"Cascade", &detail::expandCascade},
        {"Ripple", &detail::expandRipple},
        {"StackCascadeStatics", &detail::expandStackCascadeStatics},
        {"Rebound", &detail::expandRebound},
        {"Paradigm", &detail::expandParadigm},
        {"Amplify", &detail::expandAmplify},
        {"Suspend", &detail::expandSuspend},
        {"DelayedAbilityLine", &detail::expandDelayedAbilityLine, true},
        {"NameCardLine", &detail::expandNameCardLine, true},
        {"CopyAddedTrigger", &detail::expandCopyAddedTrigger, true},
    };
}

// Execution order of checkKeywords' diagnosis arms (the first check that claims a line wins).
QList<KeywordCheckSpec> checkOrder()
{
    return {
        {"Enchant", &detail::diagnoseEnchant},
        {"EquipShape", &detail::diagnoseEquipShape},
        {"Equip", &detail::diagnoseEquip},
        {"Morph", &detail::diagnoseMorph},
        {"AltCast", &detail::diagnoseAltCast, true},
        {"ETBReplacement", &detail::diagnoseETBReplacement},
        {"EtbOtherCounter", &detail::diagnoseEtbOtherCounter, true},
        {"EtbPrepared", &detail::diagnoseEtbPrepared, true},
        {"EtbChoose", &detail::diagnoseEtbChoose, true},
        {"Evoke", &detail::diagnoseEvoke},
        {"Overload", &detail::diagnoseOverload},
        {"Awaken", &detail::diagnoseAwaken},
        {"Exploit", &detail::diagnoseExploit},
        {"Fabricate", &detail::diagnoseFabricate},
        {"Champion", &detail::diagnoseChampion},
        {"CumulativeUpkeep", &detail::diagnoseCumulativeUpkeep},
        {"Echo", &detail::diagnoseEcho},
        {"Vanishing", &detail::diagnoseVanishing},
        {"Affinity", &detail::diagnoseAffinity},
        {"Undaunted", &detail::diagnoseUndaunted},
        {"Convoke", &detail::diagnoseConvoke},
        {"Suspend", &detail::diagnoseSuspend},
        {"Reconfigure", &detail::diagnoseReconfigure},
        {"Ninjutsu", &detail::diagnoseNinjutsu},
        {"Replicate", &detail::diagnoseReplicate},
        {"RepeatedCost", &detail::diagnoseRepeatedCost},
        {"AnnouncedCost", &detail::diagnoseAnnouncedCost},
        {"Storm", &detail::diagnoseStorm},
        {"Demonstrate", &detail::diagnoseDemonstrate},
        {"Devoid", &detail::diagnoseDevoid},
        {"Mobilize", &detail::diagnoseMobilize},
        {"StickerSheet", &detail::diagnoseStickerSheet},
        {"RollAdjust", &detail::diagnoseRollAdjust, true},
        {"Firebending", &detail::diagnoseFirebending},
        {"PartnerWith", &detail::diagnosePartnerWith},
        {"CombatSentence", &detail::diagnoseCombatSentence},
        {"DamageAssignmentSentence", &detail::diagnoseDamageAssignmentSentence, true},
        {"Prowess", &detail::diagnoseProwess},
        {"Exalted", &detail::diagnoseExalted},
        {"Enlist", &detail::diagnoseEnlist},
        {"Bushido", &detail::diagnoseBushido},
        {"Rampage", &detail::diagnoseRampage},
        {"Flanking", &detail::diagnoseFlanking},
        {"Provoke", &detail::diagnoseProvoke},
        {"StartYourEngines", &detail::diagnoseStartYourEngines},
        {"Crew", &detail::diagnoseCrew},
        {"Saddle", &detail::diagnoseSaddle},
        {"Outlast", &detail::diagnoseOutlast},
        {"Ward", &detail::diagnoseWard},
        {"Station", &detail::diagnoseStation},
        {"Craft", &detail::diagnoseCraft},
        {"Soulbond", &detail::diagnoseSoulbond},
        {"Ripple", &detail::diagnoseRipple},
        {"Cascade", &detail::diagnoseCascade},
        {"Rebound", &detail::diagnoseRebound},
        {"Paradigm", &detail::diagnoseParadigm},
        {"Epic", &detail::diagnoseEpic},
        {"Cipher", &detail::diagnoseCipher},
        {"Devour", &detail::diagnoseDevour},
        {"Amplify", &detail::diagnoseAmplify},
        {"Backup", &detail::diagnoseBackup},
        {"Protection", &detail::diagnoseProtection},
        {"EtbCounter", &detail::diagnoseEtbCounter},
        {"LevelUp", &detail::diagnoseLevelUp},
        {"Scavenge", &detail::diagnoseScavenge},
        {"Embalm", &detail::diagnoseEmbalm},
        {"Specialize", &detail::diagnoseSpecialize},
        {"Class", &detail::diagnoseClass},
        {"Landwalk", &detail::diagnoseLandwalk},
        {"Annihilator", &detail::diagnoseAnnihilator},
        {"DoubleTeam", &detail::diagnoseDoubleTeam},
        {"Myriad", &detail::diagnoseMyriad},
        {"Persist", &detail::diagnosePersist},
        {"Afterlife", &detail::diagnoseAfterlife},
        {"Recover", &detail::diagnoseRecover},
        {"UmbraArmor", &detail::diagnoseUmbraArmor},
        {"Riot", &detail::diagnoseRiot},
        {"Tribute", &detail::diagnoseTribute},
        {"Unleash", &detail::diagnoseUnleash},
        {"Hideaway", &detail::diagnoseHideaway},
        {"Haunt", &detail::diagnoseHaunt},
        {"Ingest", &detail::diagnoseIngest},
        {"Evolve", &detail::diagnoseEvolve},
        {"Bloodthirst", &detail::diagnoseBloodthirst},
        {"Modular", &detail::diagnoseModular},
        {"CastForCost", &detail::diagnoseCastForCost},
        {"Encore", &detail::diagnoseEncore},
        {"AlternateAdditionalCost", &detail::diagnoseAlternateAdditionalCost},
        {"MayFlashSac", &detail::diagnoseMayFlashSac},
        {"MayFlashCost", &detail::diagnoseMayFlashCost},
        {"Compleated", &detail::diagnoseCompleated},
        {"CombatText", &detail::diagnoseCombatText, true},
        {"Ascend", &detail::diagnoseAscend},
        {"Companion", &detail::diagnoseCompanion},
        {"Bargain", &detail::diagnoseBargain},
        {"Casualty", &detail::diagnoseCasualty},
        {"Teamwork", &detail::diagnoseTeamwork},
        {"Dredge", &detail::diagnoseDredge},
        {"Assist", &detail::diagnoseAssist},
        {"Spree", &detail::diagnoseSpree},
    };
}

QList<KeywordEntry> buildEntries()
{
    QList<KeywordEntry> entries;
    const auto add = [&](const char *family, K kind, const EntryOptions &opts = {}) {
        entries.append({{QString::fromUtf8(family), kind, QString::fromUtf8(opts.hint)},
                        opts.listed,
                        opts.expanders,
                        opts.diagnosers});
    };
    // Manual and Partly are only for what the server does not run: a wrong row tells a player to do it a second time.
    // A keyword that runs in some forms only is Read, and checkKeywords gives a reason for the forms it can't read, so
    // those are still reported. A change that makes a keyword run changes its row (keyword_status_test checks this).
    add(R"(Flying)", K::Read);
    add(R"(Trample)", K::Read);
    add(R"(Vigilance)", K::Read);
    add(R"(Haste)", K::Read);
    add(R"(Flash)", K::Read);
    add(R"(Reach)", K::Read);
    add(R"(Menace)", K::Read);
    add(R"(First Strike)", K::Read);
    add(R"(Lifelink)", K::Read);
    add(R"(Deathtouch)", K::Read);
    add(R"(Defender)", K::Read);
    add(R"(Chapter)", K::Read);
    add(R"(Double Strike)", K::Read);
    add(R"(Indestructible)", K::Read);
    add(R"(Hexproof)", K::Read);
    add(R"(Partner)", K::Ignored);
    add(R"(Changeling)", K::Read);
    add(R"(Echo)", K::Read, {.expanders = {&detail::expandEcho}, .diagnosers = {&detail::diagnoseEcho}});
    add(R"(StickerSheet)", K::Read, {.diagnosers = {&detail::diagnoseStickerSheet}});
    add(R"(Protection from black)", K::Read);
    add(R"(Infect)", K::Read);
    add(R"(AlternateAdditionalCost)", K::Read, {.diagnosers = {&detail::diagnoseAlternateAdditionalCost}});
    add(R"(You may choose not to untap CARDNAME during your untap step.)", K::Read);
    add(R"(Toxic)", K::Read);
    add(R"(Protection from red)", K::Read);
    add(R"(Bestow)", K::Read, {.expanders = {&detail::expandBestow}, .diagnosers = {&detail::diagnoseCastForCost}});
    add(R"(Fear)", K::Read);
    add(R"(Shadow)", K::Read);
    add(R"(Shroud)", K::Read);
    add(R"(Bushido)", K::Read, {.expanders = {&detail::expandBushido}, .diagnosers = {&detail::diagnoseBushido}});
    add(R"(Warp)", K::Read, {.expanders = {&detail::expandWarp}, .diagnosers = {&detail::diagnoseCastForCost}});
    add(R"(Nightbound)", K::Read);
    add(R"(Exalted)", K::Read, {.expanders = {&detail::expandExalted}, .diagnosers = {&detail::diagnoseExalted}});
    add(R"(Daybound)", K::Read);
    add(R"(Protection from white)", K::Read);
    add(R"(Mutate)", K::Read, {.expanders = {&detail::expandMutate}, .diagnosers = {&detail::diagnoseCastForCost}});
    add(R"(Entwine)", K::Read);
    add(R"(CARDNAME can't be destroyed by lethal damage unless lethal damage dealt by a single source is marked on it.)",
        K::Read);
    add(R"(Plot)", K::Read);
    add(R"(MayEffectFromOpeningHand)", K::Partly,
        {.hint =
             R"(only the begin-the-game-on-the-battlefield forms run (Leylines, and Gemstone Caverns' not-the-starting-player counter-and-exile form); reveal it for an effect at the first upkeep (Chancellors) stays manual)"});
    add(R"(Disturb)", K::Read);
    add(R"(Splice)", K::Read);
    add(R"(Horsemanship)", K::Read);
    add(R"(Flanking)", K::Read, {.expanders = {&detail::expandFlanking}, .diagnosers = {&detail::diagnoseFlanking}});
    add(R"(Choose a Background)", K::Ignored);
    add(R"(Delve)", K::Read);
    add(R"(Wither)", K::Read);
    add(R"(Soulshift)", K::Read, {.expanders = {&detail::expandSoulshift}, .diagnosers = {&detail::diagnoseAfterlife}});
    add(R"(Gift)", K::Read);
    add(R"(Firebending)", K::Read,
        {.expanders = {&detail::expandFirebending}, .diagnosers = {&detail::diagnoseFirebending}});
    add(R"(Aftermath)", K::Read);
    add(R"(Persist)", K::Read,
        {.expanders = {&detail::expandPersistUndying}, .diagnosers = {&detail::diagnosePersist}});
    add(R"(Level up)", K::Read, {.expanders = {&detail::expandHandSelfCost}, .diagnosers = {&detail::diagnoseLevelUp}});
    add(R"(Improvise)", K::Read);
    add(R"(HandExileDiscount)", K::Read, {.expanders = {&detail::expandHandExileDiscount}});
    add(R"(Encore)", K::Read, {.expanders = {&detail::expandEncore}, .diagnosers = {&detail::diagnoseEncore}});
    add(R"(Visit)", K::Manual, {.hint = R"(attraction deck, roll and visit ability)"});
    add(R"(Modular)", K::Read, {.expanders = {&detail::expandCounterEntry}, .diagnosers = {&detail::diagnoseModular}});
    add(R"(Bloodthirst)", K::Read,
        {.expanders = {&detail::expandCounterEntry}, .diagnosers = {&detail::diagnoseBloodthirst}});
    add(R"(Myriad)", K::Read, {.expanders = {&detail::expandMyriad}, .diagnosers = {&detail::diagnoseMyriad}});
    add(R"(Intimidate)", K::Read);
    add(R"(Banding)", K::Read);
    add(R"(Doctor's companion)", K::Ignored);
    add(R"(Dash)", K::Read, {.expanders = {&detail::expandDash}, .diagnosers = {&detail::diagnoseCastForCost}});
    add(R"(Undying)", K::Read,
        {.expanders = {&detail::expandPersistUndying}, .diagnosers = {&detail::diagnosePersist}});
    add(R"(Replicate)", K::Read, {.expanders = {&detail::expandReplicate}, .diagnosers = {&detail::diagnoseReplicate}});
    add(R"(Renown)", K::Read);
    add(R"(Evolve)", K::Read, {.expanders = {&detail::expandEvolve}, .diagnosers = {&detail::diagnoseEvolve}});
    add(R"(Split second)", K::Read, {.expanders = {&detail::expandSplitSecond}});
    add(R"(Prototype)", K::Read,
        {.expanders = {&detail::expandPrototype}, .diagnosers = {&detail::diagnoseCastForCost}});
    add(R"(Offspring)", K::Read, {.expanders = {&detail::expandSquadOffspring}});
    add(R"(Reflect)", K::Read, {.expanders = {&detail::expandReflect}});
    add(R"(Mentor)", K::Read,
        {.expanders = {&detail::expandAttackTriggers}, .diagnosers = {&detail::diagnoseAnnihilator}});
    add(R"(Vanishing)", K::Read,
        {.expanders = {&detail::expandVanishingFading}, .diagnosers = {&detail::diagnoseVanishing}});
    add(R"(Strive)", K::Read);
    add(R"(Retrace)", K::Read);
    add(R"(Living Weapon)", K::Read, {.expanders = {&detail::expandLivingWeapon}});
    add(R"(Job select)", K::Read,
        {.expanders = {&detail::expandLivingWeapon}, .diagnosers = {&detail::diagnoseEvolve}});
    add(R"(Specialize)", K::Read,
        {.expanders = {&detail::expandSpecialize}, .diagnosers = {&detail::diagnoseSpecialize}});
    add(R"(Protection from blue)", K::Read);
    add(R"(Fuse)", K::Read);
    add(R"(Spend only colored mana on X. No more than one mana of each color may be spent this way.)", K::Read);
    add(R"(Extort)", K::Read, {.expanders = {&detail::expandExtort}, .diagnosers = {&detail::diagnoseIngest}});
    add(R"(Teamwork)", K::Read, {.diagnosers = {&detail::diagnoseTeamwork}});
    add(R"(As an additional cost to cast creature spells, you may pay any amount of mana. If you do, that creature enters with that many additional +1/+1 counters on it.)",
        K::Read);
    add(R"(Squad)", K::Read, {.expanders = {&detail::expandSquadOffspring}});
    add(R"(Fading)", K::Read,
        {.expanders = {&detail::expandVanishingFading}, .diagnosers = {&detail::diagnoseVanishing}});
    add(R"(Double team)", K::Read,
        {.expanders = {&detail::expandDoubleTeam}, .diagnosers = {&detail::diagnoseDoubleTeam}});
    add(R"(Assist)", K::Read, {.diagnosers = {&detail::diagnoseAssist}});
    add(R"(Umbra armor)", K::Read, {.diagnosers = {&detail::diagnoseUmbraArmor}});
    add(R"(Sunburst)", K::Read,
        {.expanders = {&detail::expandCounterEntry}, .diagnosers = {&detail::diagnoseBloodthirst}});
    add(R"(Rampage)", K::Read, {.expanders = {&detail::expandRampage}, .diagnosers = {&detail::diagnoseRampage}});
    add(R"(Hideaway)", K::Read, {.expanders = {&detail::expandHideaway}, .diagnosers = {&detail::diagnoseHideaway}});
    add(R"(Embalm)", K::Read, {.expanders = {&detail::expandGraveTokenCopy}, .diagnosers = {&detail::diagnoseEmbalm}});
    add(R"(Cipher)", K::Read, {.expanders = {&detail::expandCipher}, .diagnosers = {&detail::diagnoseCipher}});
    add(R"(Casualty)", K::Read, {.expanders = {&detail::expandCasualty}, .diagnosers = {&detail::diagnoseCasualty}});
    add(R"(Unleash)", K::Read, {.expanders = {&detail::expandUnleash}, .diagnosers = {&detail::diagnoseUnleash}});
    add(R"(Transmute)", K::Read,
        {.expanders = {&detail::expandHandSelfCost}, .diagnosers = {&detail::diagnoseLevelUp}});
    add(R"(Skulk)", K::Read);
    add(R"(Scavenge)", K::Read, {.expanders = {&detail::expandScavenge}, .diagnosers = {&detail::diagnoseScavenge}});
    add(R"(Hidden agenda)", K::Partly,
        {.hint = R"(the server picks the secret name (your most numerous creature); turn face up by hand)"});
    add(R"(Emerge)", K::Read, {.expanders = {&detail::expandEmerge}, .diagnosers = {&detail::diagnoseCastForCost}});
    add(R"(Phasing)", K::Read);
    add(R"(More Than Meets the Eye)", K::Read);
    add(R"(Graft)", K::Read, {.expanders = {&detail::expandCounterEntry}, .diagnosers = {&detail::diagnoseModular}});
    add(R"(For Mirrodin)", K::Read,
        {.expanders = {&detail::expandLivingWeapon}, .diagnosers = {&detail::diagnoseEvolve}});
    add(R"(CARDNAME must be blocked if able.)", K::Read);
    add(R"(Blitz)", K::Read, {.expanders = {&detail::expandBlitz}, .diagnosers = {&detail::diagnoseCastForCost}});
    add(R"(Battle cry)", K::Read,
        {.expanders = {&detail::expandAttackTriggers}, .diagnosers = {&detail::diagnoseAnnihilator}});
    add(R"(Annihilator)", K::Read,
        {.expanders = {&detail::expandAttackTriggers}, .diagnosers = {&detail::diagnoseAnnihilator}});
    add(R"(Melee)", K::Read,
        {.expanders = {&detail::expandAttackTriggers}, .diagnosers = {&detail::diagnoseAnnihilator}});
    add(R"(Eternalize)", K::Read,
        {.expanders = {&detail::expandGraveTokenCopy}, .diagnosers = {&detail::diagnoseEmbalm}});
    add(R"(Tribute)", K::Read, {.expanders = {&detail::expandTribute}, .diagnosers = {&detail::diagnoseTribute}});
    add(R"(Training)", K::Read,
        {.expanders = {&detail::expandAttackTriggers}, .diagnosers = {&detail::diagnoseAnnihilator}});
    add(R"(Spectacle)", K::Read,
        {.expanders = {&detail::expandSpectacle}, .diagnosers = {&detail::diagnoseCastForCost}});
    add(R"(Riot)", K::Read, {.expanders = {&detail::expandRiot}, .diagnosers = {&detail::diagnoseRiot}});
    add(R"(Reinforce)", K::Read,
        {.expanders = {&detail::expandHandSelfCost}, .diagnosers = {&detail::diagnoseLevelUp}});
    add(R"(Protection from green)", K::Read);
    add(R"(MayFlashCost)", K::Read, {.diagnosers = {&detail::diagnoseMayFlashCost}});
    add(R"(Living metal)", K::Read, {.expanders = {&detail::expandLivingMetal}});
    add(R"(Jump-start)", K::Read);
    add(R"(Freerunning)", K::Read, {.diagnosers = {&detail::diagnoseCastForCost}});
    add(R"(Enlist)", K::Read, {.expanders = {&detail::expandEnlist}, .diagnosers = {&detail::diagnoseEnlist}});
    add(R"(Conspire)", K::Read, {.expanders = {&detail::expandConspire}});
    add(R"(Champion)", K::Read, {.expanders = {&detail::expandChampion}, .diagnosers = {&detail::diagnoseChampion}});
    add(R"(All creatures able to block CARDNAME do so.)", K::Read);
    add(R"(Surge)", K::Read);
    add(R"(Read ahead)", K::Read);
    add(R"(Ravenous)", K::Read,
        {.expanders = {&detail::expandCounterEntry}, .diagnosers = {&detail::diagnoseBloodthirst}});
    add(R"(MayFlashSac)", K::Read, {.diagnosers = {&detail::diagnoseMayFlashSac}});
    add(R"(Haunt)", K::Read, {.expanders = {&detail::expandHaunt}, .diagnosers = {&detail::diagnoseHaunt}});
    add(R"(Companion)", K::Read, {.diagnosers = {&detail::diagnoseCompanion}});
    add(R"(Beam me up)", K::Read);
    add(R"(Afterlife)", K::Read, {.expanders = {&detail::expandAfterlife}, .diagnosers = {&detail::diagnoseAfterlife}});
    add(R"(Afflict)", K::Read,
        {.expanders = {&detail::expandAttackTriggers}, .diagnosers = {&detail::diagnoseAnnihilator}});
    add(R"(Ingest)", K::Read, {.expanders = {&detail::expandIngest}, .diagnosers = {&detail::diagnoseIngest}});
    add(R"(Increment)", K::Read, {.expanders = {&detail::expandIncrement}, .diagnosers = {&detail::diagnoseIngest}});
    add(R"(Escalate)", K::Read);
    add(R"(Dethrone)", K::Read,
        {.expanders = {&detail::expandAttackTriggers}, .diagnosers = {&detail::diagnoseAnnihilator}});
    add(R"(Amplify)", K::Read, {.expanders = {&detail::expandAmplify}, .diagnosers = {&detail::diagnoseAmplify}});
    add(R"(A deck can have any number of cards named CARDNAME.)", K::Ignored);
    add(R"(Web-slinging)", K::Read, {.diagnosers = {&detail::diagnoseCastForCost}});
    add(R"(Provoke)", K::Read, {.expanders = {&detail::expandProvoke}, .diagnosers = {&detail::diagnoseProvoke}});
    add(R"(Storied)", K::Read, {.diagnosers = {&detail::diagnoseCompleated}});
    add(R"(Recover)", K::Read, {.expanders = {&detail::expandRecover}, .diagnosers = {&detail::diagnoseRecover}});
    add(R"(Compleated)", K::Read, {.diagnosers = {&detail::diagnoseCompleated}});
    add(R"(Offering)", K::Manual, {.hint = R"(sacrifice the creature and work out the reduced cost)"});
    add(R"(Demonstrate)", K::Read,
        {.hint = R"(make the copies / free casts)",
         .expanders = {&detail::expandDemonstrate},
         .diagnosers = {&detail::diagnoseDemonstrate}});
    add(R"(CARDNAME can't attack or block alone.)", K::Read);
    add(R"(Ripple)", K::Read, {.expanders = {&detail::expandRipple}, .diagnosers = {&detail::diagnoseRipple}});
    add(R"(Prevent all damage that would be dealt to CARDNAME.)", K::Read);
    add(R"(Paradigm)", K::Read, {.expanders = {&detail::expandParadigm}, .diagnosers = {&detail::diagnoseParadigm}});
    add(R"(Impending)", K::Read,
        {.expanders = {&detail::expandImpending}, .diagnosers = {&detail::diagnoseCastForCost}});
    add(R"(Epic)", K::Read, {.expanders = {&detail::expandEpic}, .diagnosers = {&detail::diagnoseEpic}});
    add(R"(CARDNAME can't attack alone.)", K::Read);
    add(R"(CARDNAME can be your commander.)", K::Ignored);
    add(R"(DeckLimit)", K::Ignored);
    add(R"(Prevent all combat damage that would be dealt to CARDNAME.)", K::Read);
    add(R"(Gravestorm)", K::Read, {.expanders = {&detail::expandGravestorm}, .diagnosers = {&detail::diagnoseStorm}});
    add(R"(MustBeBlockedByAll)", K::Read);
    add(R"(CARDNAME can't attack or block.)", K::Read);
    add(R"(Your minimum deck size is reduced by five.)", K::Ignored);
    add(R"(Transfigure)", K::Read,
        {.expanders = {&detail::expandHandSelfCost}, .diagnosers = {&detail::diagnoseLevelUp}});
    add(R"(Protection from everything)", K::Read);
    add(R"(Protection from each color)", K::Read);
    add(R"(Prevent all combat damage that would be dealt to and dealt by CARDNAME.)", K::Read);
    add(R"(MayEffectFromOpeningDeck)", K::Manual,
        {.hint = R"(reveal or put it into play before turn one and apply the effect)"});
    add(R"(Fortify)", K::Read);
    add(R"(Double agenda)", K::Partly, {.hint = R"(the server picks the two secret names; turn it face up by hand)"});
    add(R"(Decayed)", K::Read, {.diagnosers = {&detail::diagnoseCombatSentence}});
    add(R"(CARDNAME must be blocked by two or more creatures if able.)", K::Read);
    add(R"(CARDNAME must be blocked by exactly one creature if able.)", K::Read);
    add(R"(CARDNAME can't block unless at least two other creatures block.)", K::Read);
    add(R"(CARDNAME can't block unless a creature with greater power also blocks.)", K::Read);
    add(R"(CARDNAME can't block alone.)", K::Read);
    add(R"(You may assign CARDNAME's combat damage divided as you choose among defending player and/or any number of creatures they control.)",
        K::Read);
    add(R"(If CARDNAME is unblocked, you may have it assign its combat damage to a creature defending player controls.)",
        K::Read);
    add(R"(CARDNAME can't attack unless at least two other creatures attack.)", K::Read);
    add(R"(CARDNAME can't attack unless a creature with greater power also attacks.)", K::Read);
    add(R"(CARDNAME can't attack unless a black or green creature also attacks.)", K::Read);
    add(R"(Bands with other)", K::Read);
    add(R"(Aura swap)", K::Manual, {.hint = R"(pay and attach / exchange)"});
    add(R"(Your starting hand size is five.)", K::Ignored);
    add(R"(Your deck can't have basic land cards.)", K::Ignored);
    add(R"(Remove CARDNAME from your deck before playing if you're not playing for ante.)", K::Ignored);
    add(R"(CARDNAME can only attack alone.)", K::Read);
    add(R"(While you're searching your library, you may cast CARDNAME from your library.)", K::Partly,
        {.hint = R"(pay its mana cost by hand; the search offers the cast and puts it on the stack)"});
    add(R"(Suspend)", K::Read, {.expanders = {&detail::expandSuspend}, .diagnosers = {&detail::diagnoseSuspend}});
    add(R"(Station)", K::Read, {.diagnosers = {&detail::diagnoseStation}});
    add(R"(Madness)", K::Read);
    add(R"(Foretell)", K::Read);
    add(R"(Disguise)", K::Read, {.diagnosers = {&detail::diagnoseMorph}});
    add(R"(Evoke)", K::Read, {.expanders = {&detail::expandEvoke}, .diagnosers = {&detail::diagnoseEvoke}});
    add(R"(Rebound)", K::Read, {.expanders = {&detail::expandRebound}, .diagnosers = {&detail::diagnoseRebound}});
    add(R"(Sneak)", K::Read);
    add(R"(Backup)", K::Read, {.diagnosers = {&detail::diagnoseBackup}});
    add(R"(Soulbond)", K::Read, {.expanders = {&detail::expandSoulbond}, .diagnosers = {&detail::diagnoseSoulbond}});
    add(R"(Exploit)", K::Read, {.expanders = {&detail::expandExploit}, .diagnosers = {&detail::diagnoseExploit}});
    add(R"(Bargain)", K::Read, {.diagnosers = {&detail::diagnoseBargain}});
    add(R"(Spree)", K::Read, {.diagnosers = {&detail::diagnoseSpree}});
    add(R"(Reconfigure)", K::Read, {.diagnosers = {&detail::diagnoseReconfigure}});
    add(R"(Miracle)", K::Read);
    add(R"(Awaken)", K::Read, {.expanders = {&detail::expandAwaken}, .diagnosers = {&detail::diagnoseAwaken}});
    add(R"(Prowl)", K::Read);
    add(R"(Tiered)", K::Read, {.diagnosers = {&detail::diagnoseSpree}});
    add(R"(Undaunted)", K::Read, {.diagnosers = {&detail::diagnoseUndaunted}});
    add(R"(Protection)", K::Read, {.diagnosers = {&detail::diagnoseProtection}});
    add(R"(ETBReplacement)", K::Read, {.diagnosers = {&detail::diagnoseETBReplacement}});
    // Families with expansion/diagnosis callbacks that have no player-facing automation table row (kept unlisted so
    // keywordAutomationTable() and coverage output remain unchanged).
    add(R"(Affinity)", K::Read, {.listed = false, .diagnosers = {&detail::diagnoseAffinity}});
    add(R"(AnnouncedCost)", K::Read,
        {.listed = false, .expanders = {&detail::expandAnnouncedCost}, .diagnosers = {&detail::diagnoseAnnouncedCost}});
    add(R"(Ascend)", K::Read, {.listed = false, .diagnosers = {&detail::diagnoseAscend}});
    add(R"(Cascade)", K::Read,
        {.listed = false,
         .expanders = {&detail::expandCascade, &detail::expandStackCascadeStatics},
         .diagnosers = {&detail::diagnoseCascade}});
    add(R"(Class)", K::Read,
        {.listed = false, .expanders = {&detail::expandClass}, .diagnosers = {&detail::diagnoseClass}});
    add(R"(Convoke)", K::Read, {.listed = false, .diagnosers = {&detail::diagnoseConvoke}});
    add(R"(Craft)", K::Read, {.listed = false, .diagnosers = {&detail::diagnoseCraft}});
    add(R"(Crew)", K::Read, {.listed = false, .diagnosers = {&detail::diagnoseCrew}});
    add(R"(Cumulative upkeep)", K::Read,
        {.listed = false,
         .expanders = {&detail::expandCumulativeUpkeep, &detail::expandCumulativeUpkeepGrant},
         .diagnosers = {&detail::diagnoseCumulativeUpkeep}});
    add(R"(Devoid)", K::Read, {.listed = false, .diagnosers = {&detail::diagnoseDevoid}});
    add(R"(Devour)", K::Read, {.listed = false, .diagnosers = {&detail::diagnoseDevour}});
    add(R"(Dredge)", K::Read, {.listed = false, .diagnosers = {&detail::diagnoseDredge}});
    add(R"(Enchant)", K::Read, {.listed = false, .diagnosers = {&detail::diagnoseEnchant}});
    add(R"(Equip)", K::Read, {.listed = false, .diagnosers = {&detail::diagnoseEquipShape, &detail::diagnoseEquip}});
    add(R"(Fabricate)", K::Read,
        {.listed = false, .expanders = {&detail::expandFabricate}, .diagnosers = {&detail::diagnoseFabricate}});
    add(R"(Landwalk)", K::Read, {.listed = false, .diagnosers = {&detail::diagnoseLandwalk}});
    add(R"(Megamorph)", K::Read, {.listed = false, .diagnosers = {&detail::diagnoseMorph}});
    add(R"(Mobilize)", K::Read,
        {.listed = false, .expanders = {&detail::expandMobilize}, .diagnosers = {&detail::diagnoseMobilize}});
    add(R"(Morph)", K::Read, {.listed = false, .diagnosers = {&detail::diagnoseMorph}});
    add(R"(Ninjutsu)", K::Read,
        {.listed = false, .expanders = {&detail::expandNinjutsu}, .diagnosers = {&detail::diagnoseNinjutsu}});
    add(R"(Outlast)", K::Read, {.listed = false, .diagnosers = {&detail::diagnoseOutlast}});
    add(R"(Overload)", K::Read,
        {.listed = false, .expanders = {&detail::expandOverload}, .diagnosers = {&detail::diagnoseOverload}});
    add(R"(Partner with)", K::Read,
        {.listed = false, .expanders = {&detail::expandPartnerWith}, .diagnosers = {&detail::diagnosePartnerWith}});
    add(R"(Prowess)", K::Read,
        {.listed = false, .expanders = {&detail::expandProwess}, .diagnosers = {&detail::diagnoseProwess}});
    add(R"(RepeatedCost)", K::Read, {.listed = false, .diagnosers = {&detail::diagnoseRepeatedCost}});
    add(R"(Saddle)", K::Read, {.listed = false, .diagnosers = {&detail::diagnoseSaddle}});
    add(R"(Start your engines)", K::Read, {.listed = false, .diagnosers = {&detail::diagnoseStartYourEngines}});
    add(R"(Storm)", K::Read,
        {.listed = false,
         .expanders = {&detail::expandStorm, &detail::expandStackCascadeStatics},
         .diagnosers = {&detail::diagnoseStorm}});
    add(R"(Ward)", K::Read, {.listed = false, .diagnosers = {&detail::diagnoseWard}});
    add(R"(etbCounter)", K::Read, {.listed = false, .diagnosers = {&detail::diagnoseEtbCounter}});
    return entries;
}

} // namespace

KeywordRegistry::KeywordRegistry()
{
    entryList = buildEntries();
    for (qsizetype i = 0; i < entryList.size(); ++i) {
        byFamily.insert(entryList[i].automation.family, i);
    }
    for (const KeywordPassSpec &spec : passOrder()) {
        KeywordPass pass{spec.name, {}, spec.expand, spec.shapeOnly};
        for (const KeywordEntry &entry : std::as_const(entryList)) {
            if (entry.expanders.contains(spec.expand)) {
                pass.families.append(entry.automation.family);
            }
        }
        passList.append(std::move(pass));
    }
    for (const KeywordCheckSpec &spec : checkOrder()) {
        KeywordCheck check{spec.name, {}, spec.diagnose, spec.shapeOnly};
        for (const KeywordEntry &entry : std::as_const(entryList)) {
            if (entry.diagnosers.contains(spec.diagnose)) {
                check.families.append(entry.automation.family);
            }
        }
        checkList.append(std::move(check));
    }
}

const KeywordRegistry &KeywordRegistry::instance()
{
    static const KeywordRegistry registry;
    return registry;
}

const KeywordEntry *KeywordRegistry::find(const QString &family) const
{
    const auto it = byFamily.constFind(family);
    return it == byFamily.constEnd() ? nullptr : &entryList[*it];
}

} // namespace rules
