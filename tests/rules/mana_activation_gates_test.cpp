/** @file mana_activation_gates_test.cpp
 *  @brief MANA-ACTIVATION-GATES: mana lines keep the limits the mana path enforces; the rest stay manual.
 *  @ingroup Tests
 */
#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/mana_ability.h>

using namespace rules;

namespace
{
ManaAbility abilityOf(const QString &extra)
{
    const QString text =
        QStringLiteral("Name:Test Rock\nManaCost:2\nTypes:Artifact\nA:AB$ Mana | Cost$ T | Produced$ C") + extra +
        QStringLiteral(" | SpellDescription$ Add {C}.\n");
    const CardFace face = CardScript::parse(text).faces[0];
    const QList<ManaAbility> abilities = manaAbilities(face);
    if (abilities.isEmpty()) {
        ManaAbility none;
        none.unsupported = QStringList{QStringLiteral("no-ability")};
        return none;
    }
    return abilities[0];
}

QStringList reasonsOf(const QString &extra)
{
    return abilityOf(extra).unsupported;
}
} // namespace

TEST(ManaActivationGates, PlainLineIsSupported)
{
    EXPECT_TRUE(reasonsOf(QString()).isEmpty());
}

TEST(ManaActivationGates, ActivatorIsRefused)
{
    EXPECT_EQ(reasonsOf(QStringLiteral(" | Activator$ Player")), QStringList{QStringLiteral("param:Mana.Activator")});
}

TEST(ManaActivationGates, ActivationPhasesIsRead)
{
    const ManaAbility ability = abilityOf(QStringLiteral(" | ActivationPhases$ Upkeep->Main2"));
    EXPECT_TRUE(ability.unsupported.isEmpty()) << ability.unsupported.join(',').toStdString();
    EXPECT_EQ(ability.activationPhases, (QSet<int>{1, 2, 3, 4, 5, 6, 7, 8, 9}));
    // A phase the server doesn't know can't be enforced.
    EXPECT_EQ(reasonsOf(QStringLiteral(" | ActivationPhases$ Sometime")),
              QStringList{QStringLiteral("param:Mana.ActivationPhases")});
}

TEST(ManaActivationGates, SorcerySpeedIsRead)
{
    const ManaAbility ability = abilityOf(QStringLiteral(" | SorcerySpeed$ True"));
    EXPECT_TRUE(ability.unsupported.isEmpty()) << ability.unsupported.join(',').toStdString();
    EXPECT_TRUE(ability.sorcerySpeed);
    EXPECT_EQ(reasonsOf(QStringLiteral(" | SorcerySpeed$ Maybe")),
              QStringList{QStringLiteral("param:Mana.SorcerySpeed")});
}

TEST(ManaActivationGates, PlayerTurnIsReadAsACondition)
{
    EXPECT_TRUE(reasonsOf(QStringLiteral(" | PlayerTurn$ True")).isEmpty());
}

TEST(ManaActivationGates, PlayerTurnWithLimitKeepsBoth)
{
    const ManaAbility ability = abilityOf(QStringLiteral(" | PlayerTurn$ True | ActivationLimit$ 1"));
    EXPECT_TRUE(ability.unsupported.isEmpty()) << ability.unsupported.join(',').toStdString();
    EXPECT_EQ(ability.activationLimit, 1);
    EXPECT_EQ(ability.condition.named, QStringLiteral("PlayerTurn"));
}

TEST(ManaActivationGates, ActivationLimitAloneIsSupported)
{
    EXPECT_TRUE(reasonsOf(QStringLiteral(" | ActivationLimit$ 1")).isEmpty());
}

TEST(ManaActivationGates, LimitWithRestrictValidIsSupported)
{
    EXPECT_TRUE(reasonsOf(QStringLiteral(" | ActivationLimit$ 1 | RestrictValid$ Spell")).isEmpty());
}

TEST(ManaActivationGates, InstantSpeedStaysSupported)
{
    EXPECT_TRUE(reasonsOf(QStringLiteral(" | InstantSpeed$ True")).isEmpty());
}
