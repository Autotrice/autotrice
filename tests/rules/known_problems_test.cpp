// Checks the still-manual and known-problems tables against a real Forge cardsfolder.
// Skipped unless FORGE_CARDSFOLDER points at forge-gui/res/cardsfolder, like forge_coverage_test.
//  - every card name in the tables must still exist there, so a rename fails here;
//  - no sentence may share a run of 6 or more words with that card's Forge script (description lines included).

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QRegularExpression>
#include <QSet>
#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/keyword_automation.h>

using namespace rules;

namespace
{

QStringList words(const QString &text)
{
    QString t = text.toLower();
    t.replace(QRegularExpression(QStringLiteral("[^a-z0-9']+")), QStringLiteral(" "));
    return t.split(QLatin1Char(' '), Qt::SkipEmptyParts);
}

bool sharesRun(const QStringList &sentence, const QStringList &source, int run)
{
    QSet<QString> grams;
    for (qsizetype i = 0; i + run <= source.size(); ++i) {
        grams.insert(source.mid(i, run).join(QLatin1Char(' ')));
    }
    for (qsizetype i = 0; i + run <= sentence.size(); ++i) {
        if (grams.contains(sentence.mid(i, run).join(QLatin1Char(' ')))) {
            return true;
        }
    }
    return false;
}

QString scriptTextFor(const QString &folder, const QString &name)
{
    QString base = name.toLower();
    base.remove(QRegularExpression(QStringLiteral("[,']")));
    base.replace(QLatin1Char(' '), QLatin1Char('_'));
    // A double-faced or flip card lives in one file named after both faces, so match on the front-face prefix.
    QString text;
    QDirIterator it(folder, {base + QStringLiteral("*.txt")}, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        QFile f(it.next());
        if (f.open(QIODevice::ReadOnly | QIODevice::Text)) {
            text += QString::fromUtf8(f.readAll()) + QLatin1Char('\n');
        }
    }
    return text;
}

struct Row
{
    QString name; ///< Empty for a keyword-wide row.
    QString sentence;
};

QList<Row> allRows()
{
    QList<Row> rows;
    for (const KnownProblem &p : knownProblems()) {
        rows.append({p.faceName, knownProblemSentence(p)});
    }
    for (const StillManualNote &n : stillManualNotes()) {
        rows.append({n.faceName, n.sentence});
    }
    return rows;
}

} // namespace

TEST(KnownProblemsData, EveryNamedCardStillExistsInTheCardData)
{
    const QString folder = qEnvironmentVariable("FORGE_CARDSFOLDER");
    if (folder.isEmpty()) {
        GTEST_SKIP() << "set FORGE_CARDSFOLDER to a Forge cardsfolder to check the table names";
    }
    CardScriptLibrary library;
    ASSERT_GT(library.index(folder), 0);
    for (const Row &row : allRows()) {
        if (row.name.isEmpty()) {
            continue;
        }
        EXPECT_TRUE(bool(library.find(row.name))) << "no card named \"" << row.name.toStdString() << "\" in the card data";
    }
}

TEST(KnownProblemsData, NoSentenceSharesSixWordsWithTheForgeScript)
{
    const QString folder = qEnvironmentVariable("FORGE_CARDSFOLDER");
    if (folder.isEmpty()) {
        GTEST_SKIP() << "set FORGE_CARDSFOLDER to a Forge cardsfolder to run the overlap check";
    }
    for (const Row &row : allRows()) {
        if (row.name.isEmpty()) {
            continue;
        }
        const QString script = scriptTextFor(folder, row.name);
        ASSERT_FALSE(script.isEmpty()) << "no script file found for \"" << row.name.toStdString() << "\"";
        EXPECT_FALSE(sharesRun(words(row.sentence), words(script), 6))
            << "sentence for \"" << row.name.toStdString() << "\" shares 6 words with its script";
    }
}

TEST(KnownProblemsData, OverlapCheckSeesARepeatedRun)
{
    EXPECT_TRUE(sharesRun(words("a b c d e f g"), words("x a b c d e f y"), 6));
    EXPECT_FALSE(sharesRun(words("a b c d e"), words("a b c d e"), 6));
}
