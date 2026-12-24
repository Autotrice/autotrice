/** @file train_t8_659_gain_control_and_attacking_entry_test.cpp
 *  @brief t8-659: a Dig that puts the picked creature onto the battlefield attacking the defending player of the
 *         attack trigger it runs for (`Attacking$ DefendingPlayer & Valid Planeswalker.ControlledBy
 *         DefendingPlayer`). Scripts are made-up cards in Forge syntax.
 *  @ingroup Tests
 */

#include <gtest/gtest.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{
const char *kForm = "DefendingPlayer & Valid Planeswalker.ControlledBy DefendingPlayer";

bool triggerSupported(const QString &trigger, const QString &dig)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Creature Scout\nPT:1/4\n") + trigger +
                         QStringLiteral("\nSVar:Dig:") + dig + QLatin1Char('\n');
    const rules::FaceSupport s = rules::checkSupport(rules::CardScript::parse(text).faces[0]);
    for (const rules::AbilitySupport &a : s.abilities) {
        if (a.source.startsWith("T:")) {
            return a.supported;
        }
    }
    return false;
}

QString digLine(const QString &attacking, const QString &destination = QStringLiteral("Battlefield"))
{
    return QStringLiteral("DB$ Dig | DigNum$ 1 | ChangeNum$ All | ChangeValid$ Creature | DestinationZone$ ") +
           destination + QStringLiteral(" | DestinationZone2$ Hand | Tapped$ True | Attacking$ ") + attacking;
}
} // namespace

TEST(GainControlAndAttackingEntry, DigEntersAttackingTheDefendingPlayerInAnAttackTrigger)
{
    const QString attacks = QStringLiteral("T:Mode$ Attacks | ValidCard$ Card.Self | Execute$ Dig");
    EXPECT_TRUE(triggerSupported(attacks, digLine(QString::fromLatin1(kForm))));
    EXPECT_TRUE(triggerSupported(attacks, digLine(QStringLiteral("True"))));
}

TEST(GainControlAndAttackingEntry, DigDefendingPlayerFormNeedsAnAttackTriggerAndTheBattlefield)
{
    const QString upkeep = QStringLiteral("T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | Execute$ Dig");
    EXPECT_FALSE(triggerSupported(upkeep, digLine(QString::fromLatin1(kForm))));
    const QString attacks = QStringLiteral("T:Mode$ Attacks | ValidCard$ Card.Self | Execute$ Dig");
    EXPECT_FALSE(triggerSupported(attacks, digLine(QString::fromLatin1(kForm), QStringLiteral("Hand"))));
    EXPECT_FALSE(triggerSupported(attacks, digLine(QStringLiteral("SomeoneElse"))));
}
