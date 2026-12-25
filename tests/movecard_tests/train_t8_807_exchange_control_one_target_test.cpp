/** @file train_t8_807_exchange_control_one_target_test.cpp
 *  @brief ExchangeControl of `Defined$ Self` with up to one target, and `CantFizzle$ True` (Gilded Drake): the
 *         support check no longer raises shape:exchangeTargetCount / param:ExchangeControl.CantFizzle.
 *  @ingroup Tests
 */

#include "game/server_card.h"
#include "server_test_helpers.h"

#include <QString>
#include <QStringList>
#include <gtest/gtest.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

QStringList faceReasons(const QString &text)
{
    const rules::CardScript script = rules::CardScript::parse(text);
    QStringList all;
    for (const auto &face : script.faces) {
        for (const rules::AbilitySupport &a : rules::checkSupport(face).abilities) {
            all.append(a.reasons);
        }
    }
    return all;
}

QString drake(const QString &exchange)
{
    return QStringLiteral("Name:Test Drake\nManaCost:1 U\nTypes:Creature Drake\nPT:3/3\nK:Flying\n"
                          "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | "
                          "Execute$ TrigExchange | TriggerDescription$ x\n"
                          "SVar:TrigExchange:DB$ ExchangeControl | Defined$ Self | ValidTgts$ Creature.OppCtrl | ") +
           exchange +
           QStringLiteral(" | SubAbility$ DBSacSelf\n"
                          "SVar:DBSacSelf:DB$ Sacrifice | ConditionDefined$ Self | ConditionPresent$ Card.YouCtrl\n");
}

} // namespace

TEST(ExchangeControlOneTarget, GildedDrakeIsSupported)
{
    const QStringList reasons = faceReasons(drake(QStringLiteral("TargetMin$ 0 | TargetMax$ 1 | CantFizzle$ True")));
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(", ").toStdString();
}

TEST(ExchangeControlOneTarget, UpToOneTargetWithoutCantFizzleIsSupported)
{
    const QStringList reasons = faceReasons(drake(QStringLiteral("TargetMin$ 0 | TargetMax$ 1")));
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(", ").toStdString();
}

TEST(ExchangeControlOneTarget, CantFizzleOtherThanTrueStaysManual)
{
    const QStringList reasons = faceReasons(drake(QStringLiteral("TargetMin$ 0 | TargetMax$ 1 | CantFizzle$ False")));
    EXPECT_TRUE(reasons.join(QLatin1Char(',')).contains(QStringLiteral("ExchangeControl.CantFizzle")));
}

TEST(ExchangeControlOneTarget, MoreThanOneTargetWithDefinedStaysManual)
{
    const QStringList reasons = faceReasons(drake(QStringLiteral("TargetMin$ 0 | TargetMax$ 2")));
    EXPECT_TRUE(reasons.join(QLatin1Char(',')).contains(QStringLiteral("shape:exchangeTargetCount")));
}
