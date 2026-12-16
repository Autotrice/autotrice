// Yarus dies-return chain end to end: Yarus dies-return chain end to end
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
bool supported(const char *ability, const char *extra = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ") + QString::fromLatin1(ability) +
                         QLatin1Char('\n') + QString::fromLatin1(extra);
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return s.abilities.size() == 1 && s.abilities[0].supported;
}
} // namespace

namespace
{
const char *kChain =
    "Name:Test Roar\nManaCost:3 G\nTypes:Enchantment\n"
    "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Creature.YouCtrl | "
    "TriggerZones$ Battlefield | Execute$ TrigReturn\n"
    "SVar:TrigReturn:DB$ ChangeZone | Defined$ TriggeredNewCardLKICopy | Origin$ Graveyard | "
    "Destination$ Battlefield | FaceDown$ True | ConditionDefined$ TriggeredCard | ConditionPresent$ Card.Permanent | "
    "RememberChanged$ True | SubAbility$ DBFlip\n"
    "SVar:DBFlip:DB$ SetState | Defined$ Remembered | Mode$ TurnFaceUp | SubAbility$ DBCleanup\n"
    "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n";
}

namespace
{
FaceSupport chainWith(const QString &gate, const QString &trigger = QString())
{
    QString text = QString::fromLatin1(kChain);
    text.replace(QStringLiteral("ConditionDefined$ TriggeredCard | ConditionPresent$ Card.Permanent"), gate);
    if (!trigger.isEmpty()) {
        text.replace(QStringLiteral("Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Creature.YouCtrl"),
                     trigger);
    }
    return checkSupport(CardScript::parse(text).faces[0]);
}

bool allSupported(const FaceSupport &s)
{
    bool any = false;
    for (const auto &a : s.abilities) {
        any = true;
        if (!a.supported) {
            return false;
        }
    }
    return any;
}
} // namespace

TEST(YarusFaceupReturnSpecTest, WholeChainIsSupported)
{
    const FaceSupport s =
        chainWith(QStringLiteral("ConditionDefined$ TriggeredCard | ConditionPresent$ Card.Permanent"));
    EXPECT_TRUE(allSupported(s));
}

TEST(YarusFaceupReturnSpecTest, ChainWithGateHasAbilities)
{
    const FaceSupport s = checkSupport(CardScript::parse(QString::fromLatin1(kChain)).faces[0]);
    EXPECT_FALSE(s.abilities.isEmpty());
}

TEST(YarusFaceupReturnSpecTest, StateReadingGateOnTheLeftCardStaysManual)
{
    // A tapped or controlled-by test reads state the card lost when it left the battlefield.
    EXPECT_FALSE(
        allSupported(chainWith(QStringLiteral("ConditionDefined$ TriggeredCard | ConditionPresent$ Card.tapped"))));
    EXPECT_FALSE(
        allSupported(chainWith(QStringLiteral("ConditionDefined$ TriggeredCard | ConditionPresent$ Card.YouCtrl"))));
}

TEST(YarusFaceupReturnSpecTest, TriggeredCardGateOnATriggerWithNoSuchCardStaysManual)
{
    const QString gate = QStringLiteral("ConditionDefined$ TriggeredCard | ConditionPresent$ Card.Permanent");
    QString text = QString::fromLatin1(kChain);
    text.replace(QStringLiteral(
                     "Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Creature.YouCtrl | "
                     "TriggerZones$ Battlefield"),
                 QStringLiteral("Mode$ Phase | Phase$ Upkeep | TriggerZones$ Battlefield"));
    text.replace(QStringLiteral("Defined$ TriggeredNewCardLKICopy"), QStringLiteral("Defined$ Self"));
    EXPECT_FALSE(allSupported(checkSupport(CardScript::parse(text).faces[0]))) << gate.toStdString();
}
