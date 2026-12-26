// ChangeNum$ 1 beside Defined$ / on ChangeZoneAll, and DigMultiple ChooseAmount$ 1: literal one-card amounts that
// restate what the move already does. Larger or computed amounts stay refused.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList reasonsOf(const char *script)
{
    const FaceSupport s = checkSupport(CardScript::parse(QString::fromLatin1(script)).faces[0]);
    QStringList out;
    for (const auto &a : s.abilities) {
        out << a.reasons;
    }
    return out;
}

bool has(const QStringList &r, const char *tag)
{
    return r.contains(QString::fromLatin1(tag));
}

const char *kLembas = "Name:Lembas\nManaCost:1\nTypes:Artifact\n"
                      "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Card.Self | "
                      "Execute$ ShuffleCard\n"
                      "SVar:ShuffleCard:DB$ ChangeZone | Origin$ Graveyard | Destination$ Library | "
                      "Defined$ TriggeredNewCardLKICopy | ChangeNum$ 1 | Shuffle$ True | Mandatory$ True\n";
const char *kLorcan =
    "Name:Lorcan\nManaCost:5 B B\nTypes:Creature Devil\nPT:6/6\n"
    "T:Mode$ ChangesZone | Origin$ Any | Destination$ Graveyard | ValidCard$ Creature.!token+OppOwn | "
    "TriggerZones$ Battlefield | Execute$ TrigReanimate\n"
    "SVar:TrigReanimate:AB$ ChangeZone | Cost$ PayLife<X> | Defined$ TriggeredCard | "
    "Origin$ Graveyard | Destination$ Battlefield | GainControl$ True | ChangeNum$ 1\n"
    "SVar:X:TriggeredCard$CardManaCost\n";
const char *kBigNum = "Name:Many\nManaCost:1\nTypes:Artifact\n"
                      "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Card.Self | "
                      "Execute$ Back\n"
                      "SVar:Back:DB$ ChangeZone | Origin$ Graveyard | Destination$ Library | "
                      "Defined$ TriggeredNewCardLKICopy | ChangeNum$ 2 | Mandatory$ True\n";
const char *kBone = "Name:Bone\nManaCost:2 B\nTypes:Creature Skeleton\nPT:1/1\n"
                    "T:Mode$ AttackerUnblocked | ValidCard$ Card.Self | TriggerZones$ Battlefield | Execute$ DBC\n"
                    "SVar:DBC:DB$ ChangeZoneAll | Origin$ Graveyard | Destination$ Battlefield | "
                    "ChangeType$ Creature.TopGraveyardCreature+DefenderCtrl | GainControl$ True | ChangeNum$ 1\n";
const char *kAllNum = "Name:Sweep\nManaCost:2 B\nTypes:Sorcery\n"
                      "A:SP$ ChangeZoneAll | Origin$ Graveyard | Destination$ Hand | ChangeType$ Creature | "
                      "ChangeNum$ 3\n";
const char *kDigOne = "Name:Pick\nManaCost:4 G\nTypes:Sorcery\n"
                      "A:SP$ DigMultiple | DigNum$ 7 | Reveal$ True | ChangeValid$ Card.withFlying,Card.withHaste | "
                      "SourceZone$ Library | ChooseAmount$ 1 | DestinationZone$ Hand | DestinationZone2$ Graveyard\n";
const char *kDigOneChosen =
    "Name:Pick1\nManaCost:4 G\nTypes:Sorcery\n"
    "A:SP$ DigMultiple | DigNum$ 7 | Reveal$ True | ChangeValid$ Card.withFlying,Card.withHaste | "
    "SourceZone$ Library | ChooseAmount$ 1 | ChosenZone$ Hand | DestinationZone$ Hand | DestinationZone2$ Graveyard\n";
const char *kAllOneOther = "Name:Sweep1\nManaCost:2 B\nTypes:Sorcery\n"
                           "A:SP$ ChangeZoneAll | Origin$ Graveyard | Destination$ Hand | ChangeType$ Creature | "
                           "ChangeNum$ 1\n";
const char *kRememberedOne =
    "Name:Rem\nManaCost:1\nTypes:Artifact\n"
    "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Card.Self | "
    "Execute$ Back\n"
    "SVar:Back:DB$ ChangeZone | Origin$ Graveyard | Destination$ Library | "
    "Defined$ Remembered | ChangeNum$ 1 | Mandatory$ True\n";
const char *kDigTwo = "Name:Pick2\nManaCost:4 G\nTypes:Sorcery\n"
                      "A:SP$ DigMultiple | DigNum$ 7 | Reveal$ True | ChangeValid$ Card.withFlying,Card.withHaste | "
                      "SourceZone$ Library | ChooseAmount$ 2 | DestinationZone$ Hand | DestinationZone2$ Graveyard\n";
} // namespace

TEST(T8293ChangeNumOne, DefinedMoveWithRedundantChangeNumIsRead)
{
    EXPECT_FALSE(has(reasonsOf(kLembas), "param:ChangeZone.ChangeNum")) << reasonsOf(kLembas).join(",").toStdString();
    EXPECT_FALSE(has(reasonsOf(kLorcan), "param:ChangeZone.ChangeNum")) << reasonsOf(kLorcan).join(",").toStdString();
}

TEST(T8293ChangeNumOne, DefinedMoveOfSeveralCardsStaysRefused)
{
    EXPECT_FALSE(reasonsOf(kBigNum).isEmpty());
    // A Defined$ that can name several cards moves them all: ChangeNum$ 1 does not limit it.
    EXPECT_TRUE(has(reasonsOf(kRememberedOne), "param:ChangeZone.ChangeNum"))
        << reasonsOf(kRememberedOne).join(",").toStdString();
}

TEST(T8293ChangeNumOne, ChangeZoneAllLiteralOneIsRead)
{
    EXPECT_FALSE(has(reasonsOf(kBone), "param:ChangeZoneAll.ChangeNum")) << reasonsOf(kBone).join(",").toStdString();
    EXPECT_TRUE(has(reasonsOf(kAllNum), "param:ChangeZoneAll.ChangeNum"));
    // The mass move ignores ChangeNum$: only a selector naming one card makes the 1 a restatement.
    EXPECT_TRUE(has(reasonsOf(kAllOneOther), "param:ChangeZoneAll.ChangeNum"));
}

TEST(T8293ChangeNumOne, DigMultipleChooseAmountOne)
{
    // ChooseAmount$ 1 is read only beside ChosenZone$; alone the resolver would take one per kind, so it stays refused.
    EXPECT_FALSE(has(reasonsOf(kDigOneChosen), "param:DigMultiple.ChooseAmount"))
        << reasonsOf(kDigOneChosen).join(",").toStdString();
    EXPECT_TRUE(has(reasonsOf(kDigOne), "param:DigMultiple.ChooseAmount"));
    EXPECT_TRUE(has(reasonsOf(kDigTwo), "param:DigMultiple.ChooseAmount"));
}
