/** @file t8_651_amounts_read_after_charm_dig_and_surveil_test.cpp
 *  @brief T8-651: an amount that counts the cards an earlier Dig remembered (`Count$ValidGraveyard ...IsRemembered`,
 *         `Count$ValidExile ...IsRemembered`) is read once the Dig has moved them: the resolver pauses behind the Dig.
 *         Made-up scripts only.
 *  @ingroup Tests
 */

#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

namespace
{
QString reasonsOf(const char *abilities, const char *svars)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:B\nTypes:Sorcery\n") + QString::fromLatin1(abilities) +
                         QLatin1Char('\n') + QString::fromLatin1(svars) + QLatin1Char('\n');
    const rules::FaceSupport s = rules::checkSupport(rules::CardScript::parse(text).faces[0]);
    QStringList all;
    for (const auto &ability : s.abilities) {
        all += ability.reasons;
    }
    return all.join(QLatin1Char(','));
}
} // namespace

// Pako: exile the top card of each player's library, then count the noncreature cards exiled this way.
TEST(T8651AmountsAfterDig, ADigThatTakesEverythingThenCountsItsExiledCardsIsSupported)
{
    EXPECT_EQ(reasonsOf("A:SP$ Dig | Defined$ Player | DigNum$ 1 | ChangeNum$ All | DestinationZone$ Exile | "
                        "RememberChanged$ True | SubAbility$ DBCount",
                        "SVar:DBCount:DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ X | "
                        "SubAbility$ DBCleanup\n"
                        "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
                        "SVar:X:Count$ValidExile Card.IsRemembered+nonCreature")
                  .toStdString(),
              "");
}

// Discerning Taste: the pick is asked first, the rest go to the graveyard, then the life gain counts what they were.
TEST(T8651AmountsAfterDig, ADigWithAPickThenCountsWhatWentToTheGraveyardIsSupported)
{
    EXPECT_EQ(reasonsOf("A:SP$ Dig | DigNum$ 4 | DestinationZone2$ Graveyard | NoReveal$ True | "
                        "RememberMovedToZone$ 2 | SubAbility$ DBLifeGain",
                        "SVar:DBLifeGain:DB$ GainLife | Defined$ You | LifeAmount$ X | SubAbility$ DBCleanup\n"
                        "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
                        "SVar:X:Count$ValidGraveyard Creature.IsRemembered$GreatestCardPower")
                  .toStdString(),
              "");
}

// A chain whose later link is not one the resolver can pause before stays manual.
TEST(T8651AmountsAfterDig, ADigFollowedByALinkThePauseCannotSpanStaysManual)
{
    const QString reasons = reasonsOf("A:SP$ Dig | DigNum$ 4 | DestinationZone2$ Graveyard | NoReveal$ True | "
                                      "RememberMovedToZone$ 2 | SubAbility$ DBVote",
                                      "SVar:DBVote:DB$ Vote | Defined$ Player | VoteCard$ Card | SubAbility$ DBGain\n"
                                      "SVar:DBGain:DB$ GainLife | LifeAmount$ X\n"
                                      "SVar:X:Count$ValidGraveyard Creature.IsRemembered");
    EXPECT_TRUE(reasons.contains(QStringLiteral("amount:after-dig"))) << reasons.toStdString();
}
