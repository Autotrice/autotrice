// Reflect Damage / Jade Monolith: a ChooseSource link plus an Effect whose DamageDone line redirects the chosen
// source's damage (to that source's controller, or to you for one target creature). Scripts are copies of the Forge
// shapes.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList reasonsOf(const QString &text)
{
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    QStringList all;
    for (const auto &a : s.abilities) {
        all += a.reasons;
    }
    return all;
}

const char *kReflect = "Name:Reflect Damage\nManaCost:3 R W\nTypes:Instant\n"
                       "A:SP$ ChooseSource | Choices$ Card,Emblem | SubAbility$ DBEffect | StackDescription$ "
                       "SpellDescription | SpellDescription$ x\n"
                       "SVar:DBEffect:DB$ Effect | ReplacementEffects$ SelflessDamage\n"
                       "SVar:SelflessDamage:Event$ DamageDone | ValidSource$ Card.ChosenCardStrict,Emblem.ChosenCard | "
                       "ReplaceWith$ SelflessDmg | DamageTarget$ ReplacedSourceController | Description$ x\n"
                       "SVar:SelflessDmg:DB$ ReplaceEffect | VarName$ Affected | VarValue$ ReplacedSourceController | "
                       "VarType$ Player | SubAbility$ ExileEffect\n"
                       "SVar:ExileEffect:DB$ ChangeZone | Defined$ Self | Origin$ Command | Destination$ Exile\n";

const char *kJade = "Name:Jade Monolith\nManaCost:4\nTypes:Artifact\n"
                    "A:AB$ ChooseSource | Cost$ 1 | Choices$ Card,Emblem | AILogic$ NeedsPrevention | SubAbility$ "
                    "DBEffect | SpellDescription$ x\n"
                    "SVar:DBEffect:DB$ Effect | ValidTgts$ Creature | TgtPrompt$ Select | ReplacementEffects$ "
                    "SelflessDamage | ExileOnMoved$ Battlefield | RememberObjects$ Targeted | SubAbility$ DBCleanup | "
                    "ConditionDefined$ ChosenCard | ConditionPresent$ Card,Emblem\n"
                    "SVar:SelflessDamage:Event$ DamageDone | ValidTarget$ Creature.IsRemembered | ValidSource$ "
                    "Card.ChosenCardStrict,Emblem.ChosenCard | ReplaceWith$ SelflessDmg | DamageTarget$ You | "
                    "Description$ x\n"
                    "SVar:SelflessDmg:DB$ ReplaceEffect | VarName$ Affected | VarValue$ You | VarType$ Player | "
                    "SubAbility$ ExileEffect\n"
                    "SVar:ExileEffect:DB$ ChangeZone | Defined$ Self | Origin$ Command | Destination$ Exile\n"
                    "SVar:DBCleanup:DB$ Cleanup | ClearChosenCard$ True\n";
} // namespace

TEST(T8831PreventRedirectChosenSourceShield, ReflectDamageIsSupported)
{
    const QStringList r = reasonsOf(QString::fromLatin1(kReflect));
    EXPECT_TRUE(r.isEmpty()) << r.join(QLatin1Char(',')).toStdString();
}

// A redirect to "You" has no field on the shield to say where the damage goes: it stays manual (never half-run).
TEST(T8831PreventRedirectChosenSourceShield, RedirectToYouStaysManual)
{
    const QStringList r = reasonsOf(QString::fromLatin1(kJade));
    EXPECT_TRUE(r.contains(QStringLiteral("replacement:prevent:ValidTarget")))
        << r.join(QLatin1Char(',')).toStdString();
}
