// t8-712: a trigger's `CollectEvidence<N>` cost is paid as a graveyard exile pick whose mana values total at least N.
// Forage (a choice of two payments) and an X amount stay manual. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/unless_spec.h>

using namespace rules;

namespace
{
const char *kEnters = "T:Mode$ ChangesZone | ValidCard$ Card.Self | Origin$ Any | Destination$ Battlefield | "
                      "Execute$ TrigX | TriggerDescription$ x\n";
const char *kDies = "T:Mode$ ChangesZone | ValidCard$ Card.Self | Origin$ Battlefield | Destination$ Graveyard | "
                    "Execute$ TrigX | TriggerDescription$ x\n";

QStringList reasonsOf(const char *trigger, const char *execute, const char *extra = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Creature Test\nPT:1/1\n") +
                         QString::fromLatin1(trigger) + QStringLiteral("SVar:TrigX:") + QString::fromLatin1(execute) +
                         QLatin1Char('\n') + QString::fromLatin1(extra);
    const CardFace face = CardScript::parse(text).faces[0];
    return face.triggers.isEmpty() ? QStringList{QStringLiteral("(no trigger)")}
                                   : checkTriggerLine(face, face.triggers[0]);
}

UnlessSpec specOf(const char *cost)
{
    const QMap<QString, QString> svars;
    return UnlessSpec::parse(UnlessSpec::fromTriggerCost(ScriptAbility::parse(
                                 QStringLiteral("AB$ Draw | Cost$ %1").arg(QString::fromLatin1(cost)))),
                             &svars);
}
} // namespace

TEST(T8CostEvidenceForage, CollectEvidenceIsAGraveyardPickByTotalManaValue)
{
    const UnlessSpec spec = specOf("CollectEvidence<4>");
    ASSERT_TRUE(spec.isSupported()) << spec.unsupported.join(',').toStdString();
    ASSERT_TRUE(spec.hasPart);
    const ScriptAbility pay = spec.paymentLink();
    EXPECT_EQ(pay.api, QStringLiteral("ChangeZone"));
    EXPECT_EQ(pay.param(QStringLiteral("Origin")), QStringLiteral("Graveyard"));
    EXPECT_EQ(pay.param(QStringLiteral("Destination")), QStringLiteral("Exile"));
    EXPECT_EQ(pay.param(QStringLiteral("MinTotalCMC")), QStringLiteral("4"));
    EXPECT_EQ(pay.param(QStringLiteral("AnyNumber")), QStringLiteral("True"));
    // The link the server runs passes the support check by itself.
    const QStringList refused = checkAbilityLink(pay, true, nullptr, TriggerScope());
    EXPECT_TRUE(refused.isEmpty()) << refused.join(QLatin1Char(',')).toStdString();
}

TEST(T8CostEvidenceForage, TriggersWithACollectEvidenceCostAreSupported)
{
    const auto joined = [](const QStringList &reasons) { return reasons.join(QLatin1Char(',')).toStdString(); };
    // Evidence Examiner / Surveillance Monitor: an empty effect carrying the cost.
    EXPECT_EQ(joined(reasonsOf(kEnters, "AB$ Pump | Cost$ CollectEvidence<4> | AILogic$ Always")), "");
    // Izoni: the cost gates a token.
    EXPECT_EQ(joined(reasonsOf(kEnters, "AB$ Token | Cost$ CollectEvidence<4> | TokenScript$ c_1_1_a_thopter_flying")),
              "");
    // Lamplight Phoenix's cost: the dying card's exile, then the evidence (its own effect is judged separately).
    EXPECT_EQ(joined(reasonsOf(kDies, "AB$ Draw | Cost$ ExileAnyGrave<1/Card.TriggeredNewCard> CollectEvidence<4>")),
              "");
}

TEST(T8CostEvidenceForage, AnXAmountStaysManual)
{
    EXPECT_FALSE(specOf("CollectEvidence<X>").isSupported());
}

TEST(T8CostEvidenceForage, ForageIsReadAsATriggersOwnCost)
{
    // Since #3896 the payer picks one of forage's two payments.
    const UnlessSpec spec = specOf("Forage");
    EXPECT_TRUE(spec.isSupported()) << spec.unsupported.join(',').toStdString();
    EXPECT_TRUE(spec.hasForage());
    EXPECT_EQ(reasonsOf(kEnters, "AB$ Pump | Cost$ Forage").join(QLatin1Char(',')).toStdString(), "");
}

TEST(T8CostEvidenceForage, PromptTextNamesTheEvidenceCost)
{
    const UnlessSpec spec = specOf("CollectEvidence<4>");
    ASSERT_TRUE(spec.hasPart);
    EXPECT_EQ(spec.partText(), QStringLiteral("collect evidence 4"));
}

TEST(T8CostEvidenceForage, NothingAndImmediateTriggerCarryTheCostAndXStaysManual)
{
    const auto joined = [](const QStringList &reasons) { return reasons.join(QLatin1Char(',')).toStdString(); };
    // Evidence Examiner / Surveillance Monitor: `AB$ Nothing` with the cost, a CollectEvidence mode doing the work.
    EXPECT_EQ(joined(reasonsOf(kEnters, "AB$ Nothing | Cost$ CollectEvidence<4>")), "");
    // Sample Collector: a reflexive trigger gated by the cost.
    EXPECT_EQ(joined(reasonsOf(kEnters, "AB$ ImmediateTrigger | Cost$ CollectEvidence<3> | Execute$ TrigGo",
                               "SVar:TrigGo:DB$ Draw\n")),
              "");
    // t8-967: an X amount the payer announces (`X:Count$xPaid`) is read as a trigger's own cost ...
    EXPECT_TRUE(reasonsOf(kEnters, "AB$ Pump | Cost$ CollectEvidence<X>", "SVar:X:Count$xPaid\n").isEmpty());
    // ... but one no SVar defines stays manual.
    EXPECT_FALSE(reasonsOf(kEnters, "AB$ Pump | Cost$ CollectEvidence<X>").isEmpty());
}

TEST(T8CostEvidenceForage, MinTotalCmcWithChangeNumStaysManual)
{
    const ScriptAbility link = ScriptAbility::parse(QStringLiteral(
        "DB$ ChangeZone | Origin$ Graveyard | Destination$ Exile | Hidden$ True | Mandatory$ True | AnyNumber$ True | "
        "ChangeType$ Card | MinTotalCMC$ 4 | ChangeNum$ 2 | DefinedPlayer$ You"));
    EXPECT_FALSE(checkAbilityLink(link, true, nullptr, TriggerScope()).isEmpty());
}
