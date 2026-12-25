/** @file t8_375_effect_memory_remembered_and_imprinted_rememb_p3_test.cpp
 *  @brief Effect `RememberObjects$` player words (TargetedOrController, TargetedOwner, Caster): the support check no
 *         longer raises their `param:Effect.RememberObjects.*` reasons. Scripts are the Forge lines of the cards named.
 *  @ingroup Tests
 */

#include "game/server_card.h"
#include "server_test_helpers.h"

#include <QString>
#include <QStringList>
#include <gtest/gtest.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/player_spec.h>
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

bool anyContains(const QStringList &reasons, const QString &needle)
{
    for (const QString &r : reasons) {
        if (r.contains(needle)) {
            return true;
        }
    }
    return false;
}

} // namespace

TEST(EffectMemoryRememberedP3, FlamesOfTheBloodHandTargetedOrControllerIsRead)
{
    const QStringList reasons = faceReasons(QStringLiteral(
        "Name:Flames of the Blood Hand\nManaCost:2 R\nTypes:Instant\n"
        "A:SP$ DealDamage | ValidTgts$ Player,Planeswalker | NumDmg$ 4 | NoPrevention$ True | "
        "SubAbility$ PreventHealing\n"
        "SVar:PreventHealing:DB$ Effect | ReplacementEffects$ GainLifeEvent | RememberObjects$ TargetedOrController\n"
        "SVar:GainLifeEvent:Event$ GainLife | ValidPlayer$ Player.IsRemembered | Prevent$ True | Description$ x\n"));
    EXPECT_FALSE(anyContains(reasons, QStringLiteral("RememberObjects"))) << reasons.join(", ").toStdString();
}

TEST(EffectMemoryRememberedP3, ReflectorMageTargetedAndOwnerStaysRefused)
{
    const QStringList reasons = faceReasons(QStringLiteral(
        "Name:Test Mage\nManaCost:1 W U\nTypes:Creature Human Wizard\nPT:2/3\n"
        "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ "
        "TrigChangeZone\n"
        "SVar:TrigChangeZone:DB$ ChangeZone | ValidTgts$ Creature.OppCtrl | Origin$ Battlefield | "
        "Destination$ Hand | SubAbility$ DBEffect\n"
        "SVar:DBEffect:DB$ Effect | RememberObjects$ Targeted & TargetedOwner | StaticAbilities$ CantCast | "
        "Duration$ UntilYourNextTurn\n"
        "SVar:CantCast:Mode$ CantBeCast | ValidCard$ Card.sameName | Caster$ Player.IsRemembered | Description$ x\n"));
    // The target card has moved (or ceased to exist, for a token) before the Effect snapshots it, and the cast
    // restriction reads only live remembered cards: the combined form stays manual.
    EXPECT_TRUE(anyContains(reasons, QStringLiteral("RememberObjects"))) << reasons.join(", ").toStdString();
}

TEST(EffectMemoryRememberedP3, CasterAndValidPartIsRead)
{
    const QStringList reasons = faceReasons(QStringLiteral(
        "Name:Test Rebuke\nManaCost:R\nTypes:Instant\n"
        "A:SP$ Effect | StaticAbilities$ OppPerms | RememberObjects$ Caster & Valid Permanent.OppCtrl\n"
        "SVar:OppPerms:Mode$ Continuous | Affected$ Permanent.IsRemembered | AddKeyword$ Haste | Description$ x\n"));
    EXPECT_FALSE(anyContains(reasons, QStringLiteral("RememberObjects"))) << reasons.join(", ").toStdString();
}

TEST(EffectMemoryRememberedP3, CasterParsesAsYou)
{
    EXPECT_EQ(rules::PlayerSpec::parse(QStringLiteral("Caster")).kind, rules::PlayerSpec::Kind::You);
}
