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
        // Glorp is no real keyword: the server will never run it, so these tests don't go out of date.
        library.addScript("squire", "Name:Test Squire\nManaCost:2 W\nTypes:Creature Human\nPT:1/1\nK:Glorp\n");
        library.addScript("stinger",
                          "Name:Test Stinger\nManaCost:2\nTypes:Creature Insect\nPT:1/1\nK:Flying\nK:Infect\n");
        library.addScript("rograkh",
                          "Name:Test Rograkh\nManaCost:R\nTypes:Creature Kobold\nPT:0/1\nK:First Strike\nK:Partner\n");
        library.addScript("glorp", "Name:Test Glorp\nManaCost:1\nTypes:Creature Thing\nPT:1/1\nK:Glorp\n");
        library.addScript("flyer", "Name:Test Flyer\nManaCost:1\nTypes:Creature Bird\nPT:1/1\nK:Flying\nK:Vigilance\n");
        library.addScript("martyr", "Name:Martyr of Sands\nManaCost:W\nTypes:Creature Human Cleric\nPT:1/1\n");
        library.addScript("wither", "Name:Test Wither\nManaCost:1\nTypes:Creature Thing\nPT:1/1\nK:Wither\n");
        library.addScript("bushi",
                          "Name:Test Bushi\nManaCost:1\nTypes:Creature Human\nPT:1/1\nK:Flying\n"
                          "ALTERNATE\nName:Test Kenzo\nManaCost:no cost\nTypes:Creature Human\nPT:2/2\nK:Glorp\n");
        library.addScript("grant_manual",
                          "Name:Test Granted Manual\nManaCost:2\nTypes:Enchantment\n"
                          "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddKeyword$ Afterlife:1\n");
    }
    Result query(const char *card, const QString &face = QString())
    {
        Result r;
        r.ok = serverrules::describeCardSupport(&library, QString::fromLatin1(card), face, r.out);
        return r;
    }
    rules::CardScriptLibrary library;
};

/// The parsed face of a creature with the one keyword line @p line, and the SVars some keywords read.
rules::CardFace keywordFace(const char *line)
{
    return rules::CardScript::parse(QStringLiteral("Name:Test Keyword\nManaCost:1 R\nTypes:Creature Human\nPT:2/2\n"
                                                   "K:%1\nSVar:X:Count$xPaid\nSVar:TestSvar:DB$ Draw | NumCards$ 1\n"
                                                   "SVar:TrigNotTribute:DB$ Draw | NumCards$ 1\n")
                                        .arg(QString::fromLatin1(line)))
        .faces.value(0);
}

} // namespace

TEST_F(KeywordStatusTest, ManualKeywordIsPartialButStillFullyAutomatedForSba)
{
    const Result r = query("Test Squire");
    ASSERT_TRUE(r.ok);
    EXPECT_EQ(r.out.status(), Response_CardSupport::PARTIAL);
    EXPECT_TRUE(r.hasReason(QStringLiteral("Glorp is not automated")));
    EXPECT_TRUE(r.summary().contains(QStringLiteral("play Glorp by hand"))) << qPrintable(r.summary());
    const auto lookup = library.find(QStringLiteral("Test Squire"));
    ASSERT_TRUE(lookup);
    EXPECT_TRUE(serverrules::faceFullyAutomated(lookup.script->faces[0]));
}

TEST_F(KeywordStatusTest, InfectAndWitherAreAutomated)
{
    EXPECT_EQ(query("Test Stinger").out.status(), Response_CardSupport::AUTOMATED);
    EXPECT_EQ(query("Test Wither").out.status(), Response_CardSupport::AUTOMATED);
}

TEST_F(KeywordStatusTest, DeckOnlyKeywordIsIgnored)
{
    EXPECT_EQ(query("Test Rograkh").out.status(), Response_CardSupport::AUTOMATED);
    EXPECT_EQ(query("Test Flyer").out.status(), Response_CardSupport::AUTOMATED);
}

TEST_F(KeywordStatusTest, ManualGrantedKeywordLowersStatusButLeavesSbaTrust)
{
    const Result r = query("Test Granted Manual");
    ASSERT_TRUE(r.ok);
    EXPECT_EQ(r.out.status(), Response_CardSupport::PARTIAL);
    EXPECT_TRUE(r.hasReason(QStringLiteral("granted-kw-manual:Afterlife"))) << qPrintable(r.reasons().join("; "));
    const auto lookup = library.find(QStringLiteral("Test Granted Manual"));
    ASSERT_TRUE(lookup);
    EXPECT_TRUE(serverrules::faceFullyAutomated(lookup.script->faces[0]));
}

TEST_F(KeywordStatusTest, GapsAreCountedPerFace)
{
    EXPECT_EQ(query("Test Bushi", QStringLiteral("Test Bushi")).out.status(), Response_CardSupport::AUTOMATED);
    const Result back = query("Test Bushi", QStringLiteral("Test Kenzo"));
    EXPECT_EQ(back.out.status(), Response_CardSupport::PARTIAL);
    EXPECT_TRUE(back.hasReason(QStringLiteral("Glorp")));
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
    const QList<rules::StillManualNote> notes = {
        {QStringLiteral("Test Flyer"), QStringLiteral("Do the thing by hand.")},
        {QStringLiteral("Other"), QStringLiteral("Not this card.")}};
    const auto gaps = rules::keywordGaps(face, support, notes);
    ASSERT_EQ(gaps.size(), 1);
    EXPECT_EQ(gaps[0].code, QStringLiteral("manual:note"));
    EXPECT_EQ(gaps[0].sentence, QStringLiteral("Do the thing by hand."));
    const auto other = library.find(QStringLiteral("Test Squire"));
    ASSERT_TRUE(other);
    const auto otherGaps =
        rules::keywordGaps(other.script->faces[0], rules::checkSupport(other.script->faces[0]), notes);
    ASSERT_EQ(otherGaps.size(), 1);
    EXPECT_EQ(otherGaps[0].code, QStringLiteral("manual:unknown"));
}

TEST_F(KeywordStatusTest, KnownProblemRowsMatchByCardAndByKeyword)
{
    const QList<rules::KnownProblem> problems = {
        {QStringLiteral("Martyr of Sands"), QString(), 101, QStringLiteral("do this by hand")},
        {QString(), QStringLiteral("Wither"), 102, QStringLiteral("do that by hand")}};
    const auto gapsOf = [&](const char *name) {
        const auto lookup = library.find(QString::fromLatin1(name));
        const rules::CardFace &face = lookup.script->faces[0];
        return rules::knownProblemGaps(face, rules::checkSupport(face), problems);
    };
    const auto card = gapsOf("Martyr of Sands");
    ASSERT_EQ(card.size(), 1);
    EXPECT_EQ(card[0].code, QStringLiteral("manual:known"));
    EXPECT_EQ(card[0].sentence, QStringLiteral("Known problem, see issue #101: do this by hand."));
    const auto keyword = gapsOf("Test Wither");
    ASSERT_EQ(keyword.size(), 1);
    EXPECT_EQ(keyword[0].sentence, QStringLiteral("Known problem, see issue #102: do that by hand."));
    EXPECT_TRUE(gapsOf("Test Flyer").isEmpty());
}

/// A keyword the support check reads without a reason is one the server runs. Listing it as Manual or Partly tells the
/// player to do it a second time, so the table must not.
TEST(KeywordTable, NoByHandRowNamesAKeywordTheServerReads)
{
    const char *const forms[] = {"",         ":1",        ":2",          ":X",        ":1 R",   ":1:1 R",
                                 ":1 R:2:2", ":Creature", ":Arcane:1 R", ":TestSvar", ":1 R:3", ":Sac<1/Creature>:3"};
    for (const rules::KeywordAutomation &row : rules::keywordAutomationTable()) {
        if (row.kind != rules::KeywordKind::Manual && row.kind != rules::KeywordKind::Partly) {
            continue;
        }
        EXPECT_FALSE(row.hint.isEmpty()) << row.family.toStdString();
        for (const char *form : forms) {
            const QString line = row.family + QString::fromLatin1(form);
            const rules::CardFace face = keywordFace(line.toUtf8().constData());
            for (const rules::KeywordSupport &read : rules::checkSupport(face).keywordLines) {
                EXPECT_FALSE(read.family == row.family && read.parsed)
                    << "the server reads K:" << line.toStdString() << ", but the table says it is done by hand";
            }
        }
    }
}

/// Read from the table, so a keyword the server learns to run leaves this test with its row.
TEST(KeywordTable, AManualRowTellsThePlayerWhatToDo)
{
    for (const rules::KeywordAutomation &row : rules::keywordAutomationTable()) {
        if (row.kind != rules::KeywordKind::Manual) {
            continue;
        }
        const rules::CardFace face = keywordFace(row.family.toUtf8().constData());
        bool told = false;
        for (const rules::KeywordGap &gap : rules::keywordGaps(face, rules::checkSupport(face))) {
            told = told || (gap.code == QLatin1String("manual:keyword") && gap.sentence.contains(row.hint));
        }
        EXPECT_TRUE(told) << row.family.toStdString();
    }
}

TEST(KeywordTable, KeywordsTheServerRunsHaveNoGap)
{
    const char *const lines[] = {
        "Aftermath",
        "All creatures able to block CARDNAME do so.",
        "AlternateAdditionalCost:Sac<1/Creature>:3",
        "Amplify:1",
        "Bargain",
        "Bestow:3 W",
        "Blitz:1 R",
        "Bloodthirst:1",
        "CARDNAME can only attack alone.",
        "CARDNAME can't attack alone.",
        "CARDNAME can't attack or block alone.",
        "CARDNAME can't attack or block.",
        "CARDNAME can't attack unless a black or green creature also attacks.",
        "CARDNAME can't attack unless a creature with greater power also attacks.",
        "CARDNAME can't attack unless at least two other creatures attack.",
        "CARDNAME can't block alone.",
        "CARDNAME can't block unless a creature with greater power also blocks.",
        "CARDNAME can't block unless at least two other creatures block.",
        "CARDNAME must be blocked if able.",
        "Champion:Creature",
        "Companion:YourStartingDeckContainsOnlyCreatures",
        "Compleated",
        "Dash:1 R",
        "Decayed",
        "Disturb:1 W",
        "Echo:1 R",
        "Embalm:3 W",
        "Emerge:5 U",
        "Encore:3 U",
        "Firebending:1",
        "Fortify:3",
        "Freerunning:1 B",
        "Graft:2",
        "Gravestorm",
        "Haunt:TestSvar",
        "Hideaway:4",
        "If CARDNAME is unblocked, you may have it assign its combat damage to a creature defending player controls.",
        "Impending:4:2 W",
        "Infect",
        "Level up:1",
        "MayFlashCost:2",
        "Modular:1",
        "More Than Meets the Eye:1 R",
        "MustBeBlockedByAll:Creature.withFlying",
        "Mutate:1 G",
        "Offspring:2",
        "Plot:1 R",
        "Prototype:1 R:2:2",
        "Ravenous",
        "Recover:1 B",
        "Reinforce:1:1 W",
        "Replicate:1 R",
        "Riot",
        "Scavenge:3 G",
        "Spectacle:1 B",
        "Splice:Arcane:1 R",
        "Split second",
        "Squad:2",
        "Storied",
        "Sunburst",
        "Surge:1 R",
        "Teamwork:2",
        "Transfigure:1 B",
        "Transmute:1 U",
        "Unleash",
        "Warp:1 R",
        "Web-slinging:1 W",
        "Wither",
        "You may assign CARDNAME's combat damage divided as you choose among defending player and/or any number of "
        "creatures they control.",
        "You may choose not to untap CARDNAME during your untap step.",
    };
    for (const char *line : lines) {
        const rules::CardFace face = keywordFace(line);
        const rules::FaceSupport support = rules::checkSupport(face);
        for (const rules::KeywordGap &gap :
             rules::keywordGaps(face, support) + rules::knownProblemGaps(face, support)) {
            ADD_FAILURE() << line << ": " << gap.sentence.toStdString();
        }
    }
}

/// With several opponents the controller picks which one decides, so a single Tribute line is fully automated.
TEST(KeywordTable, TributeIsAutomated)
{
    const rules::CardFace face = keywordFace("Tribute:2");
    EXPECT_TRUE(rules::keywordGaps(face, rules::checkSupport(face)).isEmpty());
}

/// The forms of those keywords that the server can't read are still reported.
TEST(KeywordTable, UnreadFormsAreStillReported)
{
    const char *const lines[] = {
        "AlternateAdditionalCost:1 R",
        "Blitz",
        "Echo:Z",
        "Encore:Discard<1/Card>",
        "Firebending:Y",
        "Freerunning:X U",
        "Impending:X:2 W",
        "MayFlashCost:Behold<1/Dragon>",
        "Prototype:1 R",
        "Splice:Arcane:Discard<1/Card>",
        "Squad:ExileFromGrave<1/Card>",
    };
    for (const char *line : lines) {
        const rules::CardFace face = keywordFace(line);
        const auto gaps = rules::keywordGaps(face, rules::checkSupport(face));
        ASSERT_EQ(gaps.size(), 1) << line;
        EXPECT_EQ(gaps[0].code, QStringLiteral("manual:unread")) << line;
    }
}

TEST_F(KeywordStatusTest, FirebendingIsAutomated)
{
    library.addScript("firebender",
                      "Name:Test Firebender\nManaCost:1 R\nTypes:Creature Human\nPT:1/1\nK:Firebending:1\n");
    EXPECT_EQ(query("Test Firebender").out.status(), Response_CardSupport::AUTOMATED);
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

TEST_F(KeywordStatusTest, KnownProblemRowsAreWellFormed)
{
    for (const rules::KnownProblem &p : rules::knownProblems()) {
        EXPECT_NE(p.faceName.isEmpty(), p.keywordFamily.isEmpty());
        EXPECT_GT(p.issue, 0);
        EXPECT_FALSE(p.action.isEmpty());
    }
}

TEST(KeywordDocsRows, TableOnlyFamiliesShowTableStatus)
{
    QHash<QString, int> lines;
    lines["Flying"] = 100;                // table row, no parser
    lines["Protection:Card.Red:Red"] = 5; // not in table by exact name, no space
    lines["Specialize"] = 3;              // has a parser row
    lines["Glorp"] = 2;                   // no row anywhere
    const QSet<QString> parser{"Specialize"};
    const auto rows = rules::tableOnlyRows(lines, parser);
    QStringList names;
    for (const auto &r : rows) {
        names << r.family;
    }
    EXPECT_TRUE(names.contains("Flying"));
    EXPECT_FALSE(names.contains("Specialize"));
    EXPECT_FALSE(names.contains("Glorp"));
    ASSERT_FALSE(rows.isEmpty());
    EXPECT_EQ(rows.first().family, QString("Flying"));
    EXPECT_EQ(rows.first().level, QString("Read"));
    EXPECT_EQ(rows.first().lines, 100);
}
