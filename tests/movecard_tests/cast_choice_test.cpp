// #4657: the one record of how a spell was cast.
#include "game/server_cast_choice.h"

#include <QSet>
#include <gtest/gtest.h>

TEST(CastChoiceTest, everyAltCostMapsToOneMode)
{
    QSet<QString> names;
    for (int i = static_cast<int>(CastMode::Alternative); i <= static_cast<int>(CastMode::Cleave); ++i) {
        const auto mode = static_cast<CastMode>(i);
        const QString name = castModeName(mode);
        EXPECT_FALSE(name.isEmpty()) << i;
        EXPECT_FALSE(names.contains(name)) << qPrintable(name);
        names.insert(name);
        EXPECT_EQ(castModeFromAltCost(name), mode) << qPrintable(name);
    }
    EXPECT_EQ(castModeFromAltCost(QString()), CastMode::Normal);
    EXPECT_EQ(castModeFromAltCost(QStringLiteral("Spectacle")), CastMode::Alternative);
}

TEST(CastChoiceTest, modesExclusive)
{
    CastChoice choice;
    choice.mode = CastMode::Evoke;
    choice.options = CastOption::Buyback;
    choice.options |= CastOption::Kicked;
    EXPECT_EQ(choice.mode, CastMode::Evoke);
    choice.mode = CastMode::Dash; // one field, so a second mode replaces the first
    EXPECT_NE(choice.mode, CastMode::Evoke);
    EXPECT_TRUE(choice.options.testFlag(CastOption::Buyback) && choice.options.testFlag(CastOption::Kicked));
    CastChoice copy = choice;
    EXPECT_TRUE(copy == choice);
    copy.options = {};
    EXPECT_FALSE(copy == choice);
}
