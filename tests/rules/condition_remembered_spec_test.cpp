// F1: condition:Remembered (a registered family's ConditionCheckSVar$ counting what an earlier link of the same
// resolve remembered) and Effect | RememberObjects$ Targeted behind a targeted parent link.
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList reasonsOf(const char *ability, const char *extra = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ") + QString::fromLatin1(ability) +
                         QLatin1Char('\n') + QString::fromLatin1(extra);
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return s.abilities.size() == 1 ? s.abilities[0].reasons : QStringList{QStringLiteral("no-ability")};
}

bool supported(const char *ability, const char *extra = "")
{
    return reasonsOf(ability, extra).isEmpty();
}

const char *kBig = "SVar:Big:Mode$ Continuous | Affected$ Card.IsRemembered | AddPower$ 2 | AddToughness$ 2\n";
} // namespace

// --- Effect | RememberObjects$ Targeted keeps the parent's target ---------------------------------------------------

TEST(ConditionRememberedSpecTest, EffectKeepsTheParentLinksTarget)
{
    const QByteArray extra = QByteArray("SVar:DBFx:DB$ Effect | RememberObjects$ Targeted | StaticAbilities$ Big | "
                                        "Duration$ EndOfTurn\n") +
                             kBig;
    EXPECT_TRUE(supported("Destroy | ValidTgts$ Creature | SubAbility$ DBFx", extra.constData()));
}

TEST(ConditionRememberedSpecTest, EffectWithoutAnEarlierTargetStaysManual)
{
    const QByteArray extra = QByteArray("SVar:DBFx:DB$ Effect | RememberObjects$ Targeted | StaticAbilities$ Big | "
                                        "Duration$ EndOfTurn\n") +
                             kBig;
    EXPECT_TRUE(reasonsOf("Draw | NumCards$ 1 | SubAbility$ DBFx", extra.constData()).contains("targets:none"));
}

// The support check's "earlier target" is any earlier targeted link; the server's parent target is the latest targeted
// link (server_card_effects.cpp: an untargeted link's parent is the latest targeted link), so they agree.
TEST(ConditionRememberedSpecTest, EffectKeepsTheTargetAcrossAnUntargetedLinkInBetween)
{
    const QByteArray extra = QByteArray("SVar:DBDraw:DB$ Draw | NumCards$ 1 | SubAbility$ DBFx\n"
                                        "SVar:DBFx:DB$ Effect | RememberObjects$ Targeted | StaticAbilities$ Big | "
                                        "Duration$ EndOfTurn\n") +
                             kBig;
    EXPECT_TRUE(
        supported("Pump | ValidTgts$ Creature | NumAtt$ 1 | NumDef$ 1 | SubAbility$ DBDraw", extra.constData()));
}

// --- ConditionCheckSVar$ counting the remembered cards ---------------------------------------------------------------

TEST(ConditionRememberedSpecTest, RememberedSizeGateStandsBehindAProducer)
{
    EXPECT_EQ(reasonsOf("Discard | Mode$ TgtChoose | NumCards$ 2 | Defined$ You | RememberDiscarded$ True | "
                        "SubAbility$ DBInv",
                        "SVar:DBInv:DB$ Investigate | ConditionCheckSVar$ Count | ConditionSVarCompare$ GE2\n"
                        "SVar:Count:Remembered$Amount\n"),
              QStringList{});
}

TEST(ConditionRememberedSpecTest, RememberedSizeGateWithoutAProducerStaysManual)
{
    EXPECT_TRUE(reasonsOf("Draw | NumCards$ 1 | SubAbility$ DBInv",
                          "SVar:DBInv:DB$ Investigate | ConditionCheckSVar$ Count | ConditionSVarCompare$ GE2\n"
                          "SVar:Count:Remembered$Amount\n")
                    .contains("condition:Remembered"));
}

TEST(ConditionRememberedSpecTest, RememberedCardValueGateStandsBehindAPlannedProducer)
{
    // T5b: the guard is handed the planned cards, so a card property is read when the step runs.
    EXPECT_EQ(reasonsOf("Discard | Mode$ TgtChoose | NumCards$ 1 | Defined$ You | RememberDiscarded$ True | "
                        "SubAbility$ DBInv",
                        "SVar:DBInv:DB$ Investigate | ConditionCheckSVar$ Count | ConditionSVarCompare$ GE2\n"
                        "SVar:Count:Remembered$CardPower\n"),
              QStringList{});
}

TEST(ConditionRememberedSpecTest, RememberedSizeGateAfterASecondProducerStaysManual)
{
    // A producer after the first one could grow the list the gate reads; the chain check keeps that form manual.
    EXPECT_FALSE(reasonsOf("Discard | Mode$ TgtChoose | NumCards$ 1 | Defined$ You | RememberDiscarded$ True | "
                           "SubAbility$ DBMore",
                           "SVar:DBMore:DB$ Discard | Mode$ TgtChoose | NumCards$ 1 | Defined$ You | "
                           "RememberDiscarded$ True | SubAbility$ DBInv\n"
                           "SVar:DBInv:DB$ Investigate | ConditionCheckSVar$ Count | ConditionSVarCompare$ GE2\n"
                           "SVar:Count:Remembered$Amount\n")
                     .isEmpty());
}
