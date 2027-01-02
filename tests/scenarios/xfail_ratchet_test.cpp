/** @file
 *  @brief Ratchet on the known failures in tests/scenarios/found: the number of "xfail" scenarios in each category may
 *  not go above tests/scenarios/xfail_baseline.txt. Needs no card scripts, so it never skips.
 */

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMap>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QTextStream>
#include <gtest/gtest.h>

namespace
{

using Counts = QMap<QString, int>;

const QString SCENARIO_DIR = QStringLiteral(COCKATRICE_SOURCE_DIR "/tests/scenarios");

/// An xfail's category: the class the sim writes after its 8-hex id ("da8a4493 support_mismatch (...)"), and "other"
/// for a hand-written one ("#<issue> ...").
QString categoryOf(const QString &xfail)
{
    static const QRegularExpression generated("^[0-9a-f]{8} (support_mismatch|undo_mismatch|invariant)\\b");
    const auto match = generated.match(xfail);
    return match.hasMatch() ? match.captured(1).replace('_', '-') : QStringLiteral("other");
}

/// xfails per category over every *.json below @p dir (a file holds one scenario or an array of them).
Counts countXfails(const QString &dir)
{
    Counts counts;
    QDirIterator files(dir, {"*.json"}, QDir::Files, QDirIterator::Subdirectories);
    while (files.hasNext()) {
        QFile file(files.next());
        EXPECT_TRUE(file.open(QIODevice::ReadOnly)) << file.fileName().toStdString();
        QJsonParseError error;
        const QJsonDocument doc = QJsonDocument::fromJson(file.readAll(), &error);
        EXPECT_EQ(error.error, QJsonParseError::NoError) << file.fileName().toStdString();
        const QJsonArray scenarios = doc.isArray() ? doc.array() : QJsonArray{doc.object()};
        for (const QJsonValue &scenario : scenarios) {
            const QString xfail = scenario.toObject().value("xfail").toString();
            if (!xfail.isEmpty()) {
                ++counts[categoryOf(xfail)];
            }
        }
    }
    return counts;
}

/// "category count" lines; '#' starts a comment line.
Counts readBaseline()
{
    Counts baseline;
    QFile file(SCENARIO_DIR + "/xfail_baseline.txt");
    EXPECT_TRUE(file.open(QIODevice::ReadOnly | QIODevice::Text)) << file.fileName().toStdString();
    QTextStream in(&file);
    while (!in.atEnd()) {
        const QString line = in.readLine().trimmed();
        if (line.isEmpty() || line.startsWith('#')) {
            continue;
        }
        const QStringList parts = line.split(' ');
        bool ok = false;
        const int count = parts.value(1).toInt(&ok);
        EXPECT_TRUE(parts.size() == 2 && ok) << "bad baseline line: " << line.toStdString();
        baseline.insert(parts.value(0), count);
    }
    return baseline;
}

/// One line per category above its baseline; a category the baseline lacks allows none.
QStringList aboveBaseline(const Counts &counts, const Counts &baseline)
{
    QStringList failures;
    for (auto it = counts.cbegin(); it != counts.cend(); ++it) {
        if (it.value() > baseline.value(it.key())) {
            failures
                << QString("%1: %2 xfails, baseline %3").arg(it.key()).arg(it.value()).arg(baseline.value(it.key()));
        }
    }
    return failures;
}

TEST(XfailRatchet, FoundScenariosAreWithinTheBaseline)
{
    const Counts counts = countXfails(SCENARIO_DIR + "/found");
    ASSERT_FALSE(counts.isEmpty()) << "no xfail found: is the folder still " << SCENARIO_DIR.toStdString() << "?";
    EXPECT_EQ(aboveBaseline(counts, readBaseline()).join("; ").toStdString(), "")
        << "fix the bug instead of adding an xfail repro";
}

/// invariant and undo-mismatch never go up: raising their baseline line past these numbers fails too.
TEST(XfailRatchet, InvariantAndUndoMismatchBaselinesNeverGoUp)
{
    const Counts baseline = readBaseline();
    EXPECT_LE(baseline.value("invariant"), 15);
    EXPECT_LE(baseline.value("undo-mismatch"), 0);
}

TEST(XfailRatchet, OneMoreInvariantXfailFails)
{
    QTemporaryDir copy;
    ASSERT_TRUE(copy.isValid());
    const QDir found(SCENARIO_DIR + "/found");
    for (const QString &name : found.entryList({"*.json"}, QDir::Files)) {
        ASSERT_TRUE(QFile::copy(found.filePath(name), copy.filePath(name))) << name.toStdString();
    }
    const Counts before = countXfails(copy.path());
    ASSERT_EQ(before, countXfails(found.path()));

    QFile extra(copy.filePath("extra-invariant.json"));
    ASSERT_TRUE(extra.open(QIODevice::WriteOnly));
    extra.write(R"({"xfail": "0123abcd invariant:2 (Extra): card conservation"})");
    extra.close();

    const Counts after = countXfails(copy.path());
    EXPECT_EQ(after.value("invariant"), before.value("invariant") + 1);

    EXPECT_EQ(aboveBaseline(after, before).size(), 1);
}

} // namespace
