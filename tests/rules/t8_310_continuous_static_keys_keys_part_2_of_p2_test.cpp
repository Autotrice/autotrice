// Continuous static keys (part 2 of 3, part 2 of 4): the granted-ability keys of a Continuous
// static -- AddAbility with its Mana, ManaReflected, ControlPlayer and plain forms.
//
// Card scripts are the real Forge ones (Phyrexian Adapter, Hankyu, Under-Construction Skyscraper,
// Way of the Pyromancer, Bigger on the Inside, Tazri, The Dominion Bracelet, Dakkon Blackblade
// Avatar, Sinking Feeling) or made-up cards with the same shape. The support check is the one the
// coverage dump uses: no veto reason means the server runs every layer the line changes.

#include <gtest/gtest.h>
#include <libcockatrice/rules/ability_grant.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/mana_ability.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QString cardText(const QString &line, const QString &extra = QString())
{
    return QStringLiteral("Name:Test\nManaCost:2\nTypes:Enchantment\nS:") + line + QLatin1Char('\n') + extra;
}

QStringList vetoOf(const QString &text)
{
    return checkSupport(CardScript::parse(text).faces[0]).vetoReasons;
}

QStringList vetoOfLine(const QString &line, const QString &extra = QString())
{
    return vetoOf(cardText(line, extra));
}

/// One Continuous grant line plus the SVar `G` holding the granted ability.
QString granted(const QString &grantedLine, const QString &extra = QString())
{
    return QStringLiteral("Mode$ Continuous | Affected$ Creature.YouCtrl | AddAbility$ G") + QLatin1Char('\n') +
           QStringLiteral("SVar:G:") + grantedLine + QLatin1Char('\n') + extra;
}

CardFace grantorFace()
{
    return CardScript::parse(QStringLiteral("Name:Test\nTypes:Artifact\nSVar:Rider:DB$ Scry | ScryNum$ 1\n")).faces[0];
}
} // namespace

// --- A granted line's own shape is judged before the grant is run -------------------------------

TEST(T8_310ContinuousStaticKeysPart2, AGrantedMillManaLineStaysManual)
{
    // Mill is charged from the printed line's index, which a granted line does not have.
    const ScriptAbility granted = ScriptAbility::parse(QStringLiteral("AB$ Mana | Cost$ Mill<2> | Produced$ C"));
    const CardFace grantor = grantorFace();
    const ManaAbility mana = parseGrantedMana(grantor, granted, QStringLiteral("G:0:0:Mill"));
    EXPECT_TRUE(mana.unsupported.contains(QStringLiteral("grant:Mana.cost")))
        << mana.unsupported.join(',').toStdString();
}

TEST(T8_310ContinuousStaticKeysPart2, AGrantedManaRiderIsReadFromTheGrantor)
{
    // Under-Construction Skyscraper: a rider's SVar lives on the grantor's face, so the rider names it.
    const ScriptAbility granted =
        ScriptAbility::parse(QStringLiteral("AB$ Mana | Cost$ T | Produced$ Combo W B G C | SubAbility$ Rider"));
    const ManaAbility mana = parseGrantedMana(grantorFace(), granted, QStringLiteral("G:0:0:Rider"));
    EXPECT_FALSE(mana.unsupported.contains(QStringLiteral("grant:Mana.rider")))
        << mana.unsupported.join(',').toStdString();
    EXPECT_EQ(mana.riderFace, QStringLiteral("Test"));
    EXPECT_TRUE(mana.riderAsks);
}

TEST(T8_310ContinuousStaticKeysPart2, AGrantedManaLineWithATargetRunsOnTheStack)
{
    // A granted mana line is one tap with no targeting step to answer it; one that targets goes to the stack path
    // (Bigger on the Inside).
    const ScriptAbility targeted =
        ScriptAbility::parse(QStringLiteral("AB$ Mana | Cost$ T | Defined$ Targeted | Produced$ Any"));
    const ManaAbility mana = parseGrantedMana(grantorFace(), targeted, QStringLiteral("G:0:0:Targeted"));
    EXPECT_TRUE(mana.unsupported.contains(QStringLiteral("grant:Mana.target")))
        << mana.unsupported.join(',').toStdString();
    // A `ValidTgts$` line is refused by the mana path itself, before the grant is even built.
    const ScriptAbility withTarget = ScriptAbility::parse(
        QStringLiteral("AB$ Mana | Cost$ T | Defined$ Targeted | ValidTgts$ Player | Produced$ Any | Amount$ 2"));
    EXPECT_TRUE(parseGrantedMana(grantorFace(), withTarget, QStringLiteral("G:0:0:Target"))
                    .unsupported.contains(QStringLiteral("grant:Mana.cost")));
    const QStringList veto = vetoOf(cardText(
        QStringLiteral("Mode$ Continuous | AffectedDefined$ Enchanted | Affected$ Permanent | AddAbility$ ABMana"),
        QStringLiteral("SVar:ABMana:AB$ Mana | Cost$ T | Defined$ Targeted | ValidTgts$ Player | Produced$ Any | "
                       "Amount$ 2\n")));
    // It is no mana ability (CR 605.1a): the stack path runs it, giving the mana to the target player.
    EXPECT_TRUE(veto.isEmpty()) << veto.join(',').toStdString();
}

// --- AddAbility: a granted activated ability the activation path runs ---------------------------

TEST(T8_310ContinuousStaticKeysPart2, GrantedActivatedAbilityWithSacrificeCostRuns)
{
    const QStringList veto =
        vetoOfLine(granted(QStringLiteral("AB$ GainLife | Cost$ 2 T Sac<1/CARDNAME/this artifact> | "
                                          "LifeAmount$ 3")));
    EXPECT_TRUE(veto.isEmpty()) << veto.join(',').toStdString();
}

TEST(T8_310ContinuousStaticKeysPart2, GrantedActivatedAbilityWithTwoPicksStaysManual)
{
    // Two prompted picks on one cost (discard a card and sacrifice the artifact) are not accepted yet.
    const QStringList veto = vetoOfLine(granted(QStringLiteral("AB$ Draw | Cost$ 1 T Discard<1/Card> "
                                                               "Sac<1/CARDNAME/this artifact> | NumCards$ 1")));
    EXPECT_TRUE(veto.contains(QStringLiteral("static-param:Continuous.AddAbility.Draw")))
        << veto.join(',').toStdString();
}

TEST(T8_310ContinuousStaticKeysPart2, GrantedUntapAbilityWithCounterCostStaysManual)
{
    // Sinking Feeling's carried shape: "{1}, Put a -1/-1 counter on this creature: Untap this creature."
    // #3026: the activation path doesn't move the counters of a granted ability's cost.
    const QStringList veto = vetoOfLine(granted(QStringLiteral("AB$ Untap | Cost$ 1 AddCounter<1/M1M1>")));
    EXPECT_TRUE(veto.contains(QStringLiteral("static-param:Continuous.AddAbility.Untap")))
        << veto.join(',').toStdString();
}

TEST(T8_310ContinuousStaticKeysPart2, GrantedCounterCostIsNotPayable)
{
    EXPECT_FALSE(grantedCostPayable(QStringLiteral("1 T AddCounter<1/M1M1>")));
    // Taking a fixed number of its own counters is paid on the receiver.
    EXPECT_TRUE(grantedCostPayable(QStringLiteral("T SubCounter<2/AIM>")));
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
    const QStringList veto = vetoOfLine(line, extra);
    EXPECT_TRUE(veto.isEmpty()) << veto.join(',').toStdString();
}

// --- AddAbility.Mana: a granted mana ability ----------------------------------------------------

TEST(T8_310ContinuousStaticKeysPart2, GrantedManaWithRestrictionRuns)
{
    // Phyrexian Adapter's Powerstone: "{T}: Add {C}. This mana can't be spent to cast a nonartifact spell."
    const QStringList veto = vetoOfLine(
        granted(QStringLiteral("AB$ Mana | Cost$ T | Produced$ C | RestrictValid$ CantCastNonArtifactSpells")));
    EXPECT_TRUE(veto.isEmpty()) << veto.join(',').toStdString();
}

TEST(T8_310ContinuousStaticKeysPart2, GrantedManaOfAnyColourIsRead)
{
    // `Produced$ Any`: the colour is the choice the server offers when the mana is made, not the
    // grantor's chosen colour, so the grant is read.
    const QStringList veto = vetoOfLine(granted(QStringLiteral("AB$ Mana | Cost$ T | Produced$ Any")));
    EXPECT_TRUE(veto.isEmpty()) << veto.join(',').toStdString();
}

TEST(T8_310ContinuousStaticKeysPart2, GrantedManaWithAScryRiderRuns)
{
    // Under-Construction Skyscraper: the rider's SVar lives on the grantor, and the mana path resolves it there.
    const QStringList veto = vetoOfLine(granted(QStringLiteral("AB$ Mana | Cost$ T | Produced$ Combo W B G C | "
                                                               "SubAbility$ DBScry"),
                                                QStringLiteral("SVar:DBScry:DB$ Scry | ScryNum$ 1\n")));
    EXPECT_FALSE(veto.contains(QStringLiteral("static-param:Continuous.AddAbility.Mana")))
        << veto.join(',').toStdString();
}

TEST(T8_310ContinuousStaticKeysPart2, GrantedLoyaltyManaRunsAsALoyaltyAbility)
{
    // Way of the Pyromancer: "[+1]: Add {R}." on a granted line is no mana ability (CR 605.1a).
    const QStringList veto = vetoOfLine(
        granted(QStringLiteral("AB$ Mana | Cost$ AddCounter<1/LOYALTY> | Planeswalker$ True | Produced$ R")));
    EXPECT_TRUE(veto.isEmpty())
        << veto.join(',').toStdString();
}

// --- AddAbility.ManaReflected: a granted reflected mana ability ---------------------------------

TEST(T8_310ContinuousStaticKeysPart2, GrantedManaReflectedWithAGateStaysManual)
{
    // Tazri: "{T}: Add one mana of any of this creature's colours ... Activate only if this creature
    // has another activated ability." The gate is about the receiver, which the grant path cannot measure.
    const QStringList veto = vetoOfLine(granted(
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
        vetoOfLine(granted(QStringLiteral("AB$ ControlPlayer | Cost$ 15 Exile<1/OriginalHost/The Bracelet> | "
                                          "ValidTgts$ Opponent | SorcerySpeed$ True")));
    EXPECT_TRUE(veto.contains(QStringLiteral("static-param:Continuous.AddAbility.ControlPlayer")))
        << veto.join(',').toStdString();
}
