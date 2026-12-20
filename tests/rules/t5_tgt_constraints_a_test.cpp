// t5a-tgt-constraints-a: the dotless target constraints the shared target reader judges.
// TargetType$ on a plain stack link, TargetsAtRandom$ and ExchangeControl's shared-type keys are
// read; forms the server does not enforce stay manual. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/count_expr.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList reasonsFor(const char *ability, const char *extra = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ") + QString::fromLatin1(ability) +
                         QLatin1Char('\n') + QString::fromLatin1(extra);
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    QStringList out = s.vetoReasons;
    for (const AbilitySupport &each : s.abilities) {
        out.append(each.reasons);
    }
    return out;
}

bool supported(const char *ability, const char *extra = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ") + QString::fromLatin1(ability) +
                         QLatin1Char('\n') + QString::fromLatin1(extra);
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    if (!s.vetoReasons.isEmpty() || s.abilities.size() != 1) {
        return false;
    }
    return s.abilities[0].supported;
}

bool hasReason(const char *ability, const char *reason, const char *extra = "")
{
    return reasonsFor(ability, extra).contains(QString::fromLatin1(reason));
}
} // namespace

// TargetsForEachPlayer$ goes with a target count the resolve works out (OneEach): the count is a
// CountExpr the target checks read, not a use of this link's own target.
TEST(T5TgtConstraintsATest, TargetsForEachPlayerReadsTheOneEachCount)
{
    const QMap<QString, QString> oneEach{{QStringLiteral("OneEach"), QStringLiteral("PlayerCountOpponents$Amount")}};
    const CountExpr expr = CountExpr::parseAmount(QStringLiteral("OneEach"), oneEach);
    EXPECT_TRUE(expr.isSupported());
    EXPECT_FALSE(expr.usesTarget());
    EXPECT_TRUE(supported("GainControl | ValidTgts$ Artifact.OppCtrl | TargetMin$ 0 | TargetMax$ OneEach | "
                          "TargetsForEachPlayer$ True",
                          "SVar:OneEach:PlayerCountOpponents$Amount\n"));
    // Without the SVar the bound is not a count the server can work out.
    EXPECT_TRUE(hasReason("GainControl | ValidTgts$ Artifact.OppCtrl | TargetMin$ 0 | TargetMax$ OneEach | "
                          "TargetsForEachPlayer$ True",
                          "param:GainControl.TargetMax"));
}

// TargetType$ Spell on a plain stack link is the server's own restriction: it offers spells, never
// ability tokens, for every API but the families that read TargetType themselves.
TEST(T5TgtConstraintsATest, TargetTypeSpellIsTheStackTarget)
{
    EXPECT_TRUE(supported("TargetOnly | ValidTgts$ Card | TgtZone$ Stack | TargetType$ Spell"));
    EXPECT_TRUE(hasReason("TargetOnly | ValidTgts$ Card | TgtZone$ Stack | TargetType$ Creature",
                          "param:TargetOnly.TargetType"));
    // Stack targeting is what makes Spell a restriction: on the battlefield it names nothing.
    EXPECT_TRUE(hasReason("TargetOnly | ValidTgts$ Creature | TargetType$ Spell", "param:TargetOnly.TargetType"));
}

// TargetsAtRandom$ True is read for a link that has targets and a fixed count the server can pick.
TEST(T5TgtConstraintsATest, TargetsAtRandomIsReadForATargetedLink)
{
    EXPECT_TRUE(supported("DealDamage | ValidTgts$ Creature | NumDmg$ 2 | TargetsAtRandom$ True"));
    EXPECT_TRUE(supported("Tap | ValidTgts$ Creature | TargetsAtRandom$ True"));
    EXPECT_TRUE(hasReason("Tap | TargetsAtRandom$ True", "param:Tap.TargetsAtRandom"));
    EXPECT_TRUE(hasReason("DealDamage | ValidTgts$ Creature | NumDmg$ 2 | TargetsAtRandom$ False",
                          "param:DealDamage.TargetsAtRandom"));
    // A count only known at resolve cannot be picked blindly.
    EXPECT_TRUE(
        hasReason("Tap | ValidTgts$ Creature | TargetMax$ X | TargetsAtRandom$ True", "param:Tap.TargetsAtRandom"));
}

// ExchangeControl swaps two permanents; its shared-type keys are read when the link names the
// parent target it compares with.
TEST(T5TgtConstraintsATest, ExchangeControlReadsTheSharedTargetConstraints)
{
    EXPECT_TRUE(supported("ExchangeControl | ValidTgts$ Permanent.OppCtrl | Defined$ ParentTarget | "
                          "TargetsWithSharedCardType$ ParentTarget"))
        << reasonsFor("ExchangeControl | ValidTgts$ Permanent.OppCtrl | Defined$ ParentTarget | "
                      "TargetsWithSharedCardType$ ParentTarget")
               .join(", ")
               .toStdString();
    EXPECT_TRUE(supported("ExchangeControl | ValidTgts$ Permanent.OppCtrl | Defined$ ParentTarget | "
                          "TargetsWithSharedCardType$ ParentTarget | TargetsWithSharedTypes$ Artifact,Creature"));
    EXPECT_TRUE(supported("ExchangeControl | ValidTgts$ Creature.OppCtrl | Defined$ ParentTarget | "
                          "TargetsWithRelatedProperty$ LEPower"))
        << reasonsFor("ExchangeControl | ValidTgts$ Creature.OppCtrl | Defined$ ParentTarget | "
                      "TargetsWithRelatedProperty$ LEPower")
               .join(", ")
               .toStdString();
    EXPECT_TRUE(supported("ExchangeControl | ValidTgts$ Permanent.OppCtrl | Defined$ ParentTarget | "
                          "TargetsWithRelatedProperty$ LECMC"))
        << reasonsFor("ExchangeControl | ValidTgts$ Permanent.OppCtrl | Defined$ ParentTarget | "
                      "TargetsWithRelatedProperty$ LECMC")
               .join(", ")
               .toStdString();
}

TEST(T5TgtConstraintsATest, ExchangeControlRefusesFormsItCannotRead)
{
    EXPECT_TRUE(hasReason("ExchangeControl | ValidTgts$ Permanent.OppCtrl | Defined$ ParentTarget | "
                          "TargetsWithSharedCardType$ Frobnicated",
                          "param:ExchangeControl.TargetsWithSharedCardType"));
    // The shared-type keys compare with the parent target, so the link must name it.
    EXPECT_TRUE(hasReason("ExchangeControl | ValidTgts$ Permanent.OppCtrl | TargetsWithSharedCardType$ Remembered",
                          "param:ExchangeControl.TargetsWithSharedCardType"));
    EXPECT_TRUE(hasReason("ExchangeControl | ValidTgts$ Permanent.OppCtrl | Defined$ ParentTarget | "
                          "TargetsWithSharedCardType$ ParentTarget | TargetsWithSharedTypes$ Artifact,Frobnicated",
                          "param:ExchangeControl.TargetsWithSharedTypes"));
    EXPECT_TRUE(hasReason("ExchangeControl | ValidTgts$ Permanent.OppCtrl | Defined$ ParentTarget | "
                          "TargetsWithRelatedProperty$ GEPower",
                          "param:ExchangeControl.TargetsWithRelatedProperty"));
    EXPECT_TRUE(hasReason("ExchangeControl | ValidTgts$ Creature.OppCtrl | TargetsWithRelatedProperty$ LEPower",
                          "param:ExchangeControl.TargetsWithRelatedProperty"));
}
