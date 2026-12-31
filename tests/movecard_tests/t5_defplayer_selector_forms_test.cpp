// t5a-defplayer-selector-forms: the Player.<property> player words and ChosenPlayer / ChoosingPlayer /
// SourceController / CardOwner / NextPlayerToYourRight across Defined$, NewController$ and TokenOwner$.
// Fixtures are made-up cards written in Forge's script syntax.

#include <gtest/gtest.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/player_spec.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

namespace
{
FaceSupport supportOf(const QString &text)
{
    const CardScript script = CardScript::parse(text);
    return script.faces.isEmpty() ? FaceSupport() : checkSupport(script.faces.first());
}

QStringList reasonsOf(const QString &text)
{
    const FaceSupport support = supportOf(text);
    return support.abilities.isEmpty() ? QStringList{QStringLiteral("<no ability>")}
                                       : support.abilities.first().reasons;
}

bool supported(const QString &text)
{
    const FaceSupport support = supportOf(text);
    return support.abilities.size() == 1 && support.abilities.first().supported;
}

QString spell(const QString &ability, const QString &tail = {})
{
    return QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ") + ability + QLatin1Char('\n') + tail;
}

PlayerSpec::Kind kindOf(const char *form)
{
    return PlayerSpec::parse(QString::fromLatin1(form)).kind;
}
} // namespace

TEST(DefplayerSelectorFormsTest, ChosenPlayerSpellingsAreOneKind)
{
    for (const char *form : {"ChosenPlayer", "Player.Chosen", ".Chosen"}) {
        EXPECT_EQ(kindOf(form), PlayerSpec::Kind::ChosenPlayer) << form;
    }
}

TEST(DefplayerSelectorFormsTest, ContextPlayerWords)
{
    EXPECT_EQ(kindOf("SourceController"), PlayerSpec::Kind::SourceController);
    EXPECT_EQ(kindOf("Player.SourceController"), PlayerSpec::Kind::SourceController);
    EXPECT_EQ(kindOf("CardOwner"), PlayerSpec::Kind::CardOwner);
    EXPECT_EQ(kindOf("Player.CardOwner"), PlayerSpec::Kind::CardOwner);
    EXPECT_EQ(kindOf("ActivePlayer"), PlayerSpec::Kind::ActivePlayer);
    EXPECT_EQ(kindOf("Player.ActivePlayer"), PlayerSpec::Kind::ActivePlayer);
    EXPECT_EQ(kindOf("NextPlayerToYourRight"), PlayerSpec::Kind::NextPlayerToYourRight);
    EXPECT_EQ(kindOf("ChoosingPlayer"), PlayerSpec::Kind::ChoosingPlayer);
    // The property spelling of a form the parser already had.
    EXPECT_EQ(kindOf("Player.withMostLife"), PlayerSpec::Kind::HighestLife);
}

TEST(DefplayerSelectorFormsTest, PlayerPropertyKeepsItsBase)
{
    const PlayerSpec you = PlayerSpec::parse(QStringLiteral("You.IsCorrupted"));
    EXPECT_EQ(you.kind, PlayerSpec::Kind::IsCorrupted);
    EXPECT_EQ(you.base, PlayerSpec::Kind::You);

    const PlayerSpec opponent = PlayerSpec::parse(QStringLiteral("Opponent.IsCorrupted"));
    EXPECT_EQ(opponent.kind, PlayerSpec::Kind::IsCorrupted);
    EXPECT_EQ(opponent.base, PlayerSpec::Kind::Opponents);

    const PlayerSpec each = PlayerSpec::parse(QStringLiteral("Player.IsCorrupted"));
    EXPECT_EQ(each.kind, PlayerSpec::Kind::IsCorrupted);
    EXPECT_EQ(each.base, PlayerSpec::Kind::Each);

    const PlayerSpec creatures = PlayerSpec::parse(QStringLiteral("Player.Opponent+controlsCreature.MultiColor"));
    EXPECT_EQ(creatures.kind, PlayerSpec::Kind::ControlsCreature);
    EXPECT_EQ(creatures.base, PlayerSpec::Kind::Opponents);
    EXPECT_TRUE(creatures.selector.unsupported.isEmpty());

    const PlayerSpec permanents = PlayerSpec::parse(QStringLiteral("Player.controlsPermanent.EnchantedBy"));
    EXPECT_EQ(permanents.kind, PlayerSpec::Kind::ControlsPermanent);
    EXPECT_EQ(permanents.base, PlayerSpec::Kind::Each);

    EXPECT_EQ(kindOf("Player.Other"), PlayerSpec::Kind::Opponents);
    EXPECT_EQ(kindOf("Player.EnchantedBy"), PlayerSpec::Kind::EnchantedPlayer);
}

TEST(DefplayerSelectorFormsTest, UnknownPropertiesStayUnsupported)
{
    // #2147 reads withMostType<Type> and a counted controls<Type>_EQ<n>; an _EQX count (an SVar) stays unsupported.
    for (const char *form : {"Player.attackedBySourceThisCombat", "Player.Opponent+wasDealtDamageThisGameBy Self",
                             "Opponent.controlsElf_EQX"}) {
        EXPECT_EQ(kindOf(form), PlayerSpec::Kind::Unsupported) << form;
    }
    EXPECT_EQ(kindOf("Player.withMostTypeCreature"), PlayerSpec::Kind::MostOfType);
    EXPECT_EQ(kindOf("Opponent.controlsElf_EQ0"), PlayerSpec::Kind::ControlsPermanent);
    EXPECT_EQ(kindOf("Player.!MaxSpeed"), PlayerSpec::Kind::NotAtMaxSpeed);
    EXPECT_EQ(kindOf("Opponent.MaxSpeed"), PlayerSpec::Kind::AtMaxSpeed);
}

TEST(DefplayerSelectorFormsTest, ContextWordsAreSupportedAsDefinedPlayers)
{
    EXPECT_TRUE(supported(spell("Draw | NumCards$ 1 | Defined$ SourceController")));
    EXPECT_TRUE(supported(spell("Draw | NumCards$ 1 | Defined$ CardOwner")));
    EXPECT_TRUE(supported(spell("Dig | DigNum$ 1 | Defined$ ActivePlayer")));
    EXPECT_TRUE(supported(spell("Draw | NumCards$ 1 | Defined$ Player.withMostLife")));
    EXPECT_TRUE(supported(spell("Draw | NumCards$ 1 | Defined$ Player.IsCorrupted")));
    EXPECT_TRUE(supported(spell("Draw | NumCards$ 1 | Defined$ Player.controlsCreature.MultiColor")));
}

TEST(DefplayerSelectorFormsTest, UnreadPropertyKeepsTheLineManual)
{
    const QStringList reasons = reasonsOf(spell("Draw | NumCards$ 1 | Defined$ Player.attackedBySourceThisCombat"));
    EXPECT_FALSE(reasons.isEmpty());
    EXPECT_TRUE(reasons.contains(QStringLiteral("defined:Draw.Player.attackedBySourceThisCombat")))
        << reasons.join(", ").toStdString();
}

TEST(DefplayerSelectorFormsTest, ChosenPlayerNeedsAnEarlierChoosePlayer)
{
    // Without a ChoosePlayer in the chain the server has nobody to read: the line stays manual.
    EXPECT_FALSE(supported(spell("Draw | NumCards$ 1 | Defined$ ChosenPlayer")));
    EXPECT_FALSE(supported(spell("Draw | NumCards$ 1 | Defined$ Player.Chosen")));

    const QString chained = spell("ChoosePlayer | Defined$ You | Choices$ Player.Opponent | SubAbility$ DBDraw",
                                  "SVar:DBDraw:DB$ Draw | NumCards$ 1 | Defined$ ChosenPlayer\n");
    EXPECT_TRUE(supported(chained));
}

TEST(DefplayerSelectorFormsTest, NewControllerReadsThePlayerForms)
{
    EXPECT_TRUE(supported(spell("GainControl | Defined$ Self | NewController$ NextPlayerToYourRight")));
    EXPECT_TRUE(supported(spell("GainControl | Defined$ Self | NewController$ Player.withMostLife")));
    EXPECT_TRUE(supported(spell("GainControl | Defined$ Self | NewController$ SourceController")));
    EXPECT_TRUE(supported(spell("GainControl | Defined$ Self | NewController$ ActivePlayer")));
    // A word the parser doesn't read stays manual.
    EXPECT_FALSE(supported(spell("GainControl | Defined$ Self | NewController$ Player.attackedBySourceThisCombat")));
}

TEST(DefplayerSelectorFormsTest, TokenOwnerReadsThePlayerForms)
{
    EXPECT_TRUE(supported(spell("Token | TokenScript$ c_1_1_soldier | TokenOwner$ ActivePlayer")));
    EXPECT_TRUE(supported(spell("Token | TokenScript$ c_1_1_soldier | TokenOwner$ CardOwner")));
    EXPECT_TRUE(supported(spell("Token | TokenScript$ c_1_1_soldier | TokenOwner$ Player.controlsPermanent.Artifact")));
    EXPECT_FALSE(
        supported(spell("Token | TokenScript$ c_1_1_soldier | TokenOwner$ Player.attackedBySourceThisCombat")));
}
