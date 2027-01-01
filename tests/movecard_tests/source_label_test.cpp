/** @file source_label_test.cpp
 *  @brief EffectPlanContext::sourceLabel() is the one rule for the source name an effect shows: the resolving spell's
 *         name, empty when there is no spell or it is face down (CR 708.2: a face-down object has no name others can
 *         see). sourceLabelOr() reads as a sentence when the label is empty.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/server_card.h"

#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/rng/rng_abstract.h>

namespace effecthandlers
{
QString triggerAnnotation(const EffectPlanContext &ctx, const QString &desc);
}

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

TEST(SourceLabelTest, NoSpellGivesNoLabelAndTheFallback)
{
    EffectPlanContext ctx;
    EXPECT_TRUE(ctx.sourceLabel().isEmpty());
    EXPECT_EQ(ctx.sourceLabelOr(QStringLiteral("The effect")), QStringLiteral("The effect"));
}

TEST(SourceLabelTest, AFaceUpSpellGivesItsName)
{
    Server_Card spell({QStringLiteral("Test Spell"), QStringLiteral("x")}, 1, 0, 0);
    EffectPlanContext ctx;
    ctx.spell = &spell;
    EXPECT_EQ(ctx.sourceLabel(), QStringLiteral("Test Spell"));
    EXPECT_EQ(ctx.sourceLabelOr(QStringLiteral("The effect")), QStringLiteral("Test Spell"));
}

TEST(SourceLabelTest, AFaceDownSpellNeverNamesItself)
{
    Server_Card spell({QStringLiteral("Test Spell"), QStringLiteral("x")}, 1, 0, 0);
    spell.setFaceDown(true);
    EffectPlanContext ctx;
    ctx.spell = &spell;
    EXPECT_TRUE(ctx.sourceLabel().isEmpty());
    EXPECT_EQ(ctx.sourceLabelOr(QStringLiteral("The effect")), QStringLiteral("The effect"));
}

TEST(SourceLabelTest, ATriggerAnnotationNamesAFaceUpSourceAndNeverReadsBlankForAFaceDownOne)
{
    Server_Card spell({QStringLiteral("Test Spell"), QStringLiteral("x")}, 1, 0, 0);
    EffectPlanContext ctx;
    ctx.spell = &spell;
    EXPECT_EQ(effecthandlers::triggerAnnotation(ctx, {}),
              QStringLiteral("Trigger: Test Spell. Resolve it, or move it away to decline."));
    spell.setFaceDown(true);
    EXPECT_EQ(effecthandlers::triggerAnnotation(ctx, {}),
              QStringLiteral("Trigger: a face-down card. Resolve it, or move it away to decline."));
    EXPECT_EQ(effecthandlers::triggerAnnotation(ctx, QStringLiteral("draw")),
              QStringLiteral("Trigger: a face-down card \u2014 draw"));
}

TEST(SourceLabelTest, ADamageSourceCardFollowsTheSameRule)
{
    EXPECT_TRUE(effecthandlers::sourceLabelOf(nullptr).isEmpty());
    Server_Card card({QStringLiteral("Test Source"), QStringLiteral("x")}, 1, 0, 0);
    EXPECT_EQ(effecthandlers::sourceLabelOf(&card), QStringLiteral("Test Source"));
    card.setFaceDown(true);
    EXPECT_TRUE(effecthandlers::sourceLabelOf(&card).isEmpty());
}
