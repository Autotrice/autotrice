// ZONE-MOVE-OPTIONS: `WithCountersType$` / `WithCountersAmount$` are read by the shared ZoneMoveSpec for every
// ChangeZone variant (ChangeZoneAll included) and judged once by the shared counter-shape reader. The shapes a
// variant accepts per card: an exile pick returning to the battlefield, a library search onto the battlefield and
// a mass ChangeZoneAll onto the battlefield.
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/zone_move_spec.h>

using namespace rules;

namespace
{

ZoneMoveSpec specOf(const char *ability, const char *extra = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ") + QString::fromLatin1(ability) +
                         QLatin1Char('\n') + QString::fromLatin1(extra);
    return ZoneMoveSpec::parse(CardScript::parse(text).faces[0].abilities[0]);
}

QStringList linkReasons(const char *ability, const char *extra = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ") + QString::fromLatin1(ability) +
                         QLatin1Char('\n') + QString::fromLatin1(extra);
    return checkAbilityLink(CardScript::parse(text).faces[0].abilities[0]);
}

bool has(const QStringList &reasons, const char *reason)
{
    return reasons.contains(QString::fromLatin1(reason));
}

} // namespace

TEST(T8ZoneMoveOptionsWithCountersType, ChangeZoneAllReadsWithCountersType)
{
    const ZoneMoveSpec spec = specOf("ChangeZoneAll | ChangeType$ Card | Origin$ Graveyard | Destination$ "
                                     "Battlefield | WithCountersType$ FINALITY");
    EXPECT_EQ(spec.withCountersType, QStringLiteral("FINALITY"));
    EXPECT_EQ(spec.withCountersAmount, 1); // Forge's default amount
    EXPECT_TRUE(spec.unsupported.isEmpty()) << spec.unsupported.join(',').toStdString();
}

TEST(T8ZoneMoveOptionsWithCountersType, ChangeZoneAllReadsWithCountersAmount)
{
    const ZoneMoveSpec spec = specOf("ChangeZoneAll | ChangeType$ Card | Origin$ Graveyard | Destination$ "
                                     "Battlefield | WithCountersType$ P1P1 | WithCountersAmount$ 2");
    EXPECT_EQ(spec.withCountersType, QStringLiteral("P1P1"));
    EXPECT_EQ(spec.withCountersAmount, 2);
    EXPECT_TRUE(spec.unsupported.isEmpty()) << spec.unsupported.join(',').toStdString();
}

TEST(T8ZoneMoveOptionsWithCountersType, ChangeZoneAllGraveyardReturnWithFinalityIsRead)
{
    // Shilgengar, Sire of Famine.
    const QStringList reasons = linkReasons("ChangeZoneAll | ChangeType$ Creature.YouOwn | Origin$ Graveyard | "
                                            "Destination$ Battlefield | WithCountersType$ FINALITY");
    EXPECT_FALSE(has(reasons, "param:ChangeZoneAll.WithCountersType")) << reasons.join(',').toStdString();
    EXPECT_FALSE(has(reasons, "param:ChangeZoneAll.WithCounters")) << reasons.join(',').toStdString();
}

TEST(T8ZoneMoveOptionsWithCountersType, ChangeZoneAllExileReturnWithFlyingIsRead)
{
    // Ghost Vacuum.
    const QStringList reasons =
        linkReasons("ChangeZoneAll | Origin$ Exile | Destination$ Battlefield | GainControl$ True | ChangeType$ "
                    "Creature.ExiledWithSource | WithCountersType$ Flying");
    EXPECT_FALSE(has(reasons, "param:ChangeZoneAll.WithCountersType")) << reasons.join(',').toStdString();
    EXPECT_FALSE(has(reasons, "param:ChangeZoneAll.WithCounters")) << reasons.join(',').toStdString();
}

TEST(T8ZoneMoveOptionsWithCountersType, ExilePickReturnWithFinalityIsRead)
{
    // Emperor of Bones: the pick returns a card exiled with the source.
    const QStringList reasons =
        linkReasons("ChangeZone | Origin$ Exile | Destination$ Battlefield | Hidden$ True | Mandatory$ True | "
                    "RememberChanged$ True | ChangeType$ Creature.ExiledWithSource | GainControl$ True | "
                    "WithCountersType$ FINALITY");
    EXPECT_FALSE(has(reasons, "param:ChangeZone.WithCountersType")) << reasons.join(',').toStdString();
    EXPECT_FALSE(has(reasons, "param:ChangeZone.WithCounters")) << reasons.join(',').toStdString();
}

TEST(T8ZoneMoveOptionsWithCountersType, ExilePickReturnWithCounterAmountIsRead)
{
    // Chaos Shrine's Black Crystal.
    const QStringList reasons =
        linkReasons("ChangeZone | Origin$ Exile | Destination$ Battlefield | Hidden$ True | ChangeNum$ 1 | "
                    "ChangeType$ Creature.ExiledWithSource | GainControl$ True | WithCountersType$ FINALITY | "
                    "WithCountersAmount$ 1");
    EXPECT_FALSE(has(reasons, "param:ChangeZone.WithCountersType")) << reasons.join(',').toStdString();
    EXPECT_FALSE(has(reasons, "param:ChangeZone.WithCountersAmount")) << reasons.join(',').toStdString();
}

TEST(T8ZoneMoveOptionsWithCountersType, LibrarySearchOntoTheBattlefieldWithCountersIsRead)
{
    // Captain Jean-Luc Picard: a library search that puts the found card onto the battlefield with counters. The
    // search's resolve side (library_search_handler.cpp) places them after the move, so the form is read.
    const QStringList reasons =
        linkReasons("ChangeZone | Origin$ Library | Destination$ Battlefield | ChangeType$ Spacecraft | ChangeNum$ "
                    "1 | WithCountersType$ CHARGE | WithCountersAmount$ 7");
    EXPECT_FALSE(has(reasons, "param:ChangeZone.WithCountersType")) << reasons.join(',').toStdString();
    EXPECT_FALSE(has(reasons, "param:ChangeZone.WithCounters")) << reasons.join(',').toStdString();
}

TEST(T8ZoneMoveOptionsWithCountersType, PlainGraveyardReturnWithACounterIsRead)
{
    const QStringList reasons = linkReasons("ChangeZone | ValidTgts$ Creature | Origin$ Graveyard | Destination$ "
                                            "Battlefield | WithCountersType$ P1P1");
    EXPECT_FALSE(has(reasons, "param:ChangeZone.WithCounters")) << reasons.join(',').toStdString();
}

TEST(T8ZoneMoveOptionsWithCountersType, CounterOnANonBattlefieldDestinationStaysManual)
{
    const QStringList reasons = linkReasons("ChangeZone | ValidTgts$ Creature | Origin$ Graveyard | Destination$ "
                                            "Hand | WithCountersType$ P1P1");
    EXPECT_TRUE(has(reasons, "param:ChangeZone.WithCounters")) << reasons.join(',').toStdString();
}

TEST(T8ZoneMoveOptionsWithCountersType, KeywordCounterOffTheBattlefieldStaysManual)
{
    const QStringList reasons = linkReasons("ChangeZoneAll | ChangeType$ Card | Origin$ Graveyard | Destination$ "
                                            "Exile | WithCountersType$ Flying");
    EXPECT_TRUE(has(reasons, "param:ChangeZoneAll.WithCounters")) << reasons.join(',').toStdString();
}

TEST(T8ZoneMoveOptionsWithCountersType, EmptyCounterTypeStaysManual)
{
    const QStringList reasons = linkReasons("ChangeZoneAll | ChangeType$ Card | Origin$ Graveyard | Destination$ "
                                            "Battlefield | WithCountersType$ ");
    EXPECT_TRUE(has(reasons, "param:ChangeZoneAll.WithCounters")) << reasons.join(',').toStdString();
}
