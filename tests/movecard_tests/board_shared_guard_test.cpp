/** @file board_shared_guard_test.cpp
 *  @brief #4654: by-value buildBoard() copies the whole board; callers that only read it use buildBoardShared().
 *         The count of by-value calls in server/remote/game may only go down.
 *  @ingroup Tests
 */

#include <QDirIterator>
#include <QFile>
#include <QRegularExpression>
#include <QString>
#include <QStringList>
#include <QTextStream>
#include <gtest/gtest.h>
#include <libcockatrice/rng/rng_abstract.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

#ifndef COCKATRICE_SOURCE_DIR
#define COCKATRICE_SOURCE_DIR "."
#endif

TEST(BoardSharedGuard, ByValueBuildBoardCallsOnlyShrink)
{
    // Callers that mutate their copy (or need a fresh board mid-command) keep the by-value form; lower this
    // number when one moves to buildBoardShared(), never raise it.
    constexpr int maxByValueCalls = 36;
    const QString root = QStringLiteral(COCKATRICE_SOURCE_DIR) +
                         QStringLiteral("/libcockatrice_network/libcockatrice/network/server/remote/game");
    const QRegularExpression call(QStringLiteral("(?<![\\w])buildBoard\\("));
    int found = 0;
    QStringList sites;
    QDirIterator it(root, {QStringLiteral("*.cpp"), QStringLiteral("*.h")}, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QString path = it.next();
        QFile file(path);
        ASSERT_TRUE(file.open(QIODevice::ReadOnly | QIODevice::Text)) << path.toStdString();
        QTextStream stream(&file);
        int lineNumber = 0;
        while (!stream.atEnd()) {
            const QString line = stream.readLine();
            ++lineNumber;
            const int comment = line.indexOf(QStringLiteral("//"));
            const QString code = (comment >= 0 ? line.left(comment) : line).trimmed();
            // The declaration and definition of buildBoard() itself are not callers.
            if (!code.contains(call) || code.startsWith(QStringLiteral("rules::BoardView buildBoard("))) {
                continue;
            }
            ++found;
            sites.append(QStringLiteral("%1:%2").arg(path.mid(root.size() + 1)).arg(lineNumber));
        }
    }
    EXPECT_LE(found, maxByValueCalls) << "by-value buildBoard() calls rose; use buildBoardShared():\n"
                                      << sites.join(QLatin1Char('\n')).toStdString();
    EXPECT_GE(found, 1) << "the guard no longer finds any buildBoard() call; update it";
}
