/** @file train_t8_609_conditions_and_amounts_after_an_earlier_step_rest_test.cpp
 *  @brief t8-609 rest: Branch conditions (BranchConditionSVar) that read what happened earlier. Made-up scripts only.
 *  @ingroup Tests
 */

#include <QString>
#include <QStringList>
#include <gtest/gtest.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

namespace
{
QString reasonsOf(const QString &abilities, const QString &extra = QString())
{
    const QString text =
        QStringLiteral("Name:Test\nManaCost:R\nTypes:Sorcery\n") + abilities + QLatin1Char('\n') + extra;
    const rules::FaceSupport s = rules::checkSupport(rules::CardScript::parse(text).faces[0]);
    QStringList out;
    for (const auto &a : s.abilities) {
        out += a.reasons;
    }
    return out.join(QLatin1Char(','));
}
} // namespace

// "If a permanent you controlled explored this turn": the turn history now counts explores per player.
TEST(T8609Rest, BranchOnYourPermanentsExploringThisTurnIsSupported)
{
    EXPECT_EQ(
        reasonsOf(QStringLiteral(
            "A:SP$ Branch | BranchConditionSVar$ PlayerCountPropertyYou$ExploredThisTurn | TrueSubAbility$ DBA | "
            "FalseSubAbility$ DBB\nSVar:DBA:DB$ GainLife | LifeAmount$ 3\nSVar:DBB:DB$ GainLife | LifeAmount$ 1\n")),
        QString());
}

TEST(T8609Rest, BranchOnExploreCompareStillWorksWithAnSVarName)
{
    EXPECT_EQ(reasonsOf(QStringLiteral("A:SP$ Branch | BranchConditionSVar$ X | BranchConditionSVarCompare$ GE2 | "
                                       "TrueSubAbility$ DBA\nSVar:DBA:DB$ GainLife | LifeAmount$ 3\n"),
                        QStringLiteral("SVar:X:PlayerCountPropertyYou$ExploredThisTurn\n")),
              QString());
}

// What other players explored is not tracked: only the "You" form is read.
TEST(T8609Rest, ExploreCountOfOtherPlayersStaysManual)
{
    EXPECT_NE(reasonsOf(QStringLiteral(
                  "A:SP$ Branch | BranchConditionSVar$ PlayerCountOpponents$ExploredThisTurn | TrueSubAbility$ DBA\n"
                  "SVar:DBA:DB$ GainLife | LifeAmount$ 3\n")),
              QString());
}

// Noncombat damage dealt to a card is read from the turn's damage events since #3471 (the t8_679 v2 rest test resolves
// it). A property nothing records stays refused.
TEST(T8609Rest, WasDealtNoncombatDamageBranchIsSupportedAndAnUnknownPropertyIsNot)
{
    const auto branchOn = [](const char *property) {
        return reasonsOf(
            QStringLiteral("A:SP$ Branch | ValidTgts$ Creature | BranchConditionSVar$ X | TrueSubAbility$ D3 | "
                           "FalseSubAbility$ D1\nSVar:D3:DB$ DealDamage | Defined$ Targeted | NumDmg$ 3\n"
                           "SVar:D1:DB$ DealDamage | Defined$ Targeted | NumDmg$ 1\n"
                           "SVar:X:Targeted$Valid Card.%1\n")
                .arg(QString::fromLatin1(property)));
    };
    EXPECT_EQ(branchOn("wasDealtNonCombatDamageThisTurn"), QString());
    EXPECT_NE(branchOn("wasDealtNonCombatDamageLastTurn"), QString());
}
