// T8-647: damage and prevention replacements (counters, redirects, doubling, prevention by chosen source).
// Scripts are the Forge card scripts with the flavour text and AI hints removed.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
/// Every reason the face's lines raise, joined; empty when the whole face is supported.
QString reasonsOf(const char *script)
{
    const FaceSupport s = checkSupport(CardScript::parse(QString::fromUtf8(script)).faces[0]);
    QStringList all = s.vetoReasons;
    for (const AbilitySupport &a : s.abilities) {
        if (!a.supported) {
            all << a.source + QLatin1Char(':') + a.reasons.join(QLatin1Char('|'));
        }
    }
    return all.join(QLatin1Char(';'));
}

const char *kAetherRevolt =
    "Name:Aether Revolt\n"
    "ManaCost:2 R R\n"
    "Types:Enchantment\n"
    "R:Event$ DamageDone | Revolt$ True | ActiveZones$ Battlefield | ValidSource$ Card.YouCtrl,Emblem.YouCtrl | "
    "ValidTarget$ Permanent.OppCtrl,Opponent | IsCombat$ False | ReplaceWith$ DamageReplace | Description$ Revolt - As "
    "long as a permanent you controlled left the battlefield this turn, if a source you control would deal noncombat "
    "damage to an opponent or a permanent an opponent controls, it deals that much damage plus 2 instead.\n"
    "SVar:DamageReplace:DB$ ReplaceEffect | VarName$ DamageAmount | VarValue$ ReplaceCount$DamageAmount/Plus.2\n"
    "T:Mode$ CounterAddedOnce | ValidPlayer$ You | TriggerZones$ Battlefield | CounterType$ ENERGY | Execute$ "
    "TrigDealDamage | TriggerDescription$ Whenever you get one or more {E}, CARDNAME deals that much damage to any "
    "target.\n"
    "SVar:TrigDealDamage:DB$ DealDamage | ValidTgts$ Any | NumDmg$ TriggerCount$Amount\n";

const char *kBattletideAlchemist =
    "Name:Battletide Alchemist\n"
    "ManaCost:3 W W\n"
    "Types:Creature Kithkin Cleric\n"
    "PT:3/4\n"
    "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ Player | ReplaceWith$ DBReplace | PreventionEffect$ "
    "True | Optional$ True | OptionalDecider$ You | AILogic$ ProtectFriendly | Description$ If a source would deal "
    "damage to a player, you may prevent X of that damage, where X is the number of Clerics you control.\n"
    "SVar:DBReplace:DB$ ReplaceDamage | Amount$ AlchemicX\n"
    "SVar:AlchemicX:Count$Valid Cleric.YouCtrl\n";

const char *kBloatflySwarm =
    "Name:Bloatfly Swarm\n"
    "ManaCost:3 B\n"
    "Types:Creature Insect Mutant\n"
    "PT:0/0\n"
    "K:Flying\n"
    "K:etbCounter:P1P1:5\n"
    "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ Card.Self+counters_GE1_P1P1 | ReplaceWith$ Counters "
    "| PreventionEffect$ True | AlwaysReplace$ True | Description$ If damage would be dealt to CARDNAME while it has a "
    "+1/+1 counter on it, prevent that damage, remove that many +1/+1 counters it, then give each player a rad counter "
    "for each +1/+1 counter removed this way.\n"
    "SVar:Counters:DB$ RemoveCounter | Defined$ ReplacedTarget | CounterType$ P1P1 | CounterNum$ Y | RememberAmount$ "
    "True | SubAbility$ DBRadiation\n"
    "SVar:DBRadiation:DB$ Radiation | Defined$ Player | Num$ Z | SubAbility$ DBCleanup\n"
    "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
    "SVar:Y:ReplaceCount$DamageAmount\n"
    "SVar:Z:Count$RememberedNumber\n"
    "DeckHas:Ability$Counters\n";

const char *kDarkSphere =
    "Name:Dark Sphere\n"
    "ManaCost:0\n"
    "Types:Artifact\n"
    "A:AB$ ChooseSource | Cost$ T Sac<1/CARDNAME> | Choices$ Card,Emblem | AILogic$ NeedsPrevention | SubAbility$ "
    "DBEffect | SpellDescription$ The next time a source of your choice would deal damage to you this turn, prevent "
    "half that damage, rounded down.\n"
    "SVar:DBEffect:DB$ Effect | ReplacementEffects$ DBPrevent\n"
    "SVar:DBPrevent:Event$ DamageDone | ActiveZones$ Command | ValidSource$ Card.ChosenCardStrict,Emblem.ChosenCard | "
    "ValidTarget$ You | ReplaceWith$ DBReplace | PreventionEffect$ True | Description$ The next time a source of your "
    "choice would deal damage to you this turn, prevent half that damage, rounded down.\n"
    "SVar:DBReplace:DB$ ReplaceDamage | Amount$ ShieldAmount | SubAbility$ ExileEffect\n"
    "SVar:ExileEffect:DB$ ChangeZone | Defined$ Self | Origin$ Command | Destination$ Exile\n"
    "SVar:ShieldAmount:ReplaceCount$DamageAmount/HalfDown\n"
    "DeckHas:Ability$Sacrifice\n";

const char *kForcefield =
    "Name:Forcefield\n"
    "ManaCost:3\n"
    "Types:Artifact\n"
    "A:AB$ ChooseCard | Cost$ 1 | Choices$ Creature.unblocked | AILogic$ NeedsPrevention | Mandatory$ True | "
    "SubAbility$ DBEffect | SpellDescription$ The next time an unblocked creature of your choice would deal combat "
    "damage to you this turn, prevent all but 1 of that damage.\n"
    "SVar:DBEffect:DB$ Effect | ReplacementEffects$ RPreventDamage | SubAbility$ DBCleanup | ConditionDefined$ "
    "ChosenCard | ConditionPresent$ Card | ConditionCompare$ GE1\n"
    "SVar:RPreventDamage:Event$ DamageDone | ValidSource$ Card.ChosenCard | ValidTarget$ You | ReplaceWith$ PreventDmg "
    "| PreventionEffect$ True | IsCombat$ True | Description$ The next time an unblocked creature of your choice would "
    "deal combat damage to you this turn, prevent all but 1 of that damage.\n"
    "SVar:PreventDmg:DB$ ReplaceDamage | Amount$ ShieldAmount | SubAbility$ ExileEffect\n"
    "SVar:ShieldAmount:ReplaceCount$DamageAmount/Minus.1\n"
    "SVar:ExileEffect:DB$ ChangeZone | Defined$ Self | Origin$ Command | Destination$ Exile\n"
    "SVar:DBCleanup:DB$ Cleanup | ClearChosenCard$ True\n";

const char *kDivineDeflection =
    "Name:Divine Deflection\n"
    "ManaCost:X W\n"
    "Types:Instant\n"
    "A:SP$ StoreSVar | SVar$ ShieldAmount | Type$ Calculate | Expression$ X | SubAbility$ DBEffect | StackDescription$ "
    "SpellDescription | SpellDescription$ Prevent the next X damage that would be dealt to you and/or permanents you "
    "control this turn. If damage is prevented this way, CARDNAME deals that much damage to any target.\n"
    "SVar:DBEffect:DB$ Effect | ValidTgts$ Any | TgtPrompt$ Select any target to deal prevented damage to | "
    "ReplacementEffects$ ReDamage | RememberObjects$ Targeted\n"
    "SVar:ReDamage:Event$ DamageDone | ActiveZones$ Command | ValidTarget$ You,Permanent.YouCtrl | ReplaceWith$ "
    "PreventDamage | PreventionEffect$ NextN | Description$ Prevent the next X damage that would be dealt to you "
    "and/or permanents you control this turn. If damage is prevented this way, EFFECTSOURCE deals that much damage to "
    "any target.\n"
    "SVar:PreventDamage:DB$ ReplaceDamage | Amount$ ShieldAmount | DivideShield$ True | SubAbility$ DBDealDamage\n"
    "SVar:DBDealDamage:DB$ DealDamage | NumDmg$ Y | Defined$ Remembered | DamageSource$ EffectSource\n"
    "SVar:X:Count$xPaid\n"
    "SVar:ShieldAmount:Number$0\n"
    "SVar:Y:ReplaceCount$DamageAmount\n";

const char *kBeaconOfDestiny =
    "Name:Beacon of Destiny\n"
    "ManaCost:1 W\n"
    "Types:Creature Human Cleric\n"
    "PT:1/3\n"
    "A:AB$ ChooseSource | Cost$ T | Choices$ Card,Emblem | AILogic$ NeedsPrevention | SubAbility$ DBEffect | "
    "SpellDescription$ The next time a source of your choice would deal damage to you this turn, that damage is dealt "
    "to CARDNAME instead.\n"
    "SVar:DBEffect:DB$ Effect | ReplacementEffects$ SelflessDamage | Duration$ UntilHostLeavesPlayOrEOT | SubAbility$ "
    "DBCleanup | ConditionDefined$ ChosenCard | ConditionPresent$ Card,Emblem\n"
    "SVar:SelflessDamage:Event$ DamageDone | ValidTarget$ You | ValidSource$ Card.ChosenCardStrict,Emblem.ChosenCard | "
    "ReplaceWith$ SelflessDmg | DamageTarget$ EffectSource | Description$ The next time a source of your choice would "
    "deal damage to you this turn, that damage is dealt to EFFECTSOURCE instead.\n"
    "SVar:SelflessDmg:DB$ ReplaceEffect | VarName$ Affected | VarValue$ EffectSource | VarType$ Card | SubAbility$ "
    "ExileEffect\n"
    "SVar:ExileEffect:DB$ ChangeZone | Defined$ Self | Origin$ Command | Destination$ Exile\n"
    "SVar:DBCleanup:DB$ Cleanup | ClearChosenCard$ True\n";

const char *kBitterFeud =
    "Name:Bitter Feud\n"
    "ManaCost:4 R\n"
    "Types:Enchantment\n"
    "K:ETBReplacement:Other:ChooseP\n"
    "SVar:ChooseP:DB$ ChoosePlayer | Defined$ You | Choices$ Player | AILogic$ Curse | RememberChosen$ True | "
    "SubAbility$ ChoosePTwo | SpellDescription$ As CARDNAME enters, choose two players.\n"
    "SVar:ChoosePTwo:DB$ ChoosePlayer | Defined$ You | Choices$ NonChosenPlayer | AILogic$ Curse\n"
    "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidSource$ "
    "Card.RememberedPlayerCtrl,Emblem.RememberedPlayerCtrl | ValidTarget$ Permanent.ChosenCtrl,Player.Chosen | "
    "ReplaceWith$ DmgTwice | Description$ If a source controlled by one of the chosen players would deal damage to the "
    "other chosen player or a permanent that player controls, that source deals double that damage to that player or "
    "permanent instead.\n"
    "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidSource$ Card.ChosenCtrl,Emblem.ChosenCtrl | ValidTarget$ "
    "Permanent.RememberedPlayerCtrl,Player.IsRemembered | ReplaceWith$ DmgTwice | Secondary$ True | Description$ If a "
    "source controlled by one of the chosen players would deal damage to the other chosen player or a permanent that "
    "player controls, that source deals double that damage to that player or permanent instead.\n"
    "SVar:DmgTwice:DB$ ReplaceEffect | VarName$ DamageAmount | VarValue$ X\n"
    "SVar:X:ReplaceCount$DamageAmount/Twice\n"
    "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Any | ValidCard$ Card.Self | Execute$ DBCleanup | "
    "Static$ True\n"
    "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n";

const char *kBloodOfTheMartyr =
    "Name:Blood of the Martyr\n"
    "ManaCost:W W W\n"
    "Types:Instant\n"
    "A:SP$ Effect | ReplacementEffects$ MartyrDamage | SpellDescription$ Until end of turn, if damage would be dealt "
    "to any creature, you may have that damage dealt to you instead.\n"
    "SVar:MartyrDamage:Event$ DamageDone | ValidTarget$ Creature | Optional$ True | OptionalDecider$ You | "
    "DamageTarget$ You | ReplaceWith$ DmgYou | Description$ Until end of turn, if damage would be dealt to any "
    "creature, you may have that damage dealt to you instead.\n"
    "SVar:DmgYou:DB$ ReplaceEffect | VarName$ Affected | VarValue$ You | VarType$ Player\n";

const char *kCurseOfBloodletting = "Name:Curse of Bloodletting\n"
                                   "ManaCost:3 R R\n"
                                   "Types:Enchantment Aura Curse\n"
                                   "K:Enchant:Player\n"
                                   "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ Player.EnchantedBy | "
                                   "ReplaceWith$ DmgTwice | Description$ If a source would deal damage to enchanted "
                                   "player, it deals double that damage to that player instead.\n"
                                   "SVar:DmgTwice:DB$ ReplaceEffect | VarName$ DamageAmount | VarValue$ X\n"
                                   "SVar:X:ReplaceCount$DamageAmount/Twice\n";

const char *kDesperateGambit =
    "Name:Desperate Gambit\n"
    "ManaCost:R\n"
    "Types:Instant\n"
    "A:SP$ ChooseSource | Choices$ Card.YouCtrl,Emblem.YouCtrl | RememberChosen$ True | SubAbility$ CoinFlip | "
    "SpellDescription$ Choose a source you control and flip a coin. If you win the flip, the next time that source "
    "would deal damage this turn, it deals double that damage instead. If you lose the flip, the next time it would "
    "deal damage this turn, prevent that damage.\n"
    "SVar:CoinFlip:DB$ FlipCoin | WinSubAbility$ CreateWinEffect | LoseSubAbility$ CreateLossEffect | "
    "ConditionDefined$ Remembered | ConditionPresent$ Card | ConditionCompare$ GE1\n"
    "# Winning Effect\n"
    "SVar:CreateWinEffect:DB$ Effect | Name$ Desperate Gambit's Effect - Won The Flip | ReplacementEffects$ "
    "EventWinDamageDone | RememberObjects$ Remembered\n"
    "SVar:EventWinDamageDone:Event$ DamageDone | ValidSource$ Card.IsRemembered,Emblem.IsRemembered | ReplaceWith$ "
    "DmgTwice | Description$ The next time source would deal damage this turn, it deals double that damage instead.\n"
    "SVar:DmgTwice:DB$ ReplaceEffect | VarName$ DamageAmount | VarValue$ WinX | SubAbility$ ExileEffect\n"
    "SVar:WinX:ReplaceCount$DamageAmount/Twice\n"
    "# Losing Effect\n"
    "SVar:CreateLossEffect:DB$ Effect | Name$ Desperate Gambit's Effect - Lost The Flip | ReplacementEffects$ "
    "EventLossDamageDone | RememberObjects$ Remembered\n"
    "SVar:EventLossDamageDone:Event$ DamageDone | ValidSource$ Card.IsRemembered,Emblem.IsRemembered | ReplaceWith$ "
    "ExileEffect | PreventionEffect$ True | Description$ The next time it would deal damage this turn, prevent that "
    "damage.\n"
    "SVar:ExileEffect:DB$ ChangeZone | Defined$ Self | Origin$ Command | Destination$ Exile\n";

const char *kEyeForAnEye =
    "Name:Eye for an Eye\n"
    "ManaCost:W W\n"
    "Types:Instant\n"
    "A:SP$ ChooseSource | Choices$ Card,Emblem | AILogic$ NeedsPrevention | SubAbility$ DBEffect | SpellDescription$ "
    "The next time a source of your choice would deal damage to you this turn, instead that source deals that much "
    "damage to you and CARDNAME deals that much damage to that source's controller.\n"
    "SVar:DBEffect:DB$ Effect | ReplacementEffects$ SelflessDamage | ImprintCards$ Self | ConditionDefined$ ChosenCard "
    "| ConditionPresent$ Card,Emblem | ConditionCompare$ GE1\n"
    "SVar:SelflessDamage:Event$ DamageDone | ValidTarget$ You | ValidSource$ Card.ChosenCardStrict,Emblem.ChosenCard | "
    "ReplaceWith$ SelflessDmg | Description$ The next time a source of your choice would deal damage to you this turn, "
    "instead that source deals that much damage to you and this card deals that much damage to that source's "
    "controller.\n"
    "SVar:SelflessDmg:DB$ ReplaceEffect | VarName$ Affected | VarValue$ You | VarType$ Player | SubAbility$ EyeForEye\n"
    "SVar:EyeForEye:DB$ DealDamage | Defined$ ReplacedSourceController | DamageSource$ EffectSource | NumDmg$ X | "
    "SubAbility$ ExileEffect\n"
    "SVar:ExileEffect:DB$ ChangeZone | Defined$ Self | Origin$ Command | Destination$ Exile\n"
    "SVar:X:ReplaceCount$DamageAmount\n";
} // namespace

// Doubling damage to an enchanted player and a once-only "it deals double instead" Effect line both run.
TEST(T8_647Damage, CurseOfBloodlettingDoublesDamageToEnchantedPlayer)
{
    EXPECT_EQ(reasonsOf(kCurseOfBloodletting).toStdString(), "");
}

TEST(T8_647Damage, DesperateGambitOnceOnlyDoubleAndPreventAreSupported)
{
    EXPECT_EQ(reasonsOf(kDesperateGambit).toStdString(), "");
}

// Still manual: each of these needs server work the slice did not reach (named reasons pinned so a change shows).
TEST(T8_647Damage, BattletideAlchemistPreventXStaysManual)
{
    const QString reasons = reasonsOf(kBattletideAlchemist);
    EXPECT_TRUE(reasons.contains(QStringLiteral("replacement:DamageDone.body:ReplaceDamage"))) << reasons.toStdString();
}

TEST(T8_647Damage, BloatflySwarmDamageToCountersStaysManual)
{
    const QString reasons = reasonsOf(kBloatflySwarm);
    EXPECT_TRUE(reasons.contains(QStringLiteral("replacement:DamageDone.Counters"))) << reasons.toStdString();
}

TEST(T8_647Damage, DarkSphereHalfPreventionShieldStaysManual)
{
    const QString reasons = reasonsOf(kDarkSphere);
    EXPECT_TRUE(reasons.contains(QStringLiteral("replacement:DamageDone.body:ReplaceDamage"))) << reasons.toStdString();
}

TEST(T8_647Damage, ForcefieldPreventAllButOneShieldStaysManual)
{
    const QString reasons = reasonsOf(kForcefield);
    EXPECT_TRUE(reasons.contains(QStringLiteral("replacement:DamageDone.body:ReplaceDamage"))) << reasons.toStdString();
}

TEST(T8_647Damage, DivineDeflectionNextNShieldStaysManual)
{
    const QString reasons = reasonsOf(kDivineDeflection);
    EXPECT_TRUE(reasons.contains(QStringLiteral("replacement:DamageDone.body:ReplaceDamage"))) << reasons.toStdString();
}

// t8-902: the chosen source is kept as the Effect's imprinted set, so the redirect body is read.
TEST(T8_647Damage, BeaconOfDestinyRedirectToSourceIsRead)
{
    const QString reasons = reasonsOf(kBeaconOfDestiny);
    EXPECT_FALSE(reasons.contains(QStringLiteral("replacement:"))) << reasons.toStdString();
}

TEST(T8_647Damage, BitterFeudTwoChosenPlayersStaysManual)
{
    const QString reasons = reasonsOf(kBitterFeud);
    EXPECT_TRUE(reasons.contains(QStringLiteral("replacement:DamageDone.body:ReplaceEffect"))) << reasons.toStdString();
}

TEST(T8_647Damage, BloodOfTheMartyrOptionalRedirectStaysManual)
{
    const QString reasons = reasonsOf(kBloodOfTheMartyr);
    EXPECT_TRUE(reasons.contains(QStringLiteral("replacement:DamageDone.body:ReplaceEffect"))) << reasons.toStdString();
}

TEST(T8_647Damage, EyeForAnEyeRedirectAndReflectStaysManual)
{
    const QString reasons = reasonsOf(kEyeForAnEye);
    EXPECT_TRUE(reasons.contains(QStringLiteral("replacement:DamageDone.body:ReplaceEffect"))) << reasons.toStdString();
}

TEST(T8_647Damage, AetherRevoltRevoltGatedPlusTwoStaysManual)
{
    const QString reasons = reasonsOf(kAetherRevolt);
    EXPECT_TRUE(reasons.contains(QStringLiteral("replacement:DamageDone.body:ReplaceEffect"))) << reasons.toStdString();
}

// The once-only shield tail on ReplaceDamage: an Effect's line is read (and retires the Effect, so it reads for an
// Effect only); the same line on a permanent is never applied as the permanent's own, since it has no Effect to retire.
TEST(T8_647Damage, ReplaceDamageSelfExileTailRetiresEffectLineButIsNotPermanentSupported)
{
    static const char *kShield =
        "Name:Made Up Shield\n"
        "ManaCost:1\n"
        "Types:Artifact\n"
        "R:Event$ DamageDone | ValidSource$ Card.Creature | ValidTarget$ You | ReplaceWith$ DBReplace | "
        "PreventionEffect$ True | Description$ Prevent half.\n"
        "SVar:DBReplace:DB$ ReplaceDamage | Amount$ ShieldAmount | SubAbility$ ExileEffect\n"
        "SVar:ExileEffect:DB$ ChangeZone | Defined$ Self | Origin$ Command | Destination$ Exile\n"
        "SVar:ShieldAmount:ReplaceCount$DamageAmount/HalfDown\n";
    const CardFace face = CardScript::parse(QString::fromUtf8(kShield)).faces[0];
    ASSERT_FALSE(face.replacements.isEmpty());
    const ReplacementSpec spec = ReplacementSpec::parse(face, face.replacements[0]);
    EXPECT_TRUE(spec.kind == ReplacementSpec::DamageAmountLine);
    EXPECT_TRUE(spec.damageAmount().filter.retiresEffect);
    EXPECT_TRUE(spec.damageAmount().mode == ReplacementSpec::DamageAmount::HalfDown);
    EXPECT_TRUE(spec.damageAmount().filter.supported());
    EXPECT_FALSE(spec.damageAmount().filter.permanentSupported());
}

// A ReplaceDamage SubAbility that is not the self-exile tail is still refused.
TEST(T8_647Damage, ReplaceDamageOtherSubAbilityIsNotRead)
{
    static const char *kOther =
        "Name:Made Up Shield\n"
        "ManaCost:1\n"
        "Types:Artifact\n"
        "R:Event$ DamageDone | ValidSource$ Card.Creature | ValidTarget$ You | ReplaceWith$ DBReplace | "
        "PreventionEffect$ True | Description$ Prevent half.\n"
        "SVar:DBReplace:DB$ ReplaceDamage | Amount$ ShieldAmount | SubAbility$ Other\n"
        "SVar:Other:DB$ GainLife | LifeAmount$ 1\n"
        "SVar:ShieldAmount:ReplaceCount$DamageAmount/HalfDown\n";
    const CardFace face = CardScript::parse(QString::fromUtf8(kOther)).faces[0];
    ASSERT_FALSE(face.replacements.isEmpty());
    EXPECT_FALSE(ReplacementSpec::parse(face, face.replacements[0]).kind == ReplacementSpec::DamageAmountLine);
}
