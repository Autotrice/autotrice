// T6U-ANIMATE-PUMP-EFFECT-B: Animate / Pump / Effect / Continuous params
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/effects/effect_static.h>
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

QStringList effectReasons(const char *line)
{
    const QMap<QString, QString> svars;
    return EffectStaticSpec::parse(ScriptAbility::parse(QString::fromLatin1(line)), svars).reasons;
}

bool namesReason(const QStringList &reasons, const char *part)
{
    for (const QString &reason : reasons) {
        if (reason.contains(QString::fromLatin1(part))) {
            return true;
        }
    }
    return false;
}
} // namespace

TEST(T6uAnimatePumpEffectBTest, UnlessAIIsAnAiHintAndNeverBlocks)
{
    // UnlessAI$ only tells Forge's AI when to use an UnlessCost; the server asks and pays the cost the same way.
    EXPECT_TRUE(supported("Pump | Defined$ Self | NumAtt$ +2 | NumDef$ +2 | UnlessCost$ DamageYou<4> | "
                          "UnlessPayer$ Player | UnlessAI$ Never"));
    const char *extra = "\nSVar:Big:Mode$ Continuous | Affected$ Creature | AddKeyword$ Flying";
    EXPECT_TRUE(supported(
        "Effect | ValidTgts$ Creature | RememberObjects$ Targeted | ExileOnMoved$ Battlefield | StaticAbilities$ Big",
        extra));
    EXPECT_TRUE(supported("Effect | ValidTgts$ Creature | RememberObjects$ Targeted | ExileOnMoved$ Battlefield | "
                          "StaticAbilities$ Big | UnlessCost$ U | UnlessAI$ WillAttack",
                          extra));
    // A line that still has an unsupported parameter is refused as before.
    EXPECT_FALSE(supported("Pump | Defined$ Self | NumAtt$ +2 | UnlessCost$ DamageYou<4> | UnlessAI$ Never | "
                           "UnknownParam$ True"));
}

TEST(T6uAnimatePumpEffectBTest, EffectWatchesEveryZoneOfAMovedList)
{
    // `ExileOnMoved$ Graveyard,Stack`: the remembered card is watched in both zones it can leave.
    const QStringList exile =
        effectReasons("DB$ Effect | RememberObjects$ TriggeredCard | ExileOnMoved$ Graveyard,Stack "
                      "| StaticAbilities$ Big");
    EXPECT_FALSE(namesReason(exile, "ExileOnMoved")) << exile.join(" || ").toStdString();

    // ForgetOnMoved reads the same list.
    const QStringList forget = effectReasons(
        "DB$ Effect | RememberObjects$ RememberedCard | ForgetOnMoved$ Graveyard,Exile | StaticAbilities$ Play");
    EXPECT_FALSE(namesReason(forget, "ForgetOnMoved")) << forget.join(" || ").toStdString();

    // A zone no watch knows stays manual, named per zone.
    const QStringList hand =
        effectReasons("DB$ Effect | RememberObjects$ Targeted | ExileOnMoved$ Graveyard,Hand | StaticAbilities$ Big");
    EXPECT_TRUE(namesReason(hand, "ExileOnMoved.Hand")) << hand.join(" || ").toStdString();
    EXPECT_FALSE(namesReason(hand, "ExileOnMoved.Graveyard")) << hand.join(" || ").toStdString();
}
