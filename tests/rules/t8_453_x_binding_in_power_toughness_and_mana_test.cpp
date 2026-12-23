// t8-453: X, Y and named-value binding in power, toughness and mana-value tests. A selector that compares
// one of those stats with an SVar (`Creature.powerLTZ`, `Card.cmcLEX`) is readable when the SVar map it is
// read against can be counted, and the value is bound by the caller that evaluates it (never at parse time).
// The scripts are made-up cards shaped like the Forge ones; the CardFacts are built by hand.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/control_spec.h>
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

CardFacts creature(int power, int toughness = 1, const QStringList &extraTypes = {})
{
    CardFacts facts;
    facts.typesKnown = true;
    facts.types = QStringList{QStringLiteral("Creature")} + extraTypes;
    facts.powerKnown = true;
    facts.power = power;
    facts.toughness = toughness;
    return facts;
}

CardFacts permanent(int cmc)
{
    CardFacts facts;
    facts.typesKnown = true;
    facts.types = {QStringLiteral("Artifact")};
    facts.cmcKnown = true;
    facts.cmc = cmc;
    return facts;
}
} // namespace

// Rangers of Ithilien: `GainControl | ValidTgts$ Creature.powerLTZ` with `Z:Count$CardPower`. The GainControl
// reader reads the face's SVars, so the target test is kept for the picker to bind.
TEST(T8_453XBindingPowerToughnessMana, GainControlTargetReadsNamedSVar)
{
    const QStringList reasons =
        reasonsFor(face(QStringLiteral("AB$ GainControl | ValidTgts$ Creature.powerLTZ | TargetMin$ 0 | TargetMax$ 1 | "
                                       "LoseControl$ LeavesPlay"),
                        QStringLiteral("SVar:Z:Count$CardPower")));
    EXPECT_FALSE(reasons.contains(QStringLiteral("valid:powerLTZ"))) << reasons.join(QLatin1Char(',')).toStdString();
}

// Vodalian Mindsinger: `GainControl | ValidTgts$ Creature.powerLTY` with `Y:TriggeredCard$CardPower`.
TEST(T8_453XBindingPowerToughnessMana, GainControlTargetReadsY)
{
    const QStringList reasons =
        reasonsFor(face(QStringLiteral("AB$ GainControl | ValidTgts$ Creature.powerLTY | LoseControl$ LeavesPlay"),
                        QStringLiteral("SVar:Y:TriggeredCard$CardPower")));
    EXPECT_FALSE(reasons.contains(QStringLiteral("valid:powerLTY"))) << reasons.join(QLatin1Char(',')).toStdString();
}

// Without the SVar the test still names a value nobody has: the line stays manual.
TEST(T8_453XBindingPowerToughnessMana, GainControlTargetWithoutTheSVarStaysManual)
{
    const QStringList reasons = reasonsFor(
        face(QStringLiteral("AB$ GainControl | ValidTgts$ Creature.powerLTZ | LoseControl$ LeavesPlay")));
    EXPECT_TRUE(reasons.contains(QStringLiteral("valid:powerLTZ"))) << reasons.join(QLatin1Char(',')).toStdString();
}

// The SVar exists but the count parser cannot read it: accepting would only rename the problem.
TEST(T8_453XBindingPowerToughnessMana, GainControlTargetWithUnreadableSVarStaysManual)
{
    const QStringList reasons =
        reasonsFor(face(QStringLiteral("AB$ GainControl | ValidTgts$ Creature.powerLTZ | LoseControl$ LeavesPlay"),
                        QStringLiteral("SVar:Z:Count$NoSuchThing")));
    EXPECT_TRUE(reasons.contains(QStringLiteral("valid:powerLTZ"))) << reasons.join(QLatin1Char(',')).toStdString();
}

// ControlSpec keeps the variable name so the picker can bind it, and only when the face defines it.
TEST(T8_453XBindingPowerToughnessMana, ControlSpecKeepsTheVariableItWillBind)
{
    const ScriptAbility line =
        ScriptAbility::parse(QStringLiteral("AB$ GainControl | ValidTgts$ Creature.powerLTZ | LoseControl$ LeavesPlay"));
    const QMap<QString, QString> svars{{QStringLiteral("Z"), QStringLiteral("Count$CardPower")}};
    const ControlSpec withZ = ControlSpec::parse(line, true, &svars);
    ASSERT_TRUE(withZ.tgts.isSupported()) << withZ.tgts.unsupported.join(QLatin1Char(',')).toStdString();
    EXPECT_TRUE(withZ.tgts.usesX());
    EXPECT_EQ(withZ.tgts.xVar, QStringLiteral("Z"));
    EXPECT_FALSE(withZ.reasons.contains(QStringLiteral("valid:powerLTZ")));

    const ControlSpec withoutZ = ControlSpec::parse(line, true);
    EXPECT_FALSE(withoutZ.tgts.isSupported());
    EXPECT_TRUE(withoutZ.reasons.contains(QStringLiteral("valid:powerLTZ")));
}

// parseFace judges each line against its own face's SVars.
TEST(T8_453XBindingPowerToughnessMana, ControlSpecFaceReadsTheFacesSVars)
{
    CardFace parsed = CardScript::parse(
                          QStringLiteral("Name:Test Card\nManaCost:1\nTypes:Creature\nPT:2/2\n"
                                         "A:AB$ GainControl | ValidTgts$ Creature.powerLTZ | LoseControl$ LeavesPlay\n"
                                         "SVar:Z:Count$CardPower\n"))
                          .faces[0];
    const QList<ControlSpec> specs = ControlSpec::parseFace(parsed);
    ASSERT_FALSE(specs.isEmpty());
    EXPECT_TRUE(specs[0].tgts.isSupported()) << specs[0].tgts.unsupported.join(QLatin1Char(',')).toStdString();
    EXPECT_EQ(specs[0].tgts.xVar, QStringLiteral("Z"));
}

// The selector itself keeps X, Y and named variables and compares the stat with the bound value.
TEST(T8_453XBindingPowerToughnessMana, PowerTestReadsTheBoundValue)
{
    const QMap<QString, QString> svars{{QStringLiteral("Z"), QStringLiteral("Count$CardPower")}};
    ValidSelector selector = ValidSelector::parseWithSVars(QStringLiteral("Creature.powerLTZ"), &svars);
    ASSERT_TRUE(selector.isSupported()) << selector.unsupported.join(QLatin1Char(',')).toStdString();
    EXPECT_TRUE(selector.usesX());
    EXPECT_EQ(selector.xVar, QStringLiteral("Z"));
    // Nothing bound yet: unknown, never a guess.
    EXPECT_EQ(selector.matches(creature(2)), Match::Unknown);
    selector.bindX(3);
    EXPECT_EQ(selector.matches(creature(2)), Match::Yes);
    EXPECT_EQ(selector.matches(creature(3)), Match::No); // powerLT is strict
    EXPECT_EQ(selector.matches(creature(4)), Match::No);
}

TEST(T8_453XBindingPowerToughnessMana, ToughnessTestReadsTheBoundValue)
{
    const QMap<QString, QString> svars{{QStringLiteral("X"), QStringLiteral("Count$CardToughness")}};
    ValidSelector selector = ValidSelector::parseWithSVars(QStringLiteral("Creature.toughnessGTX"), &svars);
    ASSERT_TRUE(selector.isSupported()) << selector.unsupported.join(QLatin1Char(',')).toStdString();
    EXPECT_EQ(selector.matches(creature(1, 2)), Match::Unknown);
    selector.bindX(2);
    EXPECT_EQ(selector.matches(creature(1, 3)), Match::Yes);
    EXPECT_EQ(selector.matches(creature(1, 2)), Match::No);
}

TEST(T8_453XBindingPowerToughnessMana, ManaValueTestReadsTheBoundValue)
{
    const QMap<QString, QString> svars{{QStringLiteral("X"), QStringLiteral("Count$xPaid")}};
    ValidSelector selector = ValidSelector::parseWithSVars(QStringLiteral("Card.cmcLEX"), &svars);
    ASSERT_TRUE(selector.isSupported()) << selector.unsupported.join(QLatin1Char(',')).toStdString();
    EXPECT_EQ(selector.matches(permanent(2)), Match::Unknown);
    selector.bindX(2);
    EXPECT_EQ(selector.matches(permanent(2)), Match::Yes);
    EXPECT_EQ(selector.matches(permanent(3)), Match::No);
}

// A variable the map does not define, or one the count parser cannot read, is a reason, not an unbound test.
TEST(T8_453XBindingPowerToughnessMana, MissingOrUnreadableVariableStaysManual)
{
    EXPECT_FALSE(ValidSelector::parseWithSVars(QStringLiteral("Creature.powerGTX"), nullptr).isSupported());
    const QMap<QString, QString> unreadable{{QStringLiteral("X"), QStringLiteral("Count$NoSuchThing")}};
    const ValidSelector selector = ValidSelector::parseWithSVars(QStringLiteral("Creature.powerGTX"), &unreadable);
    EXPECT_FALSE(selector.isSupported());
    EXPECT_TRUE(selector.unsupported.contains(QStringLiteral("powerGTX")))
        << selector.unsupported.join(QLatin1Char(',')).toStdString();
}
