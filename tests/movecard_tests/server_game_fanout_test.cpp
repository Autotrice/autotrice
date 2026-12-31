// #4657 slice 3: server_game.h must not pull the headers it used to re-export, or every test and
// handler depends on all of them again.
#include <QDir>
#include <QFile>
#include <QRegularExpression>
#include <gtest/gtest.h>
#include <libcockatrice/rng/rng_abstract.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

#ifndef COCKATRICE_SOURCE_DIR
#define COCKATRICE_SOURCE_DIR "."
#endif

TEST(ServerGameFanoutTest, serverGameDoesNotReexportTransitionalHeaders)
{
    QFile file(QStringLiteral(COCKATRICE_SOURCE_DIR) +
               QStringLiteral("/libcockatrice_network/libcockatrice/network/server/remote/game/server_game.h"));
    ASSERT_TRUE(file.open(QIODevice::ReadOnly)) << qPrintable(file.fileName());
    const QString source = QString::fromUtf8(file.readAll());

    const QRegularExpression transitional(QStringLiteral(
        "#include \"[^\"]*server_(card|combat|commander_party|effect_statics|journal|play_permissions|trigger_offers)"
        "\\.h\""));
    EXPECT_FALSE(transitional.match(source).hasMatch()) << qPrintable(transitional.match(source).captured());
}
