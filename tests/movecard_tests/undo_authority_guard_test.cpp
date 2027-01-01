/** @file undo_authority_guard_test.cpp
 *  @brief #4657: the state delta undoes a resolve, not the effect handlers (docs/undo-authority.md). Counts the
 *         handlers that still override checkUndo()/undo(); the limit only goes down.
 *  @ingroup Tests
 */

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QRegularExpression>
#include <gtest/gtest.h>

namespace
{

/// The number of checkUndo()/undo() overrides left. Lower it with each removal; never raise it.
constexpr int kMax = 138;

TEST(UndoAuthorityGuard, HandlerUndoOverridesOnlyGoDown)
{
    const QRegularExpression override(QStringLiteral(R"((checkUndo|undo)\(.*ResolveUndoStep.*\) const override)"));
    QDirIterator it(QStringLiteral(COCKATRICE_SOURCE_DIR "/libcockatrice_network/libcockatrice/network/server/remote/"
                                                         "game"),
                    {QStringLiteral("*.h"), QStringLiteral("*.cpp")}, QDir::Files, QDirIterator::Subdirectories);
    int files = 0;
    int count = 0;
    while (it.hasNext()) {
        QFile file(it.next());
        ASSERT_TRUE(file.open(QIODevice::ReadOnly | QIODevice::Text)) << file.fileName().toStdString();
        ++files;
        while (!file.atEnd()) {
            count += override.match(QString::fromUtf8(file.readLine())).hasMatch() ? 1 : 0;
        }
    }
    ASSERT_GT(files, 100) << "the source folder has moved";
    EXPECT_LE(count, kMax) << "undo belongs to the state delta: add the state to GameStateSnapshot instead";
}

} // namespace
