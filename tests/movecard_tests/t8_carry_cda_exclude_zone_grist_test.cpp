/** @file t8_carry_cda_exclude_zone_grist_test.cpp
 *  @brief A characteristic-defining static with `ExcludeZone$ Battlefield` (Grist, the Hunger Tide) works in every
 *         zone but the battlefield: the type grant reads in hand, library, graveyard, exile and on the stack, and
 *         the base P/T it sets never reaches a permanent.
 *  @ingroup Tests
 */

#include <gtest/gtest.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/mana_ability.h>
#include <libcockatrice/rules/pt_static.h>
#include <libcockatrice/rules/script_support.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

using namespace rules;

namespace
{
const QString kGrist = QStringLiteral(
    "Mode$ Continuous | Affected$ Card.Self | ExcludeZone$ Battlefield | SetPower$ 1 | SetToughness$ 1 | "
    "AddType$ Creature & Insect | CharacteristicDefining$ True");

CardFace gristFace(const QString &line)
{
    CardFace face;
    face.statics.append(ScriptAbility::parse(line));
    return face;
}
} // namespace

TEST(CdaExcludeZone, ZonesNameEveryZoneButTheExcluded)
{
    const AffectedZones zones = AffectedZones::parse(ScriptAbility::parse(kGrist));
    EXPECT_TRUE(zones.isSupported());
    EXPECT_FALSE(zones.names(QStringLiteral("Battlefield")));
    for (const char *word : {"Hand", "Library", "Graveyard", "Exile", "Stack", "Command"}) {
        EXPECT_TRUE(zones.names(QString::fromLatin1(word))) << word;
    }
}

TEST(CdaExcludeZone, UnknownExcludedZoneKeepsTheDefault)
{
    const AffectedZones zones =
        AffectedZones::parse(ScriptAbility::parse(QString(kGrist).replace("Battlefield", "Nowhere")));
    EXPECT_FALSE(zones.isSupported());
}

TEST(CdaExcludeZone, TypeGrantReadsOffTheBattlefieldOnly)
{
    const ScriptAbility ability = ScriptAbility::parse(kGrist);
    const TypeGrant grant = TypeGrant::parse(ability, {}, true);
    EXPECT_TRUE(grant.supported());
    EXPECT_TRUE(grant.zones.names(QStringLiteral("Graveyard")));
    EXPECT_FALSE(grant.zones.names(QStringLiteral("Battlefield")));
    // the battlefield reader never sees it
    EXPECT_FALSE(TypeGrant::parse(ability, {}).supported());
}

TEST(CdaExcludeZone, BasePtNeverAppliesOnTheBattlefield)
{
    const PtStatic pt = PtStatic::parse(ScriptAbility::parse(kGrist), {});
    EXPECT_NE(pt.kind, PtStatic::Cda);
}

TEST(CdaExcludeZone, TheLineIsNotVetoed)
{
    const FaceSupport support = checkSupport(gristFace(kGrist));
    EXPECT_FALSE(support.vetoed);
}

TEST(CdaExcludeZone, ACountedBasePtStaysRefused)
{
    const FaceSupport support = checkSupport(gristFace(QString(kGrist).replace("SetPower$ 1", "SetPower$ X")));
    EXPECT_TRUE(support.vetoed);
}

TEST(CdaExcludeZone, AnOtherAffectedCardStaysRefused)
{
    const FaceSupport support = checkSupport(gristFace(QString(kGrist).replace("Card.Self", "Creature.YouCtrl")));
    EXPECT_TRUE(support.vetoed);
}
