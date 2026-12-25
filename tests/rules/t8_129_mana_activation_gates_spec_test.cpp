// t8_129_mana_activation_gates_spec_test.cpp: activation limits on mana abilities. `SorcerySpeed$ True`,
// `ActivationPhases$` and `PlayerTurn$` (beside an `ActivationLimit$`) are read into the ManaAbility and the server
// enforces them at the tap; `ActivationZone$` and `Activator$` stay manual until the server offers a mana ability from
// outside the battlefield. One test per reason this slice is measured on. Scripts are made-up cards in Forge's syntax.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/mana_ability.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{

/// The face's mana ability for @p abilityIndex, plus the reasons the mana path raises for it.
struct Read
{
    ManaAbility ability;
    QStringList reasons;
    bool found = false;
};

Read read(const char *abilityLine, const char *extra = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1 G\nTypes:Creature Test\nPT:1/1\nA:AB$ ") +
                         QString::fromLatin1(abilityLine) + QLatin1Char('\n') + QString::fromLatin1(extra);
    const CardScript script = CardScript::parse(text);
    Read r;
    const QList<ManaAbility> abilities = manaAbilities(script.faces[0]);
    for (const ManaAbility &mana : abilities) {
        if (mana.source == QLatin1String("A:0")) {
            r.ability = mana;
            r.found = true;
        }
    }
    r.reasons = manaAbilityReasons(script.faces[0], 0);
    return r;
}

} // namespace

// Grinning Ignus' form: `SorcerySpeed$ True` is read as the casting timing, not a refusal.
TEST(T8_129ManaActivationGates, SorcerySpeedTrueIsRead)
{
    const Read r = read("Mana | Cost$ 1 | Produced$ Any | SorcerySpeed$ True");
    ASSERT_TRUE(r.found);
    EXPECT_TRUE(r.reasons.isEmpty()) << r.reasons.join(",").toStdString();
    EXPECT_TRUE(r.ability.sorcerySpeed);
}

// `SorcerySpeed$ False` widens nothing: read as absent.
TEST(T8_129ManaActivationGates, SorcerySpeedFalseIsReadAsAbsent)
{
    const Read r = read("Mana | Cost$ 1 | Produced$ Any | SorcerySpeed$ False");
    ASSERT_TRUE(r.found);
    EXPECT_TRUE(r.reasons.isEmpty()) << r.reasons.join(",").toStdString();
    EXPECT_FALSE(r.ability.sorcerySpeed);
}

// Any other value is not a speed the server knows.
TEST(T8_129ManaActivationGates, SorcerySpeedOtherValueStaysManual)
{
    const Read r = read("Mana | Cost$ 1 | Produced$ Any | SorcerySpeed$ Sometimes");
    ASSERT_TRUE(r.found);
    EXPECT_TRUE(r.reasons.contains(QStringLiteral("param:Mana.SorcerySpeed"))) << r.reasons.join(",").toStdString();
}

// Mana Cache's form: `ActivationPhases$ Upkeep->Main2` spans the named phases inclusive.
TEST(T8_129ManaActivationGates, ActivationPhasesRangeIsRead)
{
    const Read r = read("Mana | Cost$ 1 | Produced$ Any | ActivationPhases$ Upkeep->Main2");
    ASSERT_TRUE(r.found);
    EXPECT_TRUE(r.reasons.isEmpty()) << r.reasons.join(",").toStdString();
    EXPECT_EQ(r.ability.activationPhases, (QSet<int>{1, 2, 3, 4, 5, 6, 7, 8, 9}));
}

// A single phase and a comma list are read too.
TEST(T8_129ManaActivationGates, ActivationPhasesListIsRead)
{
    const Read r = read("Mana | Cost$ 1 | Produced$ Any | ActivationPhases$ Upkeep,Main2");
    ASSERT_TRUE(r.found);
    EXPECT_TRUE(r.reasons.isEmpty()) << r.reasons.join(",").toStdString();
    EXPECT_EQ(r.ability.activationPhases, (QSet<int>{1, 9}));
}

// A phase name the server has no number for, or a range that runs backwards, stays manual.
TEST(T8_129ManaActivationGates, UnreadableActivationPhasesStayManual)
{
    const Read bad = read("Mana | Cost$ 1 | Produced$ Any | ActivationPhases$ Sometime");
    EXPECT_TRUE(bad.reasons.contains(QStringLiteral("param:Mana.ActivationPhases")))
        << bad.reasons.join(",").toStdString();
    const Read backwards = read("Mana | Cost$ 1 | Produced$ Any | ActivationPhases$ Main2->Upkeep");
    EXPECT_TRUE(backwards.reasons.contains(QStringLiteral("param:Mana.ActivationPhases")))
        << backwards.reasons.join(",").toStdString();
}

// Vivi Ornitier's form: `PlayerTurn$ True` beside an `ActivationLimit$` is no longer a refusal; the turn
// gate is read into mana.condition and the limit is counted.
TEST(T8_129ManaActivationGates, PlayerTurnWithLimitIsRead)
{
    const Read r = read("Mana | Cost$ 1 | Produced$ Any | ActivationLimit$ 1 | PlayerTurn$ True");
    ASSERT_TRUE(r.found);
    EXPECT_TRUE(r.reasons.isEmpty()) << r.reasons.join(",").toStdString();
    EXPECT_EQ(r.ability.activationLimit, 1);
    EXPECT_TRUE(r.ability.condition.conditional);
    EXPECT_EQ(r.ability.condition.named, QStringLiteral("PlayerTurn"));
}

// `PlayerTurn$ False` is not a form the condition reader knows: still manual.
TEST(T8_129ManaActivationGates, PlayerTurnFalseStaysManual)
{
    const Read r = read("Mana | Cost$ 1 | Produced$ Any | PlayerTurn$ False");
    EXPECT_TRUE(r.reasons.contains(QStringLiteral("param:Mana.PlayerTurn"))) << r.reasons.join(",").toStdString();
}

// A hand or graveyard zone stays manual unless the cost exiles the card from that zone (ExileFromHand or
// ExileFromGrave, as the Spirit Guides and Jack-o'-Lantern write it).
TEST(T8_129ManaActivationGates, ActivationZoneStaysManual)
{
    for (const char *zone : {"Hand", "Graveyard"}) {
        const Read r =
            read(QString("Mana | Cost$ Exile<1/CARDNAME> | Produced$ G | ActivationZone$ " + QString::fromLatin1(zone))
                     .toLatin1()
                     .constData());
        EXPECT_TRUE(r.reasons.contains(QStringLiteral("param:Mana.ActivationZone")))
            << zone << ": " << r.reasons.join(",").toStdString();
    }
}

// `Activator$` still names nobody the mana path may tap for: manual.
TEST(T8_129ManaActivationGates, ActivatorStaysManual)
{
    const Read r = read("Mana | Cost$ 1 | Produced$ Any | Activator$ Player");
    EXPECT_TRUE(r.reasons.contains(QStringLiteral("param:Mana.Activator"))) << r.reasons.join(",").toStdString();
}

// checkSupport (the client's judgement of the face) agrees with the mana path: a sorcery-speed line with a
// phase list and a limited turn gate is offered, the zone one is not.
TEST(T8_129ManaActivationGates, CheckSupportAgreesWithTheManaPath)
{
    const QString base = QStringLiteral("Name:Test\nManaCost:1 G\nTypes:Creature Test\nPT:1/1\n");
    const CardScript offered = CardScript::parse(
        base + "A:AB$ Mana | Cost$ 1 | Produced$ Any | SorcerySpeed$ True | ActivationPhases$ Upkeep->Main2 | "
               "ActivationLimit$ 1 | PlayerTurn$ True\n");
    EXPECT_TRUE(checkSupport(offered.faces[0]).abilities[0].supported);
    const CardScript manual =
        CardScript::parse(base + "A:AB$ Mana | Cost$ Exile<1/CARDNAME> | Produced$ G | ActivationZone$ Hand\n");
    EXPECT_FALSE(checkSupport(manual.faces[0]).abilities[0].supported);
}
