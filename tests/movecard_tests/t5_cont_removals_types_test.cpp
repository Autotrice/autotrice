// t5b-cont-removals-types: a Continuous static's type/ability removals and its type, colour, keyword,
// hand-size and zone parameters are read by the server's layer walk. Each reader owns its keys, so a line it can
// run reports no veto reason for them. Scripts are made-up cards; the shapes are the ones Forge cards use.

#include <gtest/gtest.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

using namespace rules;

namespace
{
QStringList reasonsOf(const char *body)
{
    const QString text = QStringLiteral("Name:Test Static\nManaCost:2\nTypes:Enchantment\nS:") +
                         QString::fromUtf8(body) + QLatin1Char('\n');
    return checkSupport(CardScript::parse(text).faces.value(0)).vetoReasons;
}

bool names(const QStringList &reasons, const char *reason)
{
    return reasons.contains(QLatin1String(reason));
}
} // namespace

// A static that gives each affected creature every creature type (changeling) is read by TypeGrant.
TEST(T5ContRemovalsTypesTest, AddAllCreatureTypesIsRead)
{
    const QStringList reasons = reasonsOf("Mode$ Continuous | Affected$ Creature.YouCtrl | AddAllCreatureTypes$ True");
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(',').toStdString();
}

// A standalone AddColor$ is applied by the colour walk.
TEST(T5ContRemovalsTypesTest, StandaloneAddColorIsRead)
{
    const QStringList reasons = reasonsOf("Mode$ Continuous | Affected$ Creature.YouCtrl | AddColor$ Red");
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(',').toStdString();
}

// A plain keyword grant is read by the keyword walk.
TEST(T5ContRemovalsTypesTest, AddKeywordIsRead)
{
    const QStringList reasons = reasonsOf("Mode$ Continuous | Affected$ Creature.YouCtrl | AddKeyword$ Flying");
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(',').toStdString();
}

// A plain type grant is read by the type walk.
TEST(T5ContRemovalsTypesTest, AddTypeIsRead)
{
    const QStringList reasons = reasonsOf("Mode$ Continuous | Affected$ Creature.YouCtrl | AddType$ Citizen");
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(',').toStdString();
}

// AffectedDefined$ forms the selector reader knows (Self, Enchanted, Equipped) are not blockers.
TEST(T5ContRemovalsTypesTest, AffectedDefinedFormsAreRead)
{
    for (const char *line : {"Mode$ Continuous | AffectedDefined$ Self | AddKeyword$ Flying",
                             "Mode$ Continuous | AffectedDefined$ Enchanted | AddType$ Citizen",
                             "Mode$ Continuous | AffectedDefined$ Equipped | AddPower$ 1"}) {
        const QStringList reasons = reasonsOf(line);
        EXPECT_TRUE(reasons.isEmpty()) << line << ": " << reasons.join(',').toStdString();
    }
}

// EffectZone$ names where the static is hosted; the zones the walk reads are not blockers.
TEST(T5ContRemovalsTypesTest, EffectZonesTheWalkReadsAreNotBlockers)
{
    for (const char *zone : {"Battlefield", "Graveyard", "Exile", "Command", "Stack", "All"}) {
        const QByteArray line = QStringLiteral("Mode$ Continuous | EffectZone$ %1 | Affected$ Creature.YouCtrl | "
                                               "AddKeyword$ Flying")
                                    .arg(QLatin1String(zone))
                                    .toLatin1();
        const QStringList reasons = reasonsOf(line.constData());
        EXPECT_TRUE(reasons.isEmpty()) << zone << ": " << reasons.join(',').toStdString();
    }
}

// A zone no walk hosts a static from stays manual, and the zone is named once.
TEST(T5ContRemovalsTypesTest, HandHostedStaticNamesTheZoneOnce)
{
    const QStringList reasons =
        reasonsOf("Mode$ Continuous | EffectZone$ Hand | Affected$ Card.YouCtrl | AddKeyword$ Flying");
    EXPECT_TRUE(names(reasons, "param:Continuous.EffectZone")) << reasons.join(',').toStdString();
    EXPECT_FALSE(names(reasons, "static-param:Continuous.EffectZone")) << reasons.join(',').toStdString();
}

// RemoveAllAbilities$ True is applied in layer 6; a keyword and a type granted on the same line still apply.
TEST(T5ContRemovalsTypesTest, RemoveAllAbilitiesIsRead)
{
    for (const char *line :
         {"Mode$ Continuous | Affected$ Creature.YouCtrl | RemoveAllAbilities$ True",
          "Mode$ Continuous | Affected$ Creature.YouCtrl | RemoveAllAbilities$ True | AddKeyword$ Defender",
          "Mode$ Continuous | Affected$ Creature.YouCtrl | RemoveAllAbilities$ True | AddType$ Citizen"}) {
        const QStringList reasons = reasonsOf(line);
        EXPECT_TRUE(reasons.isEmpty()) << line << ": " << reasons.join(',').toStdString();
    }
}

// The type removals are applied in layer 4 before any type grant on the same line.
TEST(T5ContRemovalsTypesTest, TypeRemovalsAreRead)
{
    for (const char *line :
         {"Mode$ Continuous | Affected$ Artifact.YouCtrl | RemoveArtifactTypes$ True",
          "Mode$ Continuous | Affected$ Creature.YouCtrl | RemoveCardTypes$ True",
          "Mode$ Continuous | Affected$ Creature.YouCtrl | RemoveCreatureTypes$ True | AddType$ Citizen",
          "Mode$ Continuous | Affected$ Land.YouCtrl | RemoveLandTypes$ True | AddType$ Island"}) {
        const QStringList reasons = reasonsOf(line);
        EXPECT_TRUE(reasons.isEmpty()) << line << ": " << reasons.join(',').toStdString();
    }
}

// RemoveKeyword$ is applied by the keyword walk.
TEST(T5ContRemovalsTypesTest, RemoveKeywordIsRead)
{
    const QStringList reasons = reasonsOf("Mode$ Continuous | Affected$ Creature.YouCtrl | RemoveKeyword$ Flying");
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(',').toStdString();
    // A keyword removed and another granted on one line are both read since #3004.
    const QStringList swapped =
        reasonsOf("Mode$ Continuous | Affected$ Creature.YouCtrl | RemoveKeyword$ Flying | AddKeyword$ Trample");
    EXPECT_TRUE(swapped.isEmpty()) << swapped.join(',').toStdString();
}

// SetMaxHandSize$ is read by the cleanup step; the player word in Affected$ is not a card selector.
TEST(T5ContRemovalsTypesTest, SetMaxHandSizeIsRead)
{
    for (const char *line : {"Mode$ Continuous | Affected$ You | SetMaxHandSize$ Unlimited",
                             "Mode$ Continuous | Affected$ Opponent | SetMaxHandSize$ 5",
                             "Mode$ Continuous | Affected$ Player | RaiseMaxHandSize$ 2"}) {
        const QStringList reasons = reasonsOf(line);
        EXPECT_TRUE(reasons.isEmpty()) << line << ": " << reasons.join(',').toStdString();
    }
}

// The cleanup step only applies a hand-size line it can read: its own reason names what is wrong, not the key.
TEST(T5ContRemovalsTypesTest, UnreadableHandSizeShapesKeepTheirOwnReason)
{
    EXPECT_TRUE(names(reasonsOf("Mode$ Continuous | Affected$ You | SetMaxHandSize$ X"), "hand-size:amount.X"));
    EXPECT_TRUE(names(reasonsOf("Mode$ Continuous | Affected$ Creature | SetMaxHandSize$ 3"), "affected:Creature"));
    EXPECT_FALSE(names(reasonsOf("Mode$ Continuous | Affected$ You | SetMaxHandSize$ X"),
                       "static-param:Continuous.SetMaxHandSize"));
}

// These shapes need a seam the server does not have yet; they stay manual with their stable reason.
TEST(T5ContRemovalsTypesTest, ShapesWithoutAReaderStayManual)
{
    EXPECT_TRUE(names(reasonsOf("Mode$ Continuous | Affected$ Creature.YouCtrl | SetName$ Renamed"),
                      "static-param:Continuous.SetName"));
    EXPECT_TRUE(names(reasonsOf("Mode$ Continuous | Affected$ Creature.YouCtrl | RemoveNonManaAbilities$ True"),
                      "static-param:Continuous.RemoveNonManaAbilities"));
    // #2435 made AddColor$ beside another layer read (each layer applies on its own); beside a land-play change the
    // colour reader still does not take the line.
    EXPECT_FALSE(names(reasonsOf("Mode$ Continuous | Affected$ Creature.YouCtrl | AddColor$ Red | AddKeyword$ Flying"),
                       "static-param:Continuous.AddColor"));
    EXPECT_TRUE(names(reasonsOf("Mode$ Continuous | Affected$ Creature.YouCtrl | AddColor$ Red | AdjustLandPlays$ 1"),
                      "static-param:Continuous.AddColor"));
    // A type removal the Affected$ selector tests: the set would have to be locked in layer 4.
    EXPECT_TRUE(names(reasonsOf("Mode$ Continuous | Affected$ Creature.YouCtrl | RemoveCardTypes$ True | AddPower$ 1"),
                      "static-param:Continuous.RemoveCardTypes"));
}
