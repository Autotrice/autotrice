// Source guard for face-down permanents (#4853, CR 708.2a): a targeting reason or a state-based notice names a card
// with effecthandlers::nameOf, which hides a face-down one, and the hidden face is asked for Disguise in one place
// only.
#include "source_guard.h"

#include <QMap>
#include <gtest/gtest.h>

namespace
{
const QString kGame = QStringLiteral("libcockatrice_network/libcockatrice/network/server/remote/game");

/// getName() of anything but a zone.
QRegularExpression cardName()
{
    return QRegularExpression(QStringLiteral("(?<![zZ]one)(?<![zZ]one\\(\\))\\s*(?:->|\\.)\\s*getName\\s*\\("));
}

/// How often @p pattern stands in each file of the server game layer.
QMap<QString, int> countsOf(const QRegularExpression &pattern)
{
    QMap<QString, int> counts;
    for (const QString &match : sourceMatches(kGame, pattern)) {
        ++counts[match.section(QLatin1Char('/'), -1).section(QLatin1Char(':'), 0, 0)];
    }
    return counts;
}
} // namespace

TEST(FaceDownNameGuard, TargetingAndStateBasedTextsNameCardsThroughTheSharedHelper)
{
    const QMap<QString, int> counts = countsOf(cardName());
    ASSERT_FALSE(counts.isEmpty()) << "the pattern finds nothing any more";
    EXPECT_EQ(counts.value(QStringLiteral("server_cant_target.cpp")), 0);
    EXPECT_EQ(counts.value(QStringLiteral("resolve_targets.cpp")), 0);
    // The legend rule groups face-up legends by name.
    EXPECT_EQ(counts.value(QStringLiteral("server_sba.cpp")), 1);
    // A commander's own script is looked up by its name; no text is made of it.
    EXPECT_EQ(counts.value(QStringLiteral("server_keyword_statics.cpp")), 1);
}

TEST(FaceDownNameGuard, TheHiddenFaceIsAskedForDisguiseOnlyAsItIsCast)
{
    // server_combat declares and defines it; the move from the stack to the battlefield asks it.
    EXPECT_EQ(
        countsOf(QRegularExpression(QStringLiteral("\\bhasDisguise\\s*\\("))),
        (QMap<QString, int>{{"server_abstract_player.cpp", 1}, {"server_combat.cpp", 1}, {"server_combat.h", 1}}));
}

TEST(FaceDownNameGuard, CatchesABypass)
{
    for (const char *bypass : {".arg(host->getName())", "(host ? host : graveHost)->getName()", "ref.card->getName()",
                               "entry.card\n    ->getName()", "card.getName()"}) {
        EXPECT_TRUE(cardName().match(QString::fromLatin1(bypass)).hasMatch()) << bypass;
    }
    for (const char *fine : {"zone->getName()", "card->getZone()->getName()", "cardZone->getName()",
                             "effecthandlers::nameOf(host)", "player->getPlayerName()"}) {
        EXPECT_FALSE(cardName().match(QString::fromLatin1(fine)).hasMatch()) << fine;
    }
}
