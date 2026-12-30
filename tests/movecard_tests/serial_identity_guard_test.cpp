/** @file serial_identity_guard_test.cpp
 *  @brief #4643: state that outlives a command names cards by Server_Card::getSerial(), never by address. A token is
 *         deleted when it leaves the battlefield, and a later card can reuse its address. The guard scans the server
 *         game sources for the three shapes that caused the bug: a card pointer kept in TextBoxSwap, an EffectStatic's
 *         sourceCard dereferenced in trigger offers, and an object address cast to an integer key.
 *  @ingroup Tests
 */

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QMap>
#include <QRegularExpression>
#include <QStringList>
#include <gtest/gtest.h>
#include <libcockatrice/rng/rng_abstract.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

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

const QString kGameDir = QStringLiteral("libcockatrice_network/libcockatrice/network/server/remote/game");

QString gameDir()
{
    return QDir(repoRoot()).filePath(kGameDir);
}

QString readFile(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        return {};
    }
    return QString::fromUtf8(file.readAll());
}

/// Each line of @p text with its comment part dropped, so prose about the old shape does not count.
QStringList codeLines(const QString &text)
{
    QStringList lines;
    for (QString line : text.split(QLatin1Char('\n'))) {
        const qsizetype comment = line.indexOf(QStringLiteral("//"));
        if (comment >= 0) {
            line.truncate(comment);
        }
        const QString trimmed = line.trimmed();
        if (trimmed.startsWith(QLatin1Char('*')) || trimmed.startsWith(QStringLiteral("/*"))) {
            continue;
        }
        lines.append(line);
    }
    return lines;
}

QStringList gameSources()
{
    QStringList files;
    QDirIterator it(gameDir(), QStringList() << QStringLiteral("*.cpp") << QStringLiteral("*.h"), QDir::Files,
                    QDirIterator::Subdirectories);
    while (it.hasNext()) {
        files.append(it.next());
    }
    files.sort();
    return files;
}

/// path|line for every code line of every game source matching @p pattern.
QMap<QString, QStringList> sitesOf(const QRegularExpression &pattern)
{
    QMap<QString, QStringList> sites;
    for (const QString &path : gameSources()) {
        const QString relative = QDir(gameDir()).relativeFilePath(path);
        const QStringList lines = codeLines(readFile(path));
        for (qsizetype i = 0; i < lines.size(); ++i) {
            if (pattern.match(lines.at(i)).hasMatch()) {
                sites[relative].append(QStringLiteral("%1:%2: %3").arg(relative).arg(i + 1).arg(lines.at(i).trimmed()));
            }
        }
    }
    return sites;
}

} // namespace

TEST(SerialIdentityGuard, ScansTheGameSources)
{
    EXPECT_GT(gameSources().size(), 50) << "scanned too few files under " << gameDir().toStdString();
}

// A swap outlives a token partner: it must not hold a pointer that can dangle.
TEST(SerialIdentityGuard, TextBoxSwapHoldsNoCardPointer)
{
    const QString text = readFile(QDir(gameDir()).filePath(QStringLiteral("server_text_box_swap.h")));
    ASSERT_FALSE(text.isEmpty());
    const QRegularExpression cardPointer(QStringLiteral("\\bServer_Card\\b"));
    for (const QString &line : codeLines(text)) {
        EXPECT_FALSE(cardPointer.match(line).hasMatch())
            << "TextBoxSwap names its permanents by serial, not by Server_Card pointer: " << line.toStdString();
    }
}

// An EffectStatic's sourceCard may be a deleted token by the time a trigger is offered: compare sourceSerial.
// The listed files dereference it only after finding it in a live zone, or for an exile link the game prunes when its
// source is deleted. Their counts may only go down.
TEST(SerialIdentityGuard, EffectStaticSourceCardIsNotDereferencedOutsideTheAllowlist)
{
    const QMap<QString, int> allowed = {
        {QStringLiteral("effects/play_handler.cpp"), 1},      // exiledWith entry: pruned with its source
        {QStringLiteral("effects/set_state_handler.cpp"), 1}, // after finding it in a live zone
        {QStringLiteral("effects/zone_handler.cpp"), 1},      // exile link, after finding it on a live table
        {QStringLiteral("server_game.cpp"), 1},               // addEffectStatic, while the source is still live
    };
    const auto sites = sitesOf(QRegularExpression(QStringLiteral("\\b(entry|link)\\.sourceCard->")));
    QStringList bad;
    for (auto it = sites.constBegin(); it != sites.constEnd(); ++it) {
        const int limit = allowed.value(it.key(), 0);
        if (it.value().size() > limit) {
            bad.append(it.value());
        }
    }
    EXPECT_TRUE(bad.isEmpty()) << "an EffectStatic's sourceCard dereferenced where it may be a deleted token (compare "
                                  "sourceSerial instead; an allowlisted file's count may only go down):\n"
                               << bad.join(QLatin1Char('\n')).toStdString();
}

// An object address as an integer key: a later card can reuse a deleted token's address. Use getSerial().
TEST(SerialIdentityGuard, NoObjectAddressIsCastToAnIntegerKey)
{
    const auto sites = sitesOf(QRegularExpression(QStringLiteral(
        "reinterpret_cast\\s*<\\s*(const\\s+)?(quintptr|qulonglong|quint64|qintptr|qint64|uintptr_t|std::"
        "uintptr_t|size_t|std::size_t|qsizetype|unsigned\\s+long\\s+long)\\s*>")));
    QStringList bad;
    for (const QStringList &list : sites) {
        bad.append(list);
    }
    EXPECT_TRUE(bad.isEmpty()) << "object addresses cast to integer keys (use Server_Card::getSerial()):\n"
                               << bad.join(QLatin1Char('\n')).toStdString();
}
