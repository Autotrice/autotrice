// T8-446: a gate on a link behind a BidLife. The bidding is asked while the chain is expanded and the marker link
// changes nothing itself, so a gate on the winning bidder ("if you win the bidding, counter that spell") stands
// behind it. What the spliced BidSubAbility$ chain writes still disturbs a gate that reads it. Made-up scripts in
// the shape of Mages' Contest and Illicit Auction.

#include <QStringList>
#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList reasonsOf(const QString &script)
{
    QStringList reasons;
    for (const CardFace &face : CardScript::parse(script).faces) {
        for (const auto &ability : checkSupport(face).abilities) {
            reasons += ability.reasons;
        }
    }
    reasons.removeDuplicates();
    return reasons;
}

bool afterReason(const QStringList &reasons)
{
    for (const QString &reason : reasons) {
        if (reason.startsWith(QLatin1String("condition:after-"))) {
            return true;
        }
    }
    return false;
}

QString bidCard(const QString &subLinks)
{
    return QStringLiteral("Name:Test\nManaCost:1 R R\nTypes:Instant\n"
                          "A:SP$ BidLife | ValidTgts$ Creature | StartBidding$ 1 | BidSubAbility$ DBLoseLife\n"
                          "SVar:DBLoseLife:DB$ LoseLife | Defined$ Remembered | LifeAmount$ X | SubAbility$ DBNext\n"
                          "SVar:X:Count$ChosenNumber\n") +
           subLinks;
}
} // namespace

TEST(GuardsAfterBid, WinnerGateOnTheLinkAfterTheBidIsPlanned)
{
    // Mages' Contest: the gate names the high bidder and the bid's own life loss cannot change it.
    EXPECT_FALSE(afterReason(reasonsOf(
        bidCard(QStringLiteral("SVar:DBNext:DB$ Destroy | Defined$ Targeted | ConditionPlayerDefined$ Remembered | "
                               "ConditionPlayerContains$ You\n")))));
    // Pain's Reward: no gate at all stays as it was.
    EXPECT_TRUE(
        reasonsOf(bidCard(QStringLiteral("SVar:DBNext:DB$ Draw | Defined$ Remembered | NumCards$ 4\n"))).isEmpty());
}

TEST(GuardsAfterBid, AGateTheBidChainDisturbsIsStillRefused)
{
    // The spliced chain destroys a creature before a gate that reads who controls what.
    const QString script = bidCard(QStringLiteral(
        "SVar:DBNext:DB$ Destroy | Defined$ Targeted | SubAbility$ DBGate\n"
        "SVar:DBGate:DB$ Draw | Defined$ You | ConditionPlayerDefined$ Remembered | ConditionPlayerContains$ You\n"));
    EXPECT_TRUE(afterReason(reasonsOf(script)));
}
