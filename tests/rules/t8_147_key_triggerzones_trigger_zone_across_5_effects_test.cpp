// T8-147: `TriggerZones$` names the zones a watcher may sit in. Battlefield (the default), graveyard, exile and the
// command zone were read already; hand, library and stack are read now too, because a static trigger can be active
// while the card is in one of them (a card in hand that watches the spells cast around it, a card on the stack that
// watches its own cast). Each reason the coverage dump raised for these cards named one zone of one such list.
// Made-up trigger lines.

#include <gtest/gtest.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/trigger_spec.h>

using namespace rules;

namespace
{
TriggerSpec specOf(const QString &params)
{
    return TriggerSpec::parse(ScriptAbility::parse(params));
}

TriggerSpec watching(const QString &zones)
{
    return specOf(QStringLiteral("Mode$ ChangesZone | Destination$ Battlefield | ValidCard$ Creature | TriggerZones$ "
                                 "%1 | Execute$ X")
                      .arg(zones));
}
} // namespace

TEST(KeyTriggerZones, BattlefieldIsTheDefault)
{
    const TriggerSpec spec = specOf("Mode$ ChangesZone | Destination$ Battlefield | ValidCard$ Creature | Execute$ X");
    EXPECT_TRUE(spec.supported()) << spec.unsupported.join(",").toStdString();
    EXPECT_TRUE(spec.watchZones.isEmpty());
    EXPECT_TRUE(spec.watchesFrom("table"));
    EXPECT_FALSE(spec.watchesFrom("hand"));
}

TEST(KeyTriggerZones, GraveyardWatcher)
{
    const TriggerSpec spec = watching(QStringLiteral("Graveyard"));
    EXPECT_TRUE(spec.supported()) << spec.unsupported.join(",").toStdString();
    EXPECT_EQ(spec.watchZones, QStringList{"grave"});
    EXPECT_TRUE(spec.watchesFrom("grave"));
    EXPECT_FALSE(spec.watchesFrom("table"));
}

TEST(KeyTriggerZones, ExileWatcher)
{
    const TriggerSpec spec = watching(QStringLiteral("Exile"));
    EXPECT_TRUE(spec.supported()) << spec.unsupported.join(",").toStdString();
    EXPECT_EQ(spec.watchZones, QStringList{"rfg"});
    EXPECT_TRUE(spec.watchesFrom("rfg"));
    EXPECT_FALSE(spec.watchesFrom("grave"));
}

TEST(KeyTriggerZones, HandWatcher)
{
    const TriggerSpec spec = watching(QStringLiteral("Hand"));
    EXPECT_TRUE(spec.supported()) << spec.unsupported.join(",").toStdString();
    EXPECT_EQ(spec.watchZones, QStringList{"hand"});
    EXPECT_TRUE(spec.watchesFrom("hand"));
    EXPECT_FALSE(spec.watchesFrom("table"));
}

TEST(KeyTriggerZones, LibraryWatcher)
{
    const TriggerSpec spec = watching(QStringLiteral("Library"));
    EXPECT_TRUE(spec.supported()) << spec.unsupported.join(",").toStdString();
    EXPECT_EQ(spec.watchZones, QStringList{"deck"});
    EXPECT_TRUE(spec.watchesFrom("deck"));
    EXPECT_FALSE(spec.watchesFrom("hand"));
}

TEST(KeyTriggerZones, StackWatcher)
{
    const TriggerSpec spec = watching(QStringLiteral("Stack"));
    EXPECT_TRUE(spec.supported()) << spec.unsupported.join(",").toStdString();
    EXPECT_EQ(spec.watchZones, QStringList{"stack"});
    EXPECT_TRUE(spec.watchesFrom("stack"));
    EXPECT_FALSE(spec.watchesFrom("table"));
}

TEST(KeyTriggerZones, CommandWatcher)
{
    const TriggerSpec spec = watching(QStringLiteral("Command"));
    EXPECT_TRUE(spec.supported()) << spec.unsupported.join(",").toStdString();
    EXPECT_EQ(spec.watchZones, QStringList{"command"});
    EXPECT_TRUE(spec.watchesFrom("command"));
}

TEST(KeyTriggerZones, AZoneListKeepsEveryZoneItNames)
{
    // The shape a card like Summitfest Closing Ceremony writes: the trigger is active from every zone the card can be
    // in, so one list names them all.
    const TriggerSpec spec =
        specOf("Mode$ SpellCast | ValidCard$ Instant.Other | TriggerZones$ Hand,Library,Graveyard,Exile,Stack | "
               "Execute$ X");
    EXPECT_TRUE(spec.supported()) << spec.unsupported.join(",").toStdString();
    EXPECT_EQ(spec.watchZones, (QStringList{"hand", "deck", "grave", "rfg", "stack"}));
    for (const QString &zone : {"hand", "deck", "grave", "rfg", "stack"}) {
        EXPECT_TRUE(spec.watchesFrom(zone)) << zone.toStdString();
    }
    EXPECT_FALSE(spec.watchesFrom("table"));
    EXPECT_FALSE(spec.watchesFrom("command"));
}

TEST(KeyTriggerZones, AnUnknownZoneStaysManual)
{
    // Ante is a Forge zone the server has no place for: the reason names the whole list it was written in.
    const TriggerSpec spec = watching(QStringLiteral("Ante"));
    EXPECT_FALSE(spec.supported());
    EXPECT_EQ(spec.unsupported, QStringList{"trigger-zone:TriggerZones.Ante"});
}

// Ante holds no cards (CR 407: an optional variant), so an Origin/Destination list drops it when another zone remains.
TEST(KeyTriggerZones, AnteIsSkippedInAZoneListThatNamesAnotherZone)
{
    const TriggerSpec all =
        specOf("Mode$ ChangesZoneAll | ValidCards$ Card.YouOwn | Origin$ Battlefield | Destination$ "
               "Ante,Command,Exile,Hand,Library | Execute$ X");
    EXPECT_TRUE(all.supported()) << all.unsupported.join(",").toStdString();
    EXPECT_EQ(all.destinationZones, (QStringList{"command", "rfg", "hand", "deck"}));
    EXPECT_FALSE(all.destinationZones.contains("grave"));

    const TriggerSpec land = specOf("Mode$ LandPlayed | ValidCard$ Land.YouCtrl | Origin$ "
                                    "Ante,Command,Exile,Graveyard,Library | Execute$ X");
    EXPECT_TRUE(land.supported()) << land.unsupported.join(",").toStdString();
    EXPECT_EQ(land.originZones, (QStringList{"command", "rfg", "grave", "deck"}));
}

TEST(KeyTriggerZones, AnteAloneInAZoneListStaysUnsupported)
{
    const TriggerSpec spec = specOf("Mode$ ChangesZoneAll | ValidCards$ Card.YouOwn | Origin$ Battlefield | "
                                    "Destination$ Ante | Execute$ X");
    EXPECT_FALSE(spec.supported());
    EXPECT_EQ(spec.unsupported, QStringList{"trigger-zone:Destination.Ante"});
}
