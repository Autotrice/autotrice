// ZONE-MOVE-OPTIONS part 2: the `Shuffle` family is read by the shared ZoneMoveSpec for every
// ChangeZone variant (`!spec.all` gone), and a ChangeZone that names its cards can shuffle into a library.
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

TEST(T8ZoneMoveOptionsPart2, ShuffleIsReadForChangeZoneAll)
{
    const ZoneMoveSpec spec = specOf("ChangeZoneAll | ChangeType$ Card | Origin$ Hand | Destination$ Library | "
                                     "Shuffle$ True");
    EXPECT_TRUE(spec.shuffle);
    EXPECT_TRUE(spec.unsupported.isEmpty()) << spec.unsupported.join(',').toStdString();
}

TEST(T8ZoneMoveOptionsPart2, NoShuffleIsReadForChangeZoneAll)
{
    const ZoneMoveSpec spec = specOf("ChangeZoneAll | ChangeType$ Card | Origin$ Library | Destination$ Hand | "
                                     "NoShuffle$ True");
    EXPECT_TRUE(spec.noShuffle);
    EXPECT_TRUE(spec.unsupported.isEmpty()) << spec.unsupported.join(',').toStdString();
}

TEST(T8ZoneMoveOptionsPart2, ShuffleNonMandatoryIsReadForChangeZoneAll)
{
    const ZoneMoveSpec spec = specOf("ChangeZoneAll | ChangeType$ Card | Origin$ Hand | Destination$ Library | "
                                     "Shuffle$ True | ShuffleNonMandatory$ True");
    EXPECT_TRUE(spec.shuffle);
    EXPECT_TRUE(spec.shuffleNonMandatory);
    EXPECT_TRUE(spec.unsupported.isEmpty()) << spec.unsupported.join(',').toStdString();
}

TEST(T8ZoneMoveOptionsPart2, ChangeZoneAllIntoTheLibraryShuffles)
{
    EXPECT_FALSE(has(linkReasons("ChangeZoneAll | ChangeType$ Card | Origin$ Hand | Destination$ Library | "
                                 "Shuffle$ True"),
                     "param:ChangeZoneAll.Shuffle"));
}

TEST(T8ZoneMoveOptionsPart2, ChangeZoneAllShuffleAwayFromTheLibraryIsRefused)
{
    EXPECT_TRUE(has(linkReasons("ChangeZoneAll | ChangeType$ Card | Origin$ Graveyard | Destination$ Exile | "
                                "Shuffle$ True"),
                    "param:ChangeZoneAll.Shuffle"));
}

TEST(T8ZoneMoveOptionsPart2, NamedGraveyardCardsShuffleIntoALibrary)
{
    // Defined$ ValidGraveyard <selector> used to forbid Shuffle whatever the destination; a library move shuffles.
    const QStringList reasons =
        linkReasons("ChangeZone | Defined$ ValidGraveyard Creature | Origin$ Graveyard | Destination$ Library | "
                    "Shuffle$ True");
    EXPECT_FALSE(has(reasons, "param:ChangeZone.Shuffle")) << reasons.join(',').toStdString();
}

TEST(T8ZoneMoveOptionsPart2, NamedGraveyardCardsStillRefuseShuffleOutsideALibrary)
{
    const QStringList reasons =
        linkReasons("ChangeZone | Defined$ ValidGraveyard Creature | Origin$ Graveyard | Destination$ Hand | "
                    "Shuffle$ True");
    EXPECT_TRUE(has(reasons, "param:ChangeZone.Shuffle")) << reasons.join(',').toStdString();
}

TEST(T8ZoneMoveOptionsPart2, ASelfMoveOutOfExileShufflesIntoALibrary)
{
    const QStringList reasons =
        linkReasons("ChangeZone | Defined$ Self | Origin$ Exile | Destination$ Library | Shuffle$ True");
    EXPECT_FALSE(has(reasons, "param:ChangeZone.Shuffle")) << reasons.join(',').toStdString();
}

TEST(T8ZoneMoveOptionsPart2, ASelfMoveOutOfExileStillRefusesShuffleOutsideALibrary)
{
    const QStringList reasons =
        linkReasons("ChangeZone | Defined$ Self | Origin$ Exile | Destination$ Hand | Shuffle$ True");
    EXPECT_TRUE(has(reasons, "param:ChangeZone.Shuffle")) << reasons.join(',').toStdString();
}
