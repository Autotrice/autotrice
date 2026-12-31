/** @file automated_move_guard_test.cpp
 *  @brief #4353: no automated move calls moveVerdict without the shared automatedMove step, and effect handlers do
 *         not call canExile/canSacrifice directly. Allowed exceptions are listed with their reason.
 *  @ingroup Tests
 */

#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QString>
#include <QStringList>
#include <QTextStream>
#include <gtest/gtest.h>
#include <libcockatrice/rng/rng_abstract.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

#ifndef COCKATRICE_SOURCE_DIR
#define COCKATRICE_SOURCE_DIR "."
#endif

namespace
{

/// A direct moveVerdict call that is allowed, with why it cannot use the shared step.
struct AllowedCall
{
    QString fileSuffix;
    QString codeLine; ///< trimmed full line
    QString reason;
    int found = 0;
};

} // namespace

TEST(AutomatedMoveGuard, NoAutomatedMoveCallsMoveVerdictWithoutTheSharedStep)
{
    const QString root = QStringLiteral(COCKATRICE_SOURCE_DIR) +
                         QStringLiteral("/libcockatrice_network/libcockatrice/network/server/remote/game");
    QList<AllowedCall> allowed{
        {QStringLiteral("server_abstract_player.cpp"),
         QStringLiteral("effectsupport::moveVerdict(*library, serverrules::livePlayers(game), card, self, self,"),
         QStringLiteral("manual Command_MoveCard applies an unambiguous redirect only; a player's own move is not "
                        "automated and never refused by automation")},
        {QStringLiteral("server_abstract_player.cpp"),
         QStringLiteral("effectsupport::moveVerdict(*library, serverrules::livePlayers(game), card, self, self, from, "
                        "to,"),
         QStringLiteral("manual Command_MoveCard applies an unambiguous redirect only; a player's own move is not "
                        "automated and never refused by automation")},
    };
    QStringList failures;
    QDirIterator it(root, {QStringLiteral("*.cpp"), QStringLiteral("*.h")}, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QString path = it.next();
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
            failures.append(QStringLiteral("cannot read %1").arg(path));
            continue;
        }
        QTextStream stream(&file);
        int lineNumber = 0;
        while (!stream.atEnd()) {
            const QString line = stream.readLine();
            ++lineNumber;
            const int comment = line.indexOf(QStringLiteral("//"));
            const QString code = (comment >= 0 ? line.left(comment) : line).trimmed();
            if (!code.contains(QStringLiteral("moveVerdict("))) {
                continue;
            }
            const QFileInfo info(path);
            const QString fileName = info.fileName();
            if (fileName == QLatin1String("effect_support_move_verdict.cpp")) {
                // The shared step itself: moveVerdict's definition and its single internal call from automatedMove.
                if (code.startsWith(QStringLiteral("MoveVerdict moveVerdict(")) ||
                    code.startsWith(QStringLiteral(
                        "moveVerdict(library, players, affected, affectedController, affectedOwner, origin, "
                        "destination, options.cause,"))) {
                    continue;
                }
            }
            if (fileName == QLatin1String("effect_support_move_verdict.h") &&
                code.startsWith(QStringLiteral("MoveVerdict moveVerdict("))) {
                continue;
            }
            bool matched = false;
            for (AllowedCall &entry : allowed) {
                if (fileName.endsWith(entry.fileSuffix) && code == entry.codeLine) {
                    ++entry.found;
                    matched = true;
                    break;
                }
            }
            if (!matched) {
                failures.append(
                    QStringLiteral("%1:%2: direct moveVerdict call: %3").arg(fileName).arg(lineNumber).arg(code));
            }
        }
    }
    for (const AllowedCall &entry : allowed) {
        EXPECT_EQ(entry.found, 1) << entry.fileSuffix.toStdString()
                                  << " allowed call changed: " << entry.codeLine.toStdString() << " ("
                                  << entry.reason.toStdString() << ")";
    }
    EXPECT_TRUE(failures.isEmpty()) << "Use effectsupport::automatedMove() (the shared step); allowed exceptions:\n"
                                    << failures.join(QStringLiteral("\n")).toStdString();
}

TEST(AutomatedMoveGuard, EffectHandlersDoNotCheckCanExileOrCanSacrificeDirectly)
{
    const QString root = QStringLiteral(COCKATRICE_SOURCE_DIR) +
                         QStringLiteral("/libcockatrice_network/libcockatrice/network/server/remote/game");
    const QList<QPair<QString, QString>> allowedFiles{
        {QStringLiteral("server_cant_actions.cpp"), QStringLiteral("defines the CantExile/CantSacrifice checks")},
        {QStringLiteral("effect_support_move_verdict.cpp"),
         QStringLiteral("the shared automated-move prohibition helper")},
        {QStringLiteral("server_unless_cost.h"), QStringLiteral("cost payment: ForCost$ True checks stay at the cost")},
        {QStringLiteral("server_cost_parts.h"), QStringLiteral("cost payment: ForCost$ True checks stay at the cost")},
        {QStringLiteral("server_mana.cpp"), QStringLiteral("cost payment: ForCost$ True checks stay at the cost")},
    };
    QStringList failures;
    QDirIterator it(root, {QStringLiteral("*.cpp"), QStringLiteral("*.h")}, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QString path = it.next();
        const QString fileName = QFileInfo(path).fileName();
        bool allowed = false;
        for (const auto &entry : allowedFiles) {
            allowed = allowed || fileName == entry.first;
        }
        if (allowed) {
            continue;
        }
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
            failures.append(QStringLiteral("cannot read %1").arg(path));
            continue;
        }
        QTextStream stream(&file);
        int lineNumber = 0;
        while (!stream.atEnd()) {
            const QString line = stream.readLine();
            ++lineNumber;
            const int comment = line.indexOf(QStringLiteral("//"));
            const QString code = (comment >= 0 ? line.left(comment) : line).trimmed();
            if (code.contains(QStringLiteral("serverrules::canExile(")) ||
                code.contains(QStringLiteral("serverrules::canSacrifice("))) {
                failures.append(QStringLiteral("%1:%2: %3").arg(fileName).arg(lineNumber).arg(code));
            }
        }
    }
    EXPECT_TRUE(failures.isEmpty())
        << "CantExile/CantSacrifice checks for effects belong in effectsupport::automatedMove(); use the shared "
           "helper;\n"
        << failures.join(QStringLiteral("\n")).toStdString();
}
