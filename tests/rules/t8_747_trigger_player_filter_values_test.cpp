// t8-747: a Phase trigger's ValidPlayer$ reads `Player.Chosen` (the player the source chose as it entered) and
// `Player.EnchantedController`; the chosen player is judged from the turn player's facts.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/trigger_mode.h>
#include <libcockatrice/rules/trigger_spec.h>

using namespace rules;

namespace
{
QStringList reasonsOf(const QString &trigger)
{
    CardFace face;
    face.triggers.append(ScriptAbility::parse(trigger));
    face.svars.insert(QStringLiteral("TrigDraw"), QStringLiteral("DB$ Draw | NumCards$ 1"));
    const FaceSupport support = checkSupport(face);
    return support.abilities.isEmpty() ? QStringList() : support.abilities.first().reasons;
}
} // namespace

TEST(T8747TriggerPlayerFilterValues, PhaseReadsPlayerChosen)
{
    const QString line = QStringLiteral(
        "Mode$ Phase | Phase$ Upkeep | ValidPlayer$ Player.Chosen | TriggerZones$ Battlefield | Execute$ TrigDraw");
    EXPECT_TRUE(reasonsOf(line).isEmpty()) << reasonsOf(line).join(",").toStdString();
    const TriggerSpec spec = TriggerSpec::parse(ScriptAbility::parse(line));
    EXPECT_EQ(spec.player, TriggerSpec::PlayerFilter::Chosen);
}

TEST(T8747TriggerPlayerFilterValues, ChosenOnlyAcceptsTheChosenTurnPlayer)
{
    const TriggerSpec spec = TriggerSpec::parse(ScriptAbility::parse(
        QStringLiteral("Mode$ Phase | Phase$ Upkeep | ValidPlayer$ Player.Chosen | Execute$ TrigDraw")));
    TriggerContext context;
    context.phase = 1;
    const TriggerEventRule *rule = nullptr;
    const TriggerMode *mode = TriggerModeRegistry::instance().find(QStringLiteral("Phase"));
    ASSERT_NE(mode, nullptr);
    rule = &mode->events.first();
    EXPECT_FALSE(rule->matches(spec, context));
    context.turnPlayerIsChosen = true;
    EXPECT_TRUE(rule->matches(spec, context));
}

TEST(T8747TriggerPlayerFilterValues, EnchantedControllerStillRead)
{
    EXPECT_TRUE(reasonsOf(QStringLiteral("Mode$ Phase | Phase$ Upkeep | ValidPlayer$ Player.EnchantedController | "
                                         "TriggerZones$ Battlefield | Execute$ TrigDraw"))
                    .isEmpty());
}

TEST(T8747TriggerPlayerFilterValues, UnknownPlayerWordStillRefused)
{
    EXPECT_TRUE(reasonsOf(QStringLiteral("Mode$ Phase | Phase$ Upkeep | ValidPlayer$ Player.Bogus | "
                                         "TriggerZones$ Battlefield | Execute$ TrigDraw"))
                    .contains(QStringLiteral("trigger-param:Phase.ValidPlayer")));
}

TEST(T8747TriggerPlayerFilterValues, TheRackLeavesTheDump)
{
    const QString text = QStringLiteral(
        "Name:The Rack\nManaCost:1\nTypes:Artifact\n"
        "K:ETBReplacement:Other:ChooseP\n"
        "SVar:ChooseP:DB$ ChoosePlayer | Defined$ You | Choices$ Player.Opponent | AILogic$ MostCardsInHand\n"
        "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ Player.Chosen | TriggerZones$ Battlefield | Execute$ TrigDamage\n"
        "SVar:TrigDamage:DB$ DealDamage | Defined$ ChosenPlayer | NumDmg$ X\n"
        "SVar:X:Count$ValidHand Card.ChosenCtrl/NMinus.3\n");
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    QStringList r;
    for (const auto &a : s.abilities) {
        r << a.reasons;
    }
    EXPECT_FALSE(r.contains(QStringLiteral("trigger-param:Phase.ValidPlayer")));
    EXPECT_TRUE(r.isEmpty()) << r.join(",").toStdString();
}
