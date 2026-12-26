// D5: Keywords granted to cards in graveyards: D5: Keywords granted to cards in graveyards
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/keyword_grant.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/statics/static_checks.h>

using namespace rules;

namespace
{
ZoneKeywordGrant grant(const char *line)
{
    return ZoneKeywordGrant::parse(ScriptAbility::parse(QString::fromLatin1(line)));
}

QStringList reasonsFor(const char *line)
{
    CardFace face;
    QStringList reasons;
    statics::checkContinuous(face, ScriptAbility::parse(QString::fromLatin1(line)), reasons);
    return reasons;
}
} // namespace

TEST(GraveyardKeywordGrantSpecTest, UnearthIsReadAsAGraveyardGrant)
{
    const ZoneKeywordGrant g = grant("Mode$ Continuous | Affected$ Creature.YouCtrl | AffectedZone$ Graveyard | "
                                     "AddKeyword$ Unearth:2 B");
    EXPECT_TRUE(g.supported()) << g.unsupported.join(',').toStdString();
    EXPECT_TRUE(g.graveyard);
    EXPECT_FALSE(g.stack);
    EXPECT_EQ(g.keywords, QStringList{QStringLiteral("Unearth:2 B")});
}

TEST(GraveyardKeywordGrantSpecTest, EscapeWithTheCardsOwnCostIsRead)
{
    const ZoneKeywordGrant g = grant("Mode$ Continuous | Affected$ Card.YouOwn+nonLand | AffectedZone$ Graveyard | "
                                     "AddKeyword$ Escape:CardManaCost ExileFromGrave<3/Card.Other/other>");
    EXPECT_TRUE(g.supported()) << g.unsupported.join(',').toStdString();
    EXPECT_TRUE(g.graveyard);
}

TEST(GraveyardKeywordGrantSpecTest, CheckContinuousAcceptsTheSupportedGrants)
{
    EXPECT_TRUE(reasonsFor("Mode$ Continuous | Affected$ Creature.Sliver+YouCtrl | AffectedZone$ Graveyard | "
                           "AddKeyword$ Unearth:2")
                    .isEmpty());
    EXPECT_TRUE(reasonsFor("Mode$ Continuous | Affected$ Dinosaur.YouOwn | AffectedZone$ Graveyard | "
                           "AddKeyword$ Escape:CardManaCost ExileFromGrave<3/Card.Other/other>")
                    .isEmpty());
}

TEST(GraveyardKeywordGrantSpecTest, OtherKeywordsStayManualWithAReason)
{
    for (const char *keyword : {"Embalm:CardManaCost"}) {
        const QString line = QStringLiteral("Mode$ Continuous | Affected$ Creature.YouOwn | AffectedZone$ Graveyard | "
                                            "AddKeyword$ ") +
                             QString::fromLatin1(keyword);
        const ZoneKeywordGrant g = ZoneKeywordGrant::parse(ScriptAbility::parse(line));
        EXPECT_FALSE(g.supported()) << keyword;
        EXPECT_TRUE(g.unsupported.contains(QStringLiteral("zone-keyword:") +
                                           QString::fromLatin1(keyword).section(QLatin1Char(':'), 0, 0)))
            << keyword;
    }
}

TEST(GraveyardKeywordGrantSpecTest, AReadableGateIsReadAndOtherHostZonesStayManual)
{
    // The gate is measured where the grant is collected (#3756); one that can't be read stays manual.
    EXPECT_TRUE(
        grant("Mode$ Continuous | Affected$ Creature.YouOwn | AffectedZone$ Graveyard | AddKeyword$ Unearth:2 | "
              "Condition$ PlayerTurn")
            .supported());
    EXPECT_FALSE(
        grant("Mode$ Continuous | Affected$ Creature.YouOwn | AffectedZone$ Graveyard | AddKeyword$ Unearth:2 | "
              "Condition$ Bogus")
            .supported());
    // EffectZone$ is where the line is hosted: an emblem in the command zone may grant unearth from there.
    EXPECT_TRUE(grant("Mode$ Continuous | EffectZone$ Command | Affected$ Creature.YouOwn | AffectedZone$ Graveyard | "
                      "AddKeyword$ Unearth:CardManaCost")
                    .supported());
    // A host zone the walk does not read stays manual.
    EXPECT_FALSE(grant("Mode$ Continuous | EffectZone$ Hand | Affected$ Creature.YouOwn | AffectedZone$ Graveyard | "
                       "AddKeyword$ Unearth:CardManaCost")
                     .supported());
    EXPECT_TRUE(reasonsFor("Mode$ Continuous | Affected$ Creature.YouOwn | AffectedZone$ Graveyard | "
                           "AddKeyword$ Unearth:2 | Condition$ PlayerTurn")
                    .isEmpty());
    EXPECT_FALSE(reasonsFor("Mode$ Continuous | Affected$ Creature.YouOwn | AffectedZone$ Graveyard | "
                            "AddKeyword$ Unearth:2 | Condition$ Bogus")
                     .isEmpty());
    EXPECT_FALSE(reasonsFor("Mode$ Continuous | Affected$ Creature.YouOwn | AffectedZone$ Graveyard | "
                            "AddKeyword$ Embalm:CardManaCost")
                     .isEmpty());
}

TEST(GraveyardKeywordGrantSpecTest, HandAndStackGrantsAreNotGraveyardGrants)
{
    EXPECT_FALSE(
        grant("Mode$ Continuous | Affected$ Land.YouOwn | AffectedZone$ Hand | AddKeyword$ Cycling:2").graveyard);
    EXPECT_FALSE(
        grant("Mode$ Continuous | Affected$ Card.YouCtrl | AffectedZone$ Stack | AddKeyword$ Convoke").graveyard);
}
