// t8-301 part 2: Mode$ AbilityCast ValidSA$ Activated.Ninjutsu. The kind is read by the shared activation-kind parser;
// the server stamps it on the activation of a keyword-expanded ninjutsu ability. Outlast, Embalm and Eternalize have
// no engine ability to stamp them, so those triggers stay refused.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/cost.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/trigger_spec.h>

using namespace rules;

namespace
{

QStringList faceReasons(const QString &lines)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Enchantment\n") + lines;
    const FaceSupport support = checkSupport(CardScript::parse(text).faces[0]);
    QStringList reasons;
    for (const AbilitySupport &ability : support.abilities) {
        reasons.append(ability.reasons);
    }
    reasons.append(support.vetoReasons);
    reasons.removeDuplicates();
    return reasons;
}

QString watcher(const QString &validSa)
{
    return QStringLiteral(
               "T:Mode$ AbilityCast | ValidActivatingPlayer$ You | ValidSA$ %1 | TriggerZones$ Battlefield | "
               "Execute$ TrigDraw | ActivationLimit$ 1\nSVar:TrigDraw:DB$ Draw | NumCards$ 1\n")
        .arg(validSa);
}

} // namespace

TEST(T8301AbilityCastKinds, NinjutsuKindIsRead)
{
    const QStringList reasons = faceReasons(watcher(QStringLiteral("Activated.Ninjutsu")));
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(QLatin1Char(',')).toStdString();
}

TEST(T8301AbilityCastKinds, KeywordNinjutsuExpandsToTheAbilityTheServerStamps)
{
    const CardScript script =
        CardScript::parse(QStringLiteral("Name:Ninja\nManaCost:2 U\nTypes:Creature Ninja\nPT:2/2\nK:Ninjutsu:1 U\n"));
    ASSERT_FALSE(script.faces[0].abilities.isEmpty());
    EXPECT_TRUE(isNinjutsuAbility(script.faces[0].abilities.last()));
}

TEST(T8301AbilityCastKinds, KindsWithoutAnEngineAbilityStayRefused)
{
    for (const char *sa : {"Activated.Outlast", "Activated.Eternalize,Activated.Embalm"}) {
        EXPECT_FALSE(faceReasons(watcher(QString::fromLatin1(sa))).isEmpty()) << sa;
    }
}
