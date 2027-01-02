/** @file t8_845_combat_and_history_selector_words_test.cpp
 *  @brief Combat and history selector words read by the trigger parser. Made-up scripts.
 *  @ingroup Tests
 */

#include <QString>
#include <QStringList>
#include <gtest/gtest.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/valid_selector.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

namespace
{

QStringList reasonsOfText(const char *text)
{
    const rules::CardScript script = rules::CardScript::parse(QString::fromUtf8(text));
    QStringList out;
    for (const rules::CardFace &face : script.faces) {
        const rules::FaceSupport support = rules::checkSupport(face);
        for (const rules::AbilitySupport &a : support.abilities) {
            out += a.reasons;
        }
        out += support.vetoReasons;
    }
    out.removeDuplicates();
    return out;
}

} // namespace

TEST(T8845CombatHistoryWords, SpellSacrificeIsNotRecordedSoSacrificedColoursStayManual)
{
    // A spell's sacrifice cost is not recorded by the server, so the colours cannot be read at resolve.
    const QStringList reasons =
        reasonsOfText("Name:Mind Extraction\n"
                      "ManaCost:2 B\n"
                      "Types:Sorcery\n"
                      "A:SP$ Discard | Cost$ 2 B Sac<1/Creature> | ValidTgts$ Player | DiscardValid$ "
                      "Card.SharesColorWith Sacrificed | Mode$ RevealDiscardAll | SpellDescription$ x\n");
    EXPECT_FALSE(reasons.isEmpty());
}

TEST(T8845CombatHistoryWords, ActivatedSacrificeColoursAreReadable)
{
    const QStringList reasons =
        reasonsOfText("Name:Made Up\n"
                      "ManaCost:2 B\n"
                      "Types:Creature Imp\n"
                      "PT:1/1\n"
                      "A:AB$ Discard | Cost$ 2 B Sac<1/Creature> | ValidTgts$ Player | DiscardValid$ "
                      "Card.SharesColorWith Sacrificed | Mode$ RevealDiscardAll | SpellDescription$ x\n");
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(',').toStdString();
}

TEST(T8845CombatHistoryWords, SharesColorWithSacrificedReadsTheSacrificedColours)
{
    const rules::ValidSelector selector =
        rules::ValidSelector::parse(QStringLiteral("Card.SharesColorWith Sacrificed"));
    ASSERT_TRUE(selector.isSupported());

    rules::CardFacts card;
    card.colorsKnown = true;
    card.colors = {QStringLiteral("Black")};
    // Nothing filled yet: unknown, never a firm answer.
    EXPECT_EQ(selector.matches(card), rules::Match::Unknown);

    card.mutableCold().sacrificedRef.colors.known = true;
    card.mutableCold().sacrificedRef.colors.colors = {QStringLiteral("Black"), QStringLiteral("Red")};
    EXPECT_EQ(selector.matches(card), rules::Match::Yes);

    card.mutableCold().sacrificedRef.colors.colors = {QStringLiteral("Green")};
    EXPECT_EQ(selector.matches(card), rules::Match::No);

    // A colourless sacrificed card shares no colour with anything.
    card.mutableCold().sacrificedRef.colors.colors.clear();
    EXPECT_EQ(selector.matches(card), rules::Match::No);
}
