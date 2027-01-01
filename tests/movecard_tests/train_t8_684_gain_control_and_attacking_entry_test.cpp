// t8-684: `GainControl$ DelayTriggerRemembered` on a delayed trigger's graveyard return (Plague Reaver) is read; the
// other gain-control and attacking-entry shapes that still need server work stay manual.

#include <gtest/gtest.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

using namespace rules;

namespace
{
QStringList reasonsOfText(const QString &text)
{
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    QStringList out;
    for (const auto &a : s.abilities) {
        out += a.reasons;
    }
    return out;
}

QStringList delayedReturnReasons(const char *changeZoneParams)
{
    return reasonsOfText(
        QStringLiteral("Name:Test\nManaCost:2 B\nTypes:Creature Beast\nPT:6/5\n"
                       "A:AB$ DelayedTrigger | Cost$ Discard<2/Card> Sac<1/CARDNAME> | ValidTgts$ Opponent | "
                       "Mode$ Phase | Phase$ Upkeep | ValidPlayer$ Player.IsTriggerRemembered | "
                       "RememberObjects$ Targeted & SacrificedCards | Execute$ DBChange\n"
                       "SVar:DBChange:DB$ ChangeZone | Defined$ DelayTriggerRememberedLKI | ") +
        QString::fromLatin1(changeZoneParams) + QLatin1Char('\n'));
}
} // namespace

TEST(T8684GainControl, DelayedReturnUnderTheRememberedPlayersControlIsRead)
{
    const QStringList r =
        delayedReturnReasons("Origin$ Graveyard | Destination$ Battlefield | GainControl$ DelayTriggerRemembered");
    EXPECT_FALSE(r.contains("param:ChangeZone.GainControl")) << r.join(",").toStdString();
    EXPECT_TRUE(r.isEmpty()) << r.join(",").toStdString();
}

TEST(T8684GainControl, OtherPlayerWordsAndDestinationsStayManual)
{
    EXPECT_TRUE(delayedReturnReasons("Origin$ Graveyard | Destination$ Battlefield | GainControl$ Nonsense")
                    .contains("param:ChangeZone.GainControl"));
    EXPECT_TRUE(delayedReturnReasons("Origin$ Graveyard | Destination$ Hand | GainControl$ DelayTriggerRemembered")
                    .contains("param:ChangeZone.GainControl"));
}
