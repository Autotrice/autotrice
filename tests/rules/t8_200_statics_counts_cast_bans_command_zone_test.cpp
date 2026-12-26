// t8-200 statics: counts, cast bans, command zone. The cast ban an Effect hosts for a remembered player:
// `RememberObjects$ TriggeredDefendingPlayer` (Xantid Swarm) and `TargetedController` (Render Silent).

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QString reasonsOf(const QString &text)
{
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    QStringList all;
    for (const AbilitySupport &ability : s.abilities) {
        all.append(ability.reasons);
    }
    return all.join(QStringLiteral(", "));
}
} // namespace

TEST(T8_200CastBans, AttackTriggerBansTheDefendingPlayersCasts)
{
    const QString text = QStringLiteral(
        "Name:Swarm Test\nManaCost:G\nTypes:Creature Insect\nPT:0/1\n"
        "T:Mode$ Attacks | ValidCard$ Card.Self | TriggerZones$ Battlefield | Execute$ TrigEffect | "
        "TriggerDescription$ x\n"
        "SVar:TrigEffect:DB$ Effect | RememberObjects$ TriggeredDefendingPlayer | StaticAbilities$ CantBeCast\n"
        "SVar:CantBeCast:Mode$ CantBeCast | ValidCard$ Card | Caster$ Player.IsRemembered | Description$ x\n");
    EXPECT_EQ(reasonsOf(text).toStdString(), "");
}

TEST(T8_200CastBans, CounterThenBanTheSpellsController)
{
    const QString text = QStringLiteral(
        "Name:Silent Test\nManaCost:W U U\nTypes:Instant\n"
        "A:SP$ Counter | TargetType$ Spell | TgtPrompt$ x | ValidTgts$ Card | SubAbility$ DBEffect\n"
        "SVar:DBEffect:DB$ Effect | StaticAbilities$ CantBeCast | RememberObjects$ TargetedController\n"
        "SVar:CantBeCast:Mode$ CantBeCast | ValidCard$ Card | Caster$ Player.IsRemembered | Description$ x\n");
    EXPECT_EQ(reasonsOf(text).toStdString(), "");
}
