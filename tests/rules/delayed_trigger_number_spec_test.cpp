// DelayedTrigger RememberNumber$ read by a Phase trigger's mana effect (Mana Drain / Scattering Stroke shapes).
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
FaceSupport supportOf(const QString &body)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:U U\nTypes:Instant\n") + body + QLatin1Char('\n');
    return checkSupport(CardScript::parse(text).faces[0]);
}

QString drain(const QString &delayExtra, const QString &mana = QStringLiteral("DB$ Mana | Produced$ C | Amount$ X"))
{
    return QStringLiteral("A:SP$ Counter | TargetType$ Spell | ValidTgts$ Card | RememberCounteredCMC$ True | "
                          "SubAbility$ DBDelay\n"
                          "SVar:DBDelay:DB$ DelayedTrigger | Mode$ Phase | Phase$ Main1 | ValidPlayer$ You | ") +
           delayExtra +
           QStringLiteral(" | Execute$ TrigMana | SubAbility$ DBCleanup\n"
                          "SVar:TrigMana:") +
           mana + QStringLiteral("\nSVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\nSVar:X:Count$RememberedNumber");
}

bool ok(const QString &body)
{
    const FaceSupport s = supportOf(body);
    return s.abilities.size() == 1 && s.abilities[0].supported;
}
} // namespace

TEST(DelayedTriggerNumberSpecTest, ManaDrainShapeIsSupported)
{
    EXPECT_TRUE(ok(drain(QStringLiteral("RememberNumber$ True"))));
}

TEST(DelayedTriggerNumberSpecTest, NonTrueRememberNumberStaysManual)
{
    EXPECT_FALSE(ok(drain(QStringLiteral("RememberNumber$ Maybe"))));
    EXPECT_FALSE(ok(drain(QStringLiteral("RememberNumber$ False"))));
}

TEST(DelayedTriggerNumberSpecTest, OnlyPhaseTriggersMayCarryTheNumber)
{
    const QString body =
        QStringLiteral("A:SP$ Counter | TargetType$ Spell | ValidTgts$ Card | RememberCounteredCMC$ True | "
                       "SubAbility$ DBDelay\n"
                       "SVar:DBDelay:DB$ DelayedTrigger | Mode$ ChangesZone | Origin$ Battlefield | "
                       "Destination$ Graveyard | RememberNumber$ True | Execute$ TrigMana\n"
                       "SVar:TrigMana:DB$ Mana | Produced$ C | Amount$ X\nSVar:X:Count$RememberedNumber");
    EXPECT_FALSE(ok(body));
}

TEST(DelayedTriggerNumberSpecTest, UnknownRememberCounteredCmcValueStaysManual)
{
    EXPECT_FALSE(
        ok(drain(QStringLiteral("RememberNumber$ True"))
               .replace(QStringLiteral("RememberCounteredCMC$ True"), QStringLiteral("RememberCounteredCMC$ Maybe"))));
}
