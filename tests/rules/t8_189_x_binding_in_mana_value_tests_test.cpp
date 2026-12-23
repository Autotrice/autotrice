// t8-189: X (and Y) binding in mana-value tests. A selector that tests a card's mana value against an SVar
// (`Creature.cmcLEX`, `Permanent.nonLand+cmcLEY`) is readable when the ability carries a countable variable of
// that name, and is refused otherwise. Scripts are made-up cards; the CardFacts are built by hand.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/copy_spec.h>
#include <libcockatrice/rules/link_condition.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/valid_selector.h>

using namespace rules;

namespace
{
QString face(const QString &ability, const QString &extra = {})
{
    return QStringLiteral("Name:Test Card\nManaCost:1\nTypes:Instant\nA:") + ability + QLatin1Char('\n') + extra;
}

QStringList reasonsFor(const QString &script)
{
    const FaceSupport support = checkSupport(CardScript::parse(script).faces[0]);
    QStringList out;
    for (const AbilitySupport &ability : support.abilities) {
        out.append(ability.reasons);
    }
    out.removeDuplicates();
    return out;
}

CardFacts permanent(int cmc, const QStringList &types = {QStringLiteral("Artifact")})
{
    CardFacts facts;
    facts.typesKnown = true;
    facts.types = types;
    facts.cmcKnown = true;
    facts.cmc = cmc;
    return facts;
}
} // namespace

// A targeted copy reads the SVar its ValidTgts$ names: Here Comes a New Hero! is
// `CopyPermanent | ValidTgts$ Creature.cmcLEX | TargetMin$ 0 | TargetMax$ 1` with `X: Count$xPaid`.
TEST(T8_189XBindingManaValue, CopyPermanentValidTgtsReadsCountableX)
{
    const QString reason = reasonsFor(face(QStringLiteral("SP$ CopyPermanent | ValidTgts$ Creature.cmcLEX | "
                                                          "TargetMin$ 0 | TargetMax$ 1"),
                                           QStringLiteral("SVar:X:Count$xPaid")))
                               .join(QLatin1Char(','));
    EXPECT_TRUE(reason.isEmpty()) << reason.toStdString();
}

TEST(T8_189XBindingManaValue, CopyPermanentValidTgtsWithoutXStaysManual)
{
    const QStringList reasons = reasonsFor(face(QStringLiteral("SP$ CopyPermanent | ValidTgts$ Creature.cmcLEX | "
                                                               "TargetMin$ 0 | TargetMax$ 1")));
    EXPECT_TRUE(reasons.contains(QStringLiteral("valid:cmcLEX"))) << reasons.join(QLatin1Char(',')).toStdString();
}

TEST(T8_189XBindingManaValue, CopyPermanentValidTgtsWithUncountableXStaysManual)
{
    const QStringList reasons = reasonsFor(
        face(QStringLiteral("SP$ CopyPermanent | ValidTgts$ Creature.cmcLEX"), QStringLiteral("SVar:X:Count$Bogus")));
    EXPECT_TRUE(reasons.contains(QStringLiteral("valid:cmcLEX"))) << reasons.join(QLatin1Char(',')).toStdString();
}

// Choices$ names a card to pick, not a target: no X is bound there, so it keeps the plain parse even when the
// ability carries an X.
TEST(T8_189XBindingManaValue, CopyPermanentChoicesDoesNotReadX)
{
    const QStringList reasons = reasonsFor(
        face(QStringLiteral("SP$ CopyPermanent | Choices$ Creature.cmcLEX"), QStringLiteral("SVar:X:Count$xPaid")));
    EXPECT_TRUE(reasons.contains(QStringLiteral("valid:cmcLEX"))) << reasons.join(QLatin1Char(',')).toStdString();
}

// CopySpec keeps the named variable so the server can bind it, and keeps the reason when there is none.
TEST(T8_189XBindingManaValue, CopySpecNamesTheVariableItWillBind)
{
    const ScriptAbility line = ScriptAbility::parse(
        QStringLiteral("SP$ CopyPermanent | ValidTgts$ Creature.cmcLEX | TargetMin$ 0 | TargetMax$ 1"));
    CopySpec withX;
    ASSERT_TRUE(CopySpec::parse(line, {{QStringLiteral("X"), QStringLiteral("Count$xPaid")}}, withX));
    EXPECT_TRUE(withX.isSupported()) << withX.unsupported.join(QLatin1Char(',')).toStdString();
    EXPECT_TRUE(withX.tgts.usesX());
    EXPECT_EQ(withX.tgts.xVar, QStringLiteral("X"));

    CopySpec withoutX;
    ASSERT_TRUE(CopySpec::parse(line, {}, withoutX));
    EXPECT_FALSE(withoutX.isSupported());
    EXPECT_TRUE(withoutX.unsupported.contains(QStringLiteral("valid:cmcLEX")));
}

// The generic ConditionPresent$ gate reads Y too (Prismatic Ending:
// `ConditionDefined$ Targeted | ConditionPresent$ Permanent.nonLand+cmcLEY | ConditionCompare$ EQ1` with
// `Y: Count$Converge`).
TEST(T8_189XBindingManaValue, LinkGateReadsYFromTheAbility)
{
    const ScriptAbility link =
        ScriptAbility::parse(QStringLiteral("DB$ Destroy | ValidTgts$ Permanent | ConditionDefined$ Targeted | "
                                            "ConditionPresent$ Permanent.nonLand+cmcLEY | ConditionCompare$ EQ1"));
    const LinkGate gate = LinkGate::parse(link);
    EXPECT_TRUE(gate.present);
    EXPECT_TRUE(gate.isSupported()) << gate.reasons.join(QLatin1Char(',')).toStdString();
    EXPECT_TRUE(gate.selector.usesX());
    EXPECT_EQ(gate.selector.xVar, QStringLiteral("Y"));
}

TEST(T8_189XBindingManaValue, LinkGateWithCountableYIsSupported)
{
    const QString script = face(QStringLiteral("SP$ Destroy | ValidTgts$ Permanent | ConditionDefined$ Targeted | "
                                               "ConditionPresent$ Permanent.nonLand+cmcLEY | ConditionCompare$ EQ1"),
                                QStringLiteral("SVar:Y:Count$Converge"));
    const QString reason = reasonsFor(script).join(QLatin1Char(','));
    EXPECT_TRUE(reason.isEmpty()) << reason.toStdString();
}

TEST(T8_189XBindingManaValue, LinkGateWithoutYStaysManual)
{
    const QStringList reasons =
        reasonsFor(face(QStringLiteral("SP$ Destroy | ValidTgts$ Permanent | ConditionDefined$ Targeted | "
                                       "ConditionPresent$ Permanent.nonLand+cmcLEY | ConditionCompare$ EQ1")));
    EXPECT_FALSE(reasons.isEmpty());
}

TEST(T8_189XBindingManaValue, LinkGateReadsXFromTheAbility)
{
    const QString reason = reasonsFor(face(QStringLiteral("SP$ Destroy | ValidTgts$ Permanent | "
                                                          "ConditionPresent$ Creature.cmcLEX | ConditionCompare$ GE1"),
                                           QStringLiteral("SVar:X:Count$xPaid")))
                               .join(QLatin1Char(','));
    EXPECT_TRUE(reason.isEmpty()) << reason.toStdString();
}

// The parsed test compares the card's mana value against the value bound from the SVar, never against a
// hardcoded X.
TEST(T8_189XBindingManaValue, ManaValueTestComparesAgainstTheBoundValue)
{
    const QMap<QString, QString> svars{{QStringLiteral("Y"), QStringLiteral("Count$Converge")}};
    ValidSelector selector = ValidSelector::parseWithSVars(QStringLiteral("Permanent.nonLand+cmcLEY"), &svars);
    ASSERT_TRUE(selector.isSupported()) << selector.unsupported.join(QLatin1Char(',')).toStdString();
    EXPECT_TRUE(selector.usesX());
    EXPECT_EQ(selector.xVar, QStringLiteral("Y"));

    // Nothing bound yet: the answer is unknown, not a guess.
    EXPECT_EQ(selector.matches(permanent(3)), Match::Unknown);

    selector.bindX(3);
    EXPECT_EQ(selector.matches(permanent(3)), Match::Yes);
    EXPECT_EQ(selector.matches(permanent(4)), Match::No);
    // nonLand is still a type test beside the mana-value one.
    EXPECT_EQ(selector.matches(permanent(1, {QStringLiteral("Land")})), Match::No);
}
