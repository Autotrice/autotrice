// t8-223 Condition gates: after-<api> links (part 5 of 7). The reasons in scope are the gate keys whose reader is
// missing behind an earlier link: `condition:Optional`, `condition:Bargain`, `condition:Evolve`,
// `condition:Foretold` and Paliano's draft-chosen colour. Scripts are the card shapes the coverage dump listed.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/link_condition.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/static_condition.h>

using namespace rules;

namespace
{
FaceSupport support(const QString &text)
{
    return checkSupport(CardScript::parse(text).faces[0]);
}

QString reasonsOf(const FaceSupport &s)
{
    QStringList all;
    for (const AbilitySupport &ability : s.abilities) {
        all.append(ability.reasons);
    }
    return all.join(QStringLiteral(", "));
}
} // namespace

// --- Optional on a gated link: the "may" is asked after the gate holds ------------------------------------------

TEST(T8_223ConditionGatesAfterApiLinksP5, OptionalOnAnUnguardableChainStaysManual)
{
    // The gate counts counters an earlier link adds, so it must be read when the link is reached, and the chain's
    // later Remember$ link can't be guarded: the Optional stays manual rather than run a stale gate.
    const QString text =
        QStringLiteral("Name:Unguarded Optional Test\nManaCost:1 G\nTypes:Sorcery\n"
                       "A:SP$ PutCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ 1 | SubAbility$ DBOpt\n"
                       "SVar:DBOpt:DB$ ChangeZone | Origin$ Battlefield | Destination$ Hand | Defined$ Self | "
                       "Optional$ True | ConditionCheckSVar$ X | SubAbility$ DBLater\n"
                       "SVar:DBLater:DB$ Pump | Defined$ Self | NumAtt$ +1 | Remember$ True\n"
                       "SVar:X:Count$CardCounters.P1P1\n");
    const FaceSupport s = support(text);
    EXPECT_TRUE(reasonsOf(s).contains(QStringLiteral("condition:Optional"))) << reasonsOf(s).toStdString();
}

TEST(T8_223ConditionGatesAfterApiLinksP5, ClaimJumper)
{
    const QString text =
        QStringLiteral("Name:Claim Jumper\nManaCost:2 W\nTypes:Creature Rabbit Mercenary\nPT:3/3\nK:Vigilance\n"
                       "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | CheckSVar$ X | SVarCompare$ GTY "
                       "| OptionalDecider$ You | ValidCard$ Card.Self | Execute$ TrigChange\n"
                       "SVar:TrigChange:DB$ ChangeZone | Origin$ Library | Destination$ Battlefield | "
                       "ChangeType$ Land.Plains | ChangeNum$ 1 | RememberChanged$ True | Tapped$ True | "
                       "NoShuffle$ True | SubAbility$ DBChangeZone\n"
                       "SVar:DBChangeZone:DB$ ChangeZone | Optional$ True | Origin$ Library | "
                       "Destination$ Battlefield | ConditionCheckSVar$ X | ConditionSVarCompare$ GTY | "
                       "ChangeType$ Land.Plains | ChangeNum$ 1 | RememberChanged$ True | Tapped$ True | "
                       "NoShuffle$ True | SubAbility$ DBShuffle\n"
                       "SVar:DBShuffle:DB$ Shuffle | Defined$ You | ConditionDefined$ Remembered | "
                       "ConditionPresent$ Card | ConditionCompare$ GE1 | SubAbility$ DBCleanup\n"
                       "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
                       "SVar:X:PlayerCountOpponents$HighestValid Land.YouCtrl\n"
                       "SVar:Y:Count$Valid Land.YouCtrl\n");
    const FaceSupport s = support(text);
    EXPECT_FALSE(reasonsOf(s).contains(QStringLiteral("condition:Optional"))) << reasonsOf(s).toStdString();
}

TEST(T8_223ConditionGatesAfterApiLinksP5, CourtOfVantress)
{
    const QString text =
        QStringLiteral("Name:Court of Vantress\nManaCost:2 U U\nTypes:Enchantment\n"
                       "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | "
                       "Execute$ TrigMonarch\n"
                       "SVar:TrigMonarch:DB$ BecomeMonarch\n"
                       "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | TriggerZones$ Battlefield | "
                       "Execute$ TrigCloneCopy\n"
                       "SVar:TrigCloneCopy:DB$ Clone | Optional$ True | GainThisAbility$ True | "
                       "AddSVars$ TrigCloneCopy | TgtPrompt$ Select up to one other target enchantment or artifact "
                       "| ValidTgts$ Artifact.Other,Enchantment.Other | TargetMin$ 0 | TargetMax$ 1 | "
                       "ConditionCheckSVar$ X | ConditionSVarCompare$ LT1 | SubAbility$ DBCopy\n"
                       "SVar:DBCopy:DB$ CopyPermanent | Optional$ True | Defined$ Targeted | "
                       "ConditionCheckSVar$ X | ConditionSVarCompare$ GE1\n"
                       "SVar:X:Count$Monarch.1.0\n");
    const FaceSupport s = support(text);
    EXPECT_FALSE(reasonsOf(s).contains(QStringLiteral("condition:Optional"))) << reasonsOf(s).toStdString();
}

TEST(T8_223ConditionGatesAfterApiLinksP5, MistbreathElder)
{
    const QString text =
        QStringLiteral("Name:Mistbreath Elder\nManaCost:G\nTypes:Creature Frog Warrior\nPT:2/2\n"
                       "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | TriggerZones$ Battlefield | "
                       "Execute$ TrigBounce\n"
                       "SVar:TrigBounce:DB$ ChangeZone | Origin$ Battlefield | Destination$ Hand | "
                       "ChangeType$ Creature.StrictlyOther+YouCtrl | ChangeNum$ 1 | Mandatory$ True | "
                       "Hidden$ True | RememberChanged$ True | SubAbility$ DBPutCounter\n"
                       "SVar:DBPutCounter:DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ 1 | "
                       "ConditionCheckSVar$ X | SubAbility$ DBChangeZone\n"
                       "SVar:DBChangeZone:DB$ ChangeZone | Origin$ Battlefield | Destination$ Hand | "
                       "Optional$ True | ConditionCheckSVar$ X | ConditionSVarCompare$ LE0 | "
                       "SubAbility$ DBCleanup\n"
                       "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
                       "SVar:X:Remembered$Amount\n");
    const FaceSupport s = support(text);
    EXPECT_FALSE(reasonsOf(s).contains(QStringLiteral("condition:Optional"))) << reasonsOf(s).toStdString();
}

TEST(T8_223ConditionGatesAfterApiLinksP5, SoulbrightFlamekin)
{
    const QString text =
        QStringLiteral("Name:Soulbright Flamekin\nManaCost:1 R\nTypes:Creature Elemental Shaman\nPT:2/1\n"
                       "A:AB$ Pump | Cost$ 2 | ValidTgts$ Creature | KW$ Trample | SubAbility$ SoulbrightMana\n"
                       "SVar:SoulbrightMana:DB$ Mana | Produced$ R R R R R R R R | ConditionCheckSVar$ "
                       "SoulbrightNum | ConditionSVarCompare$ EQ3 | Optional$ True\n"
                       "SVar:SoulbrightNum:Count$ResolvedThisTurn\n");
    const FaceSupport s = support(text);
    EXPECT_FALSE(reasonsOf(s).contains(QStringLiteral("condition:Optional"))) << reasonsOf(s).toStdString();
}

// --- Bargain: a cast flag -------------------------------------------------------------

TEST(T8_223ConditionGatesAfterApiLinksP5, BargainCastFlag)
{
    const QString text =
        QStringLiteral("Name:Archon's Glory Test\nManaCost:W\nTypes:Instant\n"
                       "A:SP$ Pump | ValidTgts$ Creature | NumAtt$ +2 | NumDef$ +2 | SubAbility$ PumpBargain\n"
                       "SVar:PumpBargain:DB$ Pump | Condition$ Bargain | KW$ Flying & Lifelink | "
                       "Defined$ Targeted\nK:Bargain\n");
    const FaceSupport s = support(text);
    EXPECT_FALSE(reasonsOf(s).contains(QStringLiteral("condition:Bargain"))) << reasonsOf(s).toStdString();
}

TEST(T8_223ConditionGatesAfterApiLinksP5, CastFlagsAreNotDisturbedByAnEarlierLink)
{
    // A cast flag is fixed when the spell was cast: the link after a board change reads it the same.
    const QString text =
        QStringLiteral("Name:Cast Flag Test\nManaCost:1 B\nTypes:Sorcery\n"
                       "A:SP$ PutCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ 1 | SubAbility$ DBPump\n"
                       "SVar:DBPump:DB$ Pump | Defined$ Self | NumAtt$ +2 | Condition$ Foretold\n"
                       "SVar:DBScry:DB$ Scry | ScryNum$ 2 | Condition$ Bargain\n"
                       "K:Foretell:1 B\nK:Bargain\n");
    const FaceSupport s = support(text);
    EXPECT_FALSE(reasonsOf(s).contains(QStringLiteral("condition:after-"))) << reasonsOf(s).toStdString();
    EXPECT_FALSE(reasonsOf(s).contains(QStringLiteral("condition:Bargain"))) << reasonsOf(s).toStdString();
    EXPECT_FALSE(reasonsOf(s).contains(QStringLiteral("condition:Foretold"))) << reasonsOf(s).toStdString();
}

// --- Evolve: a trigger gate -----------------------------------------------------------

TEST(T8_223ConditionGatesAfterApiLinksP5, EvolveTriggerGate)
{
    const QString text =
        QStringLiteral("Name:Evolving Adaptive Test\nManaCost:G\nTypes:Creature Lizard\nPT:0/0\n"
                       "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | "
                       "ValidCard$ Creature.YouCtrl+Other | Condition$ Evolve | TriggerZones$ Battlefield | "
                       "Execute$ TrigPutCounter\n"
                       "SVar:TrigPutCounter:DB$ PutCounter | CounterType$ OIL\n");
    const FaceSupport s = support(text);
    EXPECT_FALSE(reasonsOf(s).contains(QStringLiteral("condition:Evolve"))) << reasonsOf(s).toStdString();
    EXPECT_TRUE(s.abilities[0].supported) << s.abilities[0].reasons.join(", ").toStdString();
}

// --- Foretold: a cast flag ------------------------------------------------------------

TEST(T8_223ConditionGatesAfterApiLinksP5, ForetoldCastFlag)
{
    const QString text = QStringLiteral("Name:Poison the Cup Test\nManaCost:1 B B\nTypes:Instant\n"
                                        "A:SP$ Destroy | ValidTgts$ Creature | SubAbility$ DBScry\n"
                                        "SVar:DBScry:DB$ Scry | ScryNum$ 2 | Condition$ Foretold\n"
                                        "K:Foretell:1 B\n");
    const FaceSupport s = support(text);
    EXPECT_FALSE(reasonsOf(s).contains(QStringLiteral("condition:Foretold"))) << reasonsOf(s).toStdString();
}

// --- Paliano: the draft-chosen colour --------------------------------------------------

TEST(T8_223ConditionGatesAfterApiLinksP5, PalianoDraftColourStaysManual)
{
    // No game can know the colours chosen while drafting: the mana ability's Condition$ is a sentence, not a
    // named condition, so the activation gate refuses it and the card stays manual.
    const QString text =
        QStringLiteral("Name:Paliano Test\nManaCost:no cost\nTypes:Legendary Land\n"
                       "A:AB$ Mana | Cost$ T | Produced$ Any | "
                       "Condition$ Add one mana of any color chosen as you drafted cards named CARDNAME.\n");
    const FaceSupport s = support(text);
    EXPECT_TRUE(reasonsOf(s).contains(QStringLiteral("param:Mana.Condition"))) << reasonsOf(s).toStdString();
}
