/** @file mana_activation_gates_test.cpp
 *  @brief MANA-ACTIVATION-GATES: mana lines with limits the mana path does not read stay manual.
 *  @ingroup Tests
 */
#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/mana_ability.h>

using namespace rules;

namespace
{
QStringList reasonsOf(const QString &extra, const QString &cost = QStringLiteral("T"))
{
    const QString text = QStringLiteral("Name:Test Rock\nManaCost:2\nTypes:Artifact\nA:AB$ Mana | Cost$ ") + cost +
                         QStringLiteral(" | Produced$ C") + extra + QStringLiteral(" | SpellDescription$ Add {C}.\n");
    const CardFace face = CardScript::parse(text).faces[0];
    const QList<ManaAbility> abilities = manaAbilities(face);
    return abilities.isEmpty() ? QStringList{QStringLiteral("no-ability")} : abilities[0].unsupported;
}
} // namespace

TEST(ManaActivationGates, PlainLineIsSupported)
{
    EXPECT_TRUE(reasonsOf(QString()).isEmpty());
}

TEST(ManaActivationGates, ActivatorIsRefused)
{
    EXPECT_EQ(reasonsOf(QStringLiteral(" | Activator$ Player")), QStringList{QStringLiteral("param:Activator")});
}

TEST(ManaActivationGates, ActivationPhasesIsRefused)
{
    EXPECT_EQ(reasonsOf(QStringLiteral(" | ActivationPhases$ Upkeep->Main2")),
              QStringList{QStringLiteral("param:ActivationPhases")});
}

TEST(ManaActivationGates, SorcerySpeedIsRefused)
{
    EXPECT_EQ(reasonsOf(QStringLiteral(" | SorcerySpeed$ True")), QStringList{QStringLiteral("param:SorcerySpeed")});
}

TEST(ManaActivationGates, PlayerTurnIsRefused)
{
    EXPECT_EQ(reasonsOf(QStringLiteral(" | PlayerTurn$ True")), QStringList{QStringLiteral("param:PlayerTurn")});
}

TEST(ManaActivationGates, PlayerTurnWithLimitIsRefusedOnce)
{
    EXPECT_EQ(reasonsOf(QStringLiteral(" | PlayerTurn$ True | ActivationLimit$ 1")),
              QStringList{QStringLiteral("param:PlayerTurn")});
}

TEST(ManaActivationGates, ActivationLimitAloneIsSupported)
{
    EXPECT_TRUE(reasonsOf(QStringLiteral(" | ActivationLimit$ 1")).isEmpty());
}

TEST(ManaActivationGates, LimitWithRestrictValidStaysRefusedOnce)
{
    EXPECT_EQ(reasonsOf(QStringLiteral(" | ActivationLimit$ 1 | RestrictValid$ Spell")),
              QStringList{QStringLiteral("param:RestrictValid")});
}

TEST(ManaActivationGates, InstantSpeedStaysSupported)
{
    EXPECT_TRUE(reasonsOf(QStringLiteral(" | InstantSpeed$ True")).isEmpty());
}
