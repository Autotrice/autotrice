// t8-115 Effect options, small single-effect pieces 5: SetState `NewState$ FaceDown` (in place of Mode$) and
// `Mandatory$ True` on a picked SetState. Scripts are made-up cards in the shapes the coverage dump listed.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/set_state_spec.h>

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

TEST(T8_115EffectOptions5, NewStateFaceDownReadsAsTurnFaceDown)
{
    const QString text = QStringLiteral(
        "Name:Test Valesk\nManaCost:6 R\nTypes:Creature Beast\nPT:5/5\n"
        "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigDown\n"
        "SVar:TrigDown:DB$ SetState | NewState$ FaceDown\n");
    const QString reasons = reasonsOf(text);
    EXPECT_FALSE(reasons.contains(QStringLiteral("mode:"))) << reasons.toStdString();
    EXPECT_FALSE(reasons.contains(QStringLiteral("NewState"))) << reasons.toStdString();
}

TEST(T8_115EffectOptions5, OtherNewStateStaysManual)
{
    const QString text = QStringLiteral(
        "Name:Test Valesk\nManaCost:6 R\nTypes:Creature Beast\nPT:5/5\n"
        "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigDown\n"
        "SVar:TrigDown:DB$ SetState | NewState$ Transformed\n");
    EXPECT_FALSE(reasonsOf(text).isEmpty());
}

TEST(T8_115EffectOptions5, MandatoryTrueIsRead)
{
    const CardScript script = CardScript::parse(
        QStringLiteral("Name:T\nManaCost:W\nTypes:Sorcery\nA:SP$ SetState | Choices$ Creature.faceDown+YouCtrl | "
                       "Mandatory$ True | Mode$ TurnFaceUp\n"));
    SetStateSpec spec;
    ASSERT_TRUE(SetStateSpec::parseAbility(&script.faces[0], script.faces[0].abilities.first(), spec));
    EXPECT_FALSE(spec.reasons.join(QLatin1Char(',')).contains(QStringLiteral("Mandatory")))
        << spec.reasons.join(QLatin1Char(',')).toStdString();
}

TEST(T8_115EffectOptions5, MandatoryFalseStaysManual)
{
    const CardScript script = CardScript::parse(
        QStringLiteral("Name:T\nManaCost:W\nTypes:Sorcery\nA:SP$ SetState | Choices$ Creature.faceDown+YouCtrl | "
                       "Mandatory$ False | Mode$ TurnFaceUp\n"));
    SetStateSpec spec;
    ASSERT_TRUE(SetStateSpec::parseAbility(&script.faces[0], script.faces[0].abilities.first(), spec));
    EXPECT_TRUE(spec.reasons.contains(QStringLiteral("param:SetState.Mandatory")));
}
