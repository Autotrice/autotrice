/** @file keyword_status_test.cpp
 *  @brief Truthful card status: keyword gaps and still-manual notes lower AUTOMATED to PARTIAL (status text only).
 *  @ingroup Tests
 */

#include "game/server_rules_capabilities.h"

#include <gtest/gtest.h>
#include <libcockatrice/protocol/pb/response_card_support.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/keyword_automation.h>
#include <libcockatrice/rules/script_support.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

struct Result
{
    bool ok = false;
    Response_CardSupport out;
    QStringList reasons() const
    {
        QStringList r;
        for (const auto &s : out.reasons()) {
            r << QString::fromStdString(s);
        }
        return r;
    }
    bool hasReason(const QString &needle) const
    {
        for (const QString &r : reasons()) {
            if (r.contains(needle)) {
                return true;
            }
        }
        return false;
    }
    QString summary() const
    {
        return QString::fromStdString(out.summary());
    }
};

class KeywordStatusTest : public ::testing::Test
{
protected:
    void SetUp() override
    {
        library.addScript("squire", "Name:Test Squire\nManaCost:2 W\nTypes:Creature Human\nPT:1/1\nK:Echo\n");
        library.addScript("stinger", "Name:Test Stinger\nManaCost:2\nTypes:Creature Insect\nPT:1/1\nK:Flying\nK:Infect\n");
        library.addScript("rograkh", "Name:Test Rograkh\nManaCost:R\nTypes:Creature Kobold\nPT:0/1\nK:First Strike\nK:Partner\n");
        library.addScript("glorp", "Name:Test Glorp\nManaCost:1\nTypes:Creature Thing\nPT:1/1\nK:Glorp\n");
        library.addScript("flyer", "Name:Test Flyer\nManaCost:1\nTypes:Creature Bird\nPT:1/1\nK:Flying\nK:Vigilance\n");
        library.addScript("martyr", "Name:Martyr of Sands\nManaCost:W\nTypes:Creature Human Cleric\nPT:1/1\n");
        library.addScript("wither", "Name:Test Wither\nManaCost:1\nTypes:Creature Thing\nPT:1/1\nK:Wither\n");
        library.addScript("bushi", "Name:Test Bushi\nManaCost:1\nTypes:Creature Human\nPT:1/1\nK:Flying\n"
                                   "ALTERNATE\nName:Test Kenzo\nManaCost:no cost\nTypes:Creature Human\nPT:2/2\nK:Echo\n");
    }
    Result query(const char *card, const QString &face = QString())
    {
        Result r;
        r.ok = serverrules::describeCardSupport(&library, QString::fromLatin1(card), face, r.out);
        return r;
    }
    rules::CardScriptLibrary library;
};

} // namespace

TEST_F(KeywordStatusTest, EchoOnlyCardIsPartialButStillFullyAutomatedForSba)
{
    const Result r = query("Test Squire");
    ASSERT_TRUE(r.ok);
    EXPECT_EQ(r.out.status(), Response_CardSupport::PARTIAL);
    EXPECT_TRUE(r.hasReason(QStringLiteral("Echo is not automated")));
    EXPECT_TRUE(r.summary().contains(QStringLiteral("play Echo by hand"))) << qPrintable(r.summary());
    const auto lookup = library.find(QStringLiteral("Test Squire"));
    ASSERT_TRUE(lookup);
    EXPECT_TRUE(serverrules::faceFullyAutomated(lookup.script->faces[0]));
}

TEST_F(KeywordStatusTest, InfectIsReadAndOnlyTheKnownProblemRemains)
{
    const Result r = query("Test Stinger");
    EXPECT_EQ(r.out.status(), Response_CardSupport::PARTIAL);
    EXPECT_EQ(r.out.reasons_size(), 1); // Infect is read now; only the known problem for the keyword is left
    EXPECT_TRUE(r.hasReason(QStringLiteral("Known problem, see issue #2915: ")));
}

TEST_F(KeywordStatusTest, DeckOnlyKeywordIsIgnored)
{
    EXPECT_EQ(query("Test Rograkh").out.status(), Response_CardSupport::AUTOMATED);
    EXPECT_EQ(query("Test Flyer").out.status(), Response_CardSupport::AUTOMATED);
}

TEST_F(KeywordStatusTest, GapsAreCountedPerFace)
{
    EXPECT_EQ(query("Test Bushi", QStringLiteral("Test Bushi")).out.status(), Response_CardSupport::AUTOMATED);
    const Result back = query("Test Bushi", QStringLiteral("Test Kenzo"));
    EXPECT_EQ(back.out.status(), Response_CardSupport::PARTIAL);
    EXPECT_TRUE(back.hasReason(QStringLiteral("Echo")));
}

TEST_F(KeywordStatusTest, UnknownKeywordIsPartial)
{
    const Result r = query("Test Glorp");
    EXPECT_EQ(r.out.status(), Response_CardSupport::PARTIAL);
    EXPECT_TRUE(r.hasReason(QStringLiteral("Glorp is not automated")));
}

TEST_F(KeywordStatusTest, StillManualTableShipsEmptyAndTakesAParameter)
{
    EXPECT_TRUE(rules::stillManualNotes().isEmpty());
    const auto lookup = library.find(QStringLiteral("Test Flyer"));
    ASSERT_TRUE(lookup);
    const rules::CardFace &face = lookup.script->faces[0];
    const rules::FaceSupport support = rules::checkSupport(face);
    EXPECT_TRUE(rules::keywordGaps(face, support).isEmpty());
    const QList<rules::StillManualNote> notes = {{QStringLiteral("Test Flyer"), QStringLiteral("Do the thing by hand.")},
                                                 {QStringLiteral("Other"), QStringLiteral("Not this card.")}};
    const auto gaps = rules::keywordGaps(face, support, notes);
    ASSERT_EQ(gaps.size(), 1);
    EXPECT_EQ(gaps[0].code, QStringLiteral("manual:note"));
    EXPECT_EQ(gaps[0].sentence, QStringLiteral("Do the thing by hand."));
    const auto other = library.find(QStringLiteral("Test Squire"));
    EXPECT_EQ(rules::keywordGaps(other.script->faces[0], rules::checkSupport(other.script->faces[0]), notes).size(), 1);
    EXPECT_EQ(rules::keywordGaps(other.script->faces[0], rules::checkSupport(other.script->faces[0]), notes)[0].code,
              QStringLiteral("manual:keyword"));
}

TEST_F(KeywordStatusTest, KnownProblemCardIsPartialWithIssueSentenceButStillFullyAutomated)
{
    const Result r = query("Martyr of Sands");
    ASSERT_TRUE(r.ok);
    EXPECT_EQ(r.out.status(), Response_CardSupport::PARTIAL);
    EXPECT_TRUE(r.hasReason(QStringLiteral("Known problem, see issue #2919: reveal the cards and sacrifice it by hand.")));
    EXPECT_TRUE(r.summary().contains(QStringLiteral("Known problem, see issue #2919: reveal the cards and sacrifice it by hand."))) << qPrintable(r.summary());
    EXPECT_FALSE(r.summary().contains(QStringLiteral("play  by hand"))) << qPrintable(r.summary());
    const auto lookup = library.find(QStringLiteral("Martyr of Sands"));
    ASSERT_TRUE(lookup);
    EXPECT_TRUE(serverrules::faceFullyAutomated(lookup.script->faces[0]));
}

TEST_F(KeywordStatusTest, KnownProblemKeywordRowReachesWither)
{
    const Result r = query("Test Wither");
    EXPECT_EQ(r.out.status(), Response_CardSupport::PARTIAL);
    EXPECT_TRUE(r.hasReason(QStringLiteral("Known problem, see issue #2915: ")));
}

TEST_F(KeywordStatusTest, FirebendingKnownProblemSaysAddTheManaByHand)
{
    library.addScript("firebender", "Name:Test Firebender\nManaCost:1 R\nTypes:Creature Human\nPT:1/1\nK:Firebending:1\n");
    const Result r = query("Test Firebender");
    EXPECT_EQ(r.out.status(), Response_CardSupport::PARTIAL);
    EXPECT_TRUE(r.hasReason(QStringLiteral("Known problem, see issue #2925: add the mana by hand.")));
    const QString fbSummary = r.summary();
    EXPECT_TRUE(fbSummary.contains(QStringLiteral("Known problem, see issue #2925: add the mana by hand.")));
    EXPECT_FALSE(fbSummary.contains(QStringLiteral("play Firebending by hand")));
    EXPECT_EQ(fbSummary.count(QStringLiteral("#2925")), 1);
}

TEST_F(KeywordStatusTest, UnlistedCardIsUnchangedByKnownProblems)
{
    EXPECT_EQ(query("Test Flyer").out.status(), Response_CardSupport::AUTOMATED);
    EXPECT_FALSE(query("Test Flyer").hasReason(QStringLiteral("Known problem")));
    const auto lookup = library.find(QStringLiteral("Test Flyer"));
    ASSERT_TRUE(lookup);
    const rules::CardFace &face = lookup.script->faces[0];
    EXPECT_TRUE(rules::knownProblemGaps(face, rules::checkSupport(face)).isEmpty());
}

TEST_F(KeywordStatusTest, KnownProblemTableHasOnlyTheListedIssues)
{
    QSet<int> issues;
    for (const rules::KnownProblem &p : rules::knownProblems()) {
        EXPECT_NE(p.faceName.isEmpty(), p.keywordFamily.isEmpty());
        issues.insert(p.issue);
    }
    EXPECT_EQ(issues, (QSet<int>{2915, 2917, 2918, 2919, 2925}));
}
