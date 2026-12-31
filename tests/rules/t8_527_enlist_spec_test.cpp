// KW-ENLIST (CR 702.154): a printed `K:Enlist` is the optional attack cost it stands for - as this creature attacks,
// you may tap a nonattacking creature you control without summoning sickness; if you do, this creature gets +X/+0
// until end of turn, X being that creature's power. CardScript::parse writes it as Forge's `Mode$ OptionalAttackCost`
// static with `Cost$ Enlist`, and the offer resolves as `DB$ AttackEnlist`. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/check_context.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/optional_attack_cost.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QString enlisterScript(const QString &keywordLine)
{
    return QStringLiteral("Name:Test Enlister\nManaCost:1 R\nTypes:Creature Human Soldier\nPT:2/2\n") + keywordLine +
           QLatin1Char('\n');
}

OptionalAttackCost attackCost(const QString &line)
{
    return OptionalAttackCost::parse(ScriptAbility::parse(line));
}
} // namespace

TEST(T8_527Enlist, PrintedKeywordBecomesTheAttackCost)
{
    const CardFace face = CardScript::parse(enlisterScript(QStringLiteral("K:Enlist"))).faces[0];
    const FaceSupport support = checkSupport(face);
    EXPECT_TRUE(support.vetoReasons.isEmpty()) << support.vetoReasons.join(',').toStdString();
    ASSERT_EQ(face.statics.size(), 1);
    const OptionalAttackCost cost = OptionalAttackCost::parse(face.statics[0]);
    EXPECT_TRUE(cost.isSupported());
    EXPECT_TRUE(cost.enlist);
    EXPECT_EQ(cost.resolveLink().api, QStringLiteral("AttackEnlist"));
}

TEST(T8_527Enlist, TheKeywordLineIsRecognised)
{
    const CardFace face = CardScript::parse(enlisterScript(QStringLiteral("K:Enlist"))).faces[0];
    const FaceSupport support = checkSupport(face);
    ASSERT_EQ(support.keywordLines.size(), 1);
    EXPECT_TRUE(support.keywordLines[0].recognised);
    EXPECT_TRUE(support.keywordLines[0].reasons.isEmpty()) << support.keywordLines[0].reasons.join(',').toStdString();
}

TEST(T8_527Enlist, TheEnlistLinkIsASupportedEffect)
{
    // The link the offer runs on resolve is supported on its own (no parameters: the creature to tap is picked then).
    const EffectCheck *check = EffectRegistry::instance().find(QStringLiteral("AttackEnlist"));
    ASSERT_NE(check, nullptr);
    const QStringList reasons = runCheck(*check, ScriptAbility::parse(QStringLiteral("DB$ AttackEnlist")), false);
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(',').toStdString();
}

TEST(T8_527Enlist, TheCostIsOnlyThePlainEnlistForm)
{
    EXPECT_TRUE(
        attackCost(QStringLiteral("Mode$ OptionalAttackCost | ValidCard$ Card.Self | Cost$ Enlist")).isSupported());
    // Anything else is another cost shape and stays manual by the stable reason.
    const OptionalAttackCost odd =
        attackCost(QStringLiteral("Mode$ OptionalAttackCost | ValidCard$ Card.Self | Cost$ Enlist<1/CARDNAME>"));
    EXPECT_FALSE(odd.isSupported());
    EXPECT_TRUE(odd.reasons.contains(QStringLiteral("cost:OptionalAttackCost"))) << odd.reasons.join(',').toStdString();
}

TEST(T8_527Enlist, TheExertFormIsStillRead)
{
    // The Enlist cost shares the mode with the exert form: it is not regressed.
    const OptionalAttackCost exert =
        attackCost(QStringLiteral("Mode$ OptionalAttackCost | ValidCard$ Card.Self | Cost$ Exert<1/CARDNAME>"));
    EXPECT_TRUE(exert.isSupported());
    EXPECT_FALSE(exert.enlist);
    EXPECT_EQ(exert.resolveLink().api, QStringLiteral("AttackExert"));
}

TEST(T8_527Enlist, AKeywordWithAParameterStaysManual)
{
    const CardFace face = CardScript::parse(enlisterScript(QStringLiteral("K:Enlist:Something"))).faces[0];
    const FaceSupport support = checkSupport(face);
    ASSERT_EQ(support.keywordLines.size(), 1);
    EXPECT_FALSE(support.keywordLines[0].reasons.isEmpty()) << "a parameter is another shape";
    EXPECT_TRUE(face.statics.isEmpty()) << "only the plain keyword is expanded";
}
