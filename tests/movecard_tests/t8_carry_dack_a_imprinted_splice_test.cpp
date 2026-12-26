// Real-card test through the pause (incl. nothing-found) lands with slice b, when the parser accepts the form.
/** @file t8_carry_dack_a_imprinted_splice_test.cpp
 *  @brief Dack Fayden, Helping Hand, server half: the shared predicate rules::imprintedPoolSplicable and the server's
 *         imprintedRepeatBlocker accept only a pool a `DigUntil | ImprintFound` produced, and the parser still
 *         refuses `RepeatCards$ Card.IsImprinted` (the card stays manual until the parser slice lands).
 *  @ingroup Tests
 */

#include "game/effect_support.h"

#include <QList>
#include <QMap>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/repeat_each.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

using rules::ScriptAbility;

QList<ScriptAbility> chain(const QStringList &lines)
{
    QList<ScriptAbility> out;
    for (const QString &line : lines) {
        out.append(ScriptAbility::parse(line));
    }
    return out;
}

const QString kDig = QStringLiteral(
    "DB$ DigUntil | Amount$ X | Valid$ Creature.YouOwn | RevealedDestination$ Library | RevealedLibraryPosition$ -1 | "
    "FoundDestination$ Battlefield | ImprintFound$ True | Shuffle$ True");
const QString kGoad = QStringLiteral("DB$ Goad | Defined$ Imprinted | Duration$ Permanent");
const QString kMarker = QStringLiteral("DB$ RepeatEach | RepeatCards$ Card.IsImprinted | RepeatSubAbility$ DBBody");

} // namespace

TEST(T8CarryDackAImprintedSplice, FromImprintedDefaultsOff)
{
    EXPECT_FALSE(rules::RepeatEachPlan().fromImprinted);
}

TEST(T8CarryDackAImprintedSplice, DigImprintFoundIsTheOnlyProducer)
{
    const auto links = chain({kDig, kGoad, kMarker});
    EXPECT_TRUE(rules::imprintedPoolSplicable(links, 2));
    EXPECT_TRUE(rules::imprintedPoolSplicable(links, 2, {"table"}));
    EXPECT_EQ(effectsupport::imprintedRepeatBlocker(links, 2, {}), QString());
}

TEST(T8CarryDackAImprintedSplice, LandingZoneMustBeOneOfTheLoopsZones)
{
    const auto links = chain({kDig, kGoad, kMarker});
    EXPECT_FALSE(rules::imprintedPoolSplicable(links, 2, {"rfg"}));
    EXPECT_FALSE(rules::imprintedPoolSplicable(links, 2, {"hand", "grave"}));
    EXPECT_TRUE(rules::imprintedPoolSplicable(links, 2, {"rfg", "table"}));
}

TEST(T8CarryDackAImprintedSplice, NoProducerIsRefused)
{
    const auto links = chain({kGoad, kMarker});
    EXPECT_FALSE(rules::imprintedPoolSplicable(links, 1));
    EXPECT_EQ(effectsupport::imprintedRepeatBlocker(links, 1, {}),
              QStringLiteral("repeat:RepeatEach.imprinted-no-producer"));
}

TEST(T8CarryDackAImprintedSplice, OtherImprintProducersAreRefused)
{
    for (const char *other :
         {"DB$ ChangeZone | Origin$ Library | Destination$ Exile | Imprint$ True",
          "DB$ ChangeZone | Origin$ Library | Destination$ Exile | ImprintChanged$ True",
          "DB$ Bookkeeping | ImprintCards$ Valid Creature", "DB$ DigUntil | Valid$ Land | ImprintRevealed$ True"}) {
        const auto links = chain({kDig, QString::fromLatin1(other), kMarker});
        EXPECT_FALSE(rules::imprintedPoolSplicable(links, 2)) << other;
        EXPECT_TRUE(effectsupport::imprintedRepeatBlocker(links, 2, {}).startsWith("repeat:RepeatEach.imprinted-from"))
            << other;
    }
}

TEST(T8CarryDackAImprintedSplice, ImprintOffAndClearedPoolDoNotCount)
{
    EXPECT_FALSE(
        rules::imprintedPoolSplicable(chain({"DB$ DigUntil | Valid$ Creature | ImprintFound$ False", kMarker}), 1));
    EXPECT_FALSE(rules::imprintedPoolSplicable(chain({kDig, "DB$ Cleanup | ClearImprinted$ True", kMarker}), 2));
}

TEST(T8CarryDackAImprintedSplice, ACardWithNoZoneIsRefused)
{
    const auto links = chain({kDig, kGoad, kMarker});
    EXPECT_EQ(effectsupport::imprintedRepeatBlocker(links, 2, {nullptr}),
              QStringLiteral("repeat:RepeatEach.imprinted-controller-unknown"));
}

TEST(T8CarryDackAImprintedSplice, ParserStillRefusesTheMemoryPool)
{
    const QMap<QString, QString> svars{{"DBBody", "DB$ ChoosePlayer | Defined$ You | Choices$ Opponent.!IsRemembered"}};
    const auto plan = rules::RepeatEachPlan::parse(ScriptAbility::parse(kMarker), svars);
    EXPECT_FALSE(plan.fromImprinted);
    EXPECT_TRUE(plan.reasons.contains(QStringLiteral("param:RepeatEach.RepeatCards:memory")))
        << plan.reasons.join(",").toStdString();
}
