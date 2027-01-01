/** @file keyword_damage_guard_test.cpp
 *  @brief #4404: damage paths read Lifelink and Deathtouch through effectsupport::keywordDamageOf instead of
 *         matching the keyword text themselves. The guard scans the server game sources for direct keyword text
 *         reads and allowlists only the shared helper and the keyword mapping table.
 *  @ingroup Tests
 */

#include "game/effect_support_counter_mill.h"

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QMap>
#include <QRegularExpression>
#include <QStringList>
#include <gtest/gtest.h>
#include <libcockatrice/rng/rng_abstract.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

namespace
{
QString repoRoot()
{
#ifdef COCKATRICE_SOURCE_DIR
    return QString::fromUtf8(COCKATRICE_SOURCE_DIR); // set by CMake: independent of the working directory
#else
    QDir dir = QFileInfo(QString::fromUtf8(__FILE__)).absoluteDir(); // tests/movecard_tests
    dir.cdUp();
    dir.cdUp();
    return dir.absolutePath();
#endif
}
} // namespace

TEST(KeywordDamageGuardTest, HelperReadsAllDamageKeywordsAndCostedForms)
{
    const effectsupport::KeywordDamage all = effectsupport::keywordDamageOf(
        {QStringLiteral("Lifelink"), QStringLiteral("Deathtouch"), QStringLiteral("Infect"), QStringLiteral("Wither")});
    EXPECT_TRUE(all.lifelink);
    EXPECT_TRUE(all.deathtouch);
    EXPECT_TRUE(all.minusCounters);
    EXPECT_TRUE(all.poison);
    EXPECT_FALSE(all.protection);

    const effectsupport::KeywordDamage lifelink = effectsupport::keywordDamageOf({QStringLiteral("Lifelink:2")});
    EXPECT_TRUE(lifelink.lifelink);
    EXPECT_FALSE(lifelink.deathtouch);
    EXPECT_FALSE(lifelink.minusCounters);
    EXPECT_FALSE(lifelink.poison);

    const effectsupport::KeywordDamage protection =
        effectsupport::keywordDamageOf({QStringLiteral("Protection from red")});
    EXPECT_TRUE(protection.protection);
    EXPECT_FALSE(protection.lifelink);
    EXPECT_FALSE(protection.deathtouch);

    const effectsupport::KeywordDamage plain = effectsupport::keywordDamageOf({QStringLiteral("Flying")});
    EXPECT_FALSE(plain.lifelink);
    EXPECT_FALSE(plain.deathtouch);
    EXPECT_FALSE(plain.minusCounters);
    EXPECT_FALSE(plain.poison);
    EXPECT_FALSE(plain.protection);
}

TEST(KeywordDamageGuardTest, DamagePathsReadKeywordTextOnlyThroughHelper)
{
    // #4404: a damage path asks effectsupport::keywordDamageOf what a source's keywords do. Only the helper itself and
    // the keyword-name mapping table may spell the keyword text out in the server game sources.
    const QMap<QString, int> allowed = {
        {QStringLiteral("effect_support_counter_mill.cpp"), 2}, // effectsupport::keywordDamageOf itself
        {QStringLiteral("server_keyword_statics.cpp"), 2},      // mapping table, not a damage check
    };
    const QString game =
        QDir(repoRoot()).filePath(QStringLiteral("libcockatrice_network/libcockatrice/network/server/remote/game"));
    static const QRegularExpression direct(QStringLiteral("\"(?:Lifelink|Deathtouch)(?::[^\"]*)?\""));
    QMap<QString, int> found;
    QStringList hits;
    int scanned = 0;
    QDirIterator it(game, {QStringLiteral("*.cpp"), QStringLiteral("*.h")}, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        QFile file(it.next());
        ASSERT_TRUE(file.open(QIODevice::ReadOnly)) << file.fileName().toStdString();
        const QString name = QFileInfo(file.fileName()).fileName();
        ++scanned;
        const QStringList lines = QString::fromUtf8(file.readAll()).split(QLatin1Char('\n'));
        for (int i = 0; i < lines.size(); ++i) {
            const QString trimmed = lines[i].trimmed();
            if (trimmed.startsWith(QLatin1String("//")) || trimmed.startsWith(QLatin1Char('*')) ||
                trimmed.startsWith(QLatin1String("/*"))) {
                continue;
            }
            if (direct.match(lines[i]).hasMatch()) {
                ++found[name];
                hits << QStringLiteral("%1:%2|%3").arg(name).arg(i + 1).arg(trimmed);
            }
        }
    }
    EXPECT_GT(scanned, 100) << "the source scan found no server game files; the source root is wrong";

    QStringList wrong;
    for (auto it = found.cbegin(); it != found.cend(); ++it) {
        const int expected = allowed.value(it.key(), 0);
        if (it.value() != expected) {
            wrong << QStringLiteral("%1: %2 direct Lifelink/Deathtouch keyword text read(s), expected %3")
                         .arg(it.key())
                         .arg(it.value())
                         .arg(expected);
        }
    }
    for (auto it = allowed.cbegin(); it != allowed.cend(); ++it) {
        if (!found.contains(it.key())) {
            wrong << QStringLiteral("%1: listed as an exception but reads no keyword text now").arg(it.key());
        }
    }
    EXPECT_TRUE(wrong.isEmpty()) << wrong.join(QLatin1Char('\n')).toStdString() << "\nreads:\n"
                                 << hits.join(QLatin1Char('\n')).toStdString();
}

// #4840: a step that deals damage names its source and controller to DamageDone triggers. DamagePlanner::appendDamage
// does both, so it is the only place that may mark a step as damage.
TEST(KeywordDamageGuardTest, OnlyAppendDamageMarksAStepAsDamage)
{
    const QString game =
        QDir(repoRoot()).filePath(QStringLiteral("libcockatrice_network/libcockatrice/network/server/remote/game"));
    static const QRegularExpression marks(QStringLiteral("\\bdealsDamage\\s*=(?!\\s*false|=)"));
    QStringList hits;
    QString planner;
    QDirIterator it(game, {QStringLiteral("*.cpp"), QStringLiteral("*.h")}, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        QFile file(it.next());
        ASSERT_TRUE(file.open(QIODevice::ReadOnly)) << file.fileName().toStdString();
        const QString text = QString::fromUtf8(file.readAll());
        const QString name = QFileInfo(file.fileName()).fileName();
        for (auto match = marks.globalMatch(text); match.hasNext(); match.next()) {
            hits << name;
        }
        if (name == QLatin1String("damage_planner.cpp")) {
            planner = text;
        }
    }
    EXPECT_EQ(hits, QStringList{QStringLiteral("damage_planner.cpp")})
        << "append damage steps with DamagePlanner::appendDamage: " << hits.join(QStringLiteral(", ")).toStdString();
    const int from = planner.indexOf(QLatin1String("void DamagePlanner::appendDamage(Step step)"));
    ASSERT_GE(from, 0);
    const QString body = planner.mid(from, planner.indexOf(QLatin1String("\n}"), from) - from);
    EXPECT_TRUE(body.contains(QLatin1String("dealsDamage = true;")));
    EXPECT_TRUE(body.contains(QLatin1String("nameEventSource(step);")));
}
