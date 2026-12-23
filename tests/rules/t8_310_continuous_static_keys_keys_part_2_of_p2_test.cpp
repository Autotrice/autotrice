// Continuous static keys (part 2 of 4): the granted-ability keys AddAbility (a granted
// activated ability, a granted mana ability, ManaReflected and ControlPlayer) are read when the
// server can run the granted line.
//
// Fixtures are made-up cards shaped like the Forge scripts this slice measures (Phyrexian
// Adapter, Hankyu, Under-Construction Skyscraper, Way of the Pyromancer, Tazri, The Dominion
// Bracelet). The support check is the one the coverage dump uses: no veto reason means the
// server runs every layer the line changes.

#include <gtest/gtest.h>
#include <libcockatrice/rules/ability_grant.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/mana_ability.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList vetoOf(const QString &line, const QString &extra = QString())
{
    const QString text =
        QStringLiteral("Name:Test\nManaCost:2\nTypes:Enchantment\nS:") + line + QLatin1Char('\n') + extra;
    return checkSupport(CardScript::parse(text).faces[0]).vetoReasons;
}

/// One Continuous grant line plus the SVar `G` holding the granted ability.
QString granted(const QString &grantedLine, const QString &extra = QString())
{
    return QStringLiteral("Mode$ Continuous | Affected$ Creature.YouCtrl | AddAbility$ G") + QLatin1Char('\n') +
           QStringLiteral("SVar:G:") + grantedLine + QLatin1Char('\n') + extra;
}

AbilityGrant grantOf(const QString &grantedLine, const QString &extra = QString())
{
    const QString text = QStringLiteral("Name:Test\nManaCost:2\nTypes:Enchantment\nS:") + granted(grantedLine, extra);
    const CardFace face = CardScript::parse(text).faces[0];
    return AbilityGrant::parse(face.statics.first(), face);
}
} // namespace

// --- AddAbility: a granted activated ability the activation path runs ---------------------------

TEST(T8_310ContinuousStaticKeysPart2, GrantedActivatedAbilityWithSacrificeCostRuns)
{
    const QStringList veto = vetoOf(granted(QStringLiteral("AB$ GainLife | Cost$ 2 T Sac<1/CARDNAME/this artifact> | "
                                                           "LifeAmount$ 3")));
    EXPECT_TRUE(veto.isEmpty()) << veto.join(',').toStdString();
}

TEST(T8_310ContinuousStaticKeysPart2, GrantedActivatedAbilityWithTwoPicksStaysManual)
{
    // Two prompted picks on one cost (discard a card and sacrifice the artifact) are not accepted yet.
    const QStringList veto = vetoOf(granted(QStringLiteral("AB$ Draw | Cost$ 1 T Discard<1/Card> Sac<1/CARDNAME/this "
                                                           "artifact> | NumCards$ 1")));
    EXPECT_TRUE(veto.contains(QStringLiteral("static-param:Continuous.AddAbility.Draw")))
        << veto.join(',').toStdString();
}

TEST(T8_310ContinuousStaticKeysPart2, GrantedUntapAbilityWithCounterCostRuns)
{
    // Sinking Feeling's carried shape: "{1}, Put a -1/-1 counter on this creature: Untap this creature."
    const QStringList veto = vetoOf(granted(QStringLiteral("AB$ Untap | Cost$ 1 AddCounter<1/M1M1>")));
    EXPECT_TRUE(veto.isEmpty()) << veto.join(',').toStdString();
}

TEST(T8_310ContinuousStaticKeysPart2, GrantedCounterCostIsPayableOnlyWhenFixedAndOnTheReceiver)
{
    EXPECT_TRUE(grantedCostPayable(QStringLiteral("1 T AddCounter<1/M1M1>")));
    EXPECT_TRUE(grantedCostPayable(QStringLiteral("T SubCounter<2/AIM>")));
    // X / All amounts and a counter taken from another host stay manual.
    EXPECT_FALSE(grantedCostPayable(QStringLiteral("T SubCounter<X/AIM>")));
    EXPECT_FALSE(grantedCostPayable(QStringLiteral("T SubCounter<All/AIM/OriginalHost/Hankyu>")));
}

TEST(T8_310ContinuousStaticKeysPart2, AGrantRunsWhenEveryGrantedAbilityRuns)
{
    // Phyrexian Adapter's shape, with only abilities the server runs: types beside several grants.
    const QString line =
        QStringLiteral("Mode$ Continuous | Affected$ Token.YouCtrl | AddType$ Food & Clue | AddAbility$ G1 & G2 | "
                       "AddSVar$ X");
    const QString extra =
        QStringLiteral("SVar:G1:AB$ GainLife | Cost$ 2 T Sac<1/CARDNAME/this artifact> | LifeAmount$ 3\n"
                       "SVar:G2:AB$ Mana | Cost$ T | Produced$ Any\n"
                       "SVar:X:Count$CardPower\n");
    const QStringList veto = vetoOf(line, extra);
    EXPECT_TRUE(veto.isEmpty()) << veto.join(',').toStdString();
}

// --- AddAbility.Mana: a granted mana ability ----------------------------------------------------

TEST(T8_310ContinuousStaticKeysPart2, GrantedManaWithRestrictionRuns)
{
    // Phyrexian Adapter's Powerstone: "{T}: Add {C}. This mana can't be spent to cast a nonartifact spell."
    const QStringList veto =
        vetoOf(granted(QStringLiteral("AB$ Mana | Cost$ T | Produced$ C | RestrictValid$ CantCastNonArtifactSpells")));
    EXPECT_TRUE(veto.isEmpty()) << veto.join(',').toStdString();
}

TEST(T8_310ContinuousStaticKeysPart2, GrantedManaOfAnyColourIsRead)
{
    // `Produced$ Any`: the colour is the choice the server offers when the mana is made, not the
    // grantor's chosen colour, so the grant is read.
    const QStringList veto = vetoOf(granted(QStringLiteral("AB$ Mana | Cost$ T | Produced$ Any")));
    EXPECT_TRUE(veto.isEmpty()) << veto.join(',').toStdString();
}

TEST(T8_310ContinuousStaticKeysPart2, GrantedManaWithRiderStaysManual)
{
    // Under-Construction Skyscraper: the rider's SVar lives on the grantor, so the mana path cannot resolve it.
    const QStringList veto =
        vetoOf(granted(QStringLiteral("AB$ Mana | Cost$ T | Produced$ Combo W B G C | SubAbility$ DBScry"),
                       QStringLiteral("SVar:DBScry:DB$ Scry | ScryNum$ 1\n")));
    EXPECT_TRUE(veto.contains(QStringLiteral("static-param:Continuous.AddAbility.Mana")))
        << veto.join(',').toStdString();
}

TEST(T8_310ContinuousStaticKeysPart2, GrantedLoyaltyManaStaysManual)
{
    // Way of the Pyromancer: "[+1]: Add {R}." on a granted line; the server reads loyalty costs from a printed cost.
    const QStringList veto = vetoOf(granted(QStringLiteral("AB$ Mana | Cost$ AddCounter<1/LOYALTY> | Planeswalker$ "
                                                           "True | Produced$ R")));
    EXPECT_TRUE(veto.contains(QStringLiteral("static-param:Continuous.AddAbility.Mana")))
        << veto.join(',').toStdString();
}

// --- AddAbility.ManaReflected: a granted reflected mana ability ---------------------------------

TEST(T8_310ContinuousStaticKeysPart2, GrantedManaReflectedWithAGateStaysManual)
{
    // Tazri: "{T}: Add one mana of any of this creature's colours ... Activate only if this creature
    // has another activated ability." The gate is about the receiver, which the grant path cannot measure.
    const QStringList veto = vetoOf(granted(
        QStringLiteral("AB$ ManaReflected | Cost$ T | Valid$ Defined.Self | ColorOrType$ Color | ReflectProperty$ Is "
                       "| RestrictValid$ Activated.Creature+inZoneBattlefield | IsPresent$ Card.Self+hasAbility "
                       "Activated.otherAbility")));
    EXPECT_TRUE(veto.contains(QStringLiteral("static-param:Continuous.AddAbility.ManaReflected")))
        << veto.join(',').toStdString();
}

// --- AddAbility.ControlPlayer: a granted player-control ability ---------------------------------

TEST(T8_310ContinuousStaticKeysPart2, GrantedControlPlayerStaysManual)
{
    // The Dominion Bracelet: no server effect handler controls another player's next turn.
    const QStringList veto =
        vetoOf(granted(QStringLiteral("AB$ ControlPlayer | Cost$ 15 Exile<1/OriginalHost/The Bracelet> | ValidTgts$ "
                                      "Opponent | SorcerySpeed$ True")));
    EXPECT_TRUE(veto.contains(QStringLiteral("static-param:Continuous.AddAbility.ControlPlayer")))
        << veto.join(',').toStdString();
}
