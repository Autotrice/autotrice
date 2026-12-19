/** @file commander_party_test.cpp
 *  @brief Tests for the Commander Party ruleset catalog: it parses, and every ruleset is usable.
 *  @ingroup Tests
 */

#include <QSet>
#include <QString>
#include <algorithm>
#include <gtest/gtest.h>
#include <libcockatrice/rules/commander_party.h>

namespace
{

using rules::party::PartyRulesetDef;

TEST(CommanderPartyCatalog, CatalogIsNotEmpty)
{
    EXPECT_FALSE(rules::party::rulesets().isEmpty());
}

TEST(CommanderPartyCatalog, IdsAreUniqueAndFindable)
{
    QSet<QString> ids;
    for (const PartyRulesetDef &ruleset : rules::party::rulesets()) {
        EXPECT_FALSE(ruleset.id.isEmpty());
        EXPECT_FALSE(ids.contains(ruleset.id)) << qPrintable(ruleset.id);
        ids.insert(ruleset.id);
        EXPECT_EQ(rules::party::findRuleset(ruleset.id), &ruleset) << qPrintable(ruleset.id);
    }
    EXPECT_EQ(rules::party::findRuleset(QStringLiteral("no-such-party")), nullptr);
    EXPECT_EQ(rules::party::rulesetIds().size(), rules::party::rulesets().size());
}

TEST(CommanderPartyCatalog, EveryRulesetIsUsable)
{
    for (const PartyRulesetDef &ruleset : rules::party::rulesets()) {
        EXPECT_FALSE(ruleset.name.isEmpty()) << qPrintable(ruleset.id);
        EXPECT_FALSE(ruleset.setCode.isEmpty()) << qPrintable(ruleset.id);
        EXPECT_FALSE(ruleset.summary.isEmpty()) << qPrintable(ruleset.id);
        // Something to render or track, never an empty entry.
        EXPECT_TRUE(!ruleset.cards.isEmpty() || !ruleset.spaces.isEmpty() || !ruleset.counters.isEmpty() ||
                    !ruleset.statuses.isEmpty())
            << qPrintable(ruleset.id);

        if (!ruleset.spaces.isEmpty()) {
            EXPECT_GE(ruleset.startIndex, 0) << qPrintable(ruleset.id);
            EXPECT_LT(ruleset.startIndex, ruleset.spaces.size()) << qPrintable(ruleset.id);
        }

        QSet<QString> cardIds;
        for (const auto &card : ruleset.cards) {
            EXPECT_FALSE(card.id.isEmpty()) << qPrintable(ruleset.id);
            EXPECT_FALSE(cardIds.contains(card.id)) << qPrintable(card.id);
            cardIds.insert(card.id);
            EXPECT_FALSE(card.name.isEmpty()) << qPrintable(card.id);
            EXPECT_FALSE(card.text.isEmpty()) << qPrintable(card.id);
        }

        QSet<QString> counterKeys;
        for (const auto &counter : ruleset.counters) {
            EXPECT_FALSE(counterKeys.contains(counter.key)) << qPrintable(counter.key);
            counterKeys.insert(counter.key);
            EXPECT_LE(counter.min, counter.initial) << qPrintable(counter.key);
            EXPECT_LE(counter.initial, counter.max) << qPrintable(counter.key);
        }
        // A counter that is taken into a player's pool names a per-player counter.
        for (const auto &counter : ruleset.counters) {
            if (!counter.movesTo.isEmpty()) {
                const bool found =
                    std::any_of(ruleset.counters.cbegin(), ruleset.counters.cend(),
                                [&](const auto &other) { return other.key == counter.movesTo && other.perPlayer; });
                EXPECT_TRUE(found) << qPrintable(counter.key) << " -> " << qPrintable(counter.movesTo);
            }
        }

        QSet<QString> statusIds;
        for (const auto &status : ruleset.statuses) {
            EXPECT_FALSE(statusIds.contains(status.id)) << qPrintable(status.id);
            statusIds.insert(status.id);
            EXPECT_FALSE(status.label.isEmpty()) << qPrintable(status.id);
        }
    }
}

} // namespace
