// t8-672: MakeCard `DefinedName$ TriggeredCard` is also read in a SpellCast trigger (Scalesoul Gnome): the spell that
// was cast is the card the duplicate copies. Other card references and a remembered made card stay manual.

#include <gtest/gtest.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

using namespace rules;

namespace
{
QStringList triggerReasons(const char *trigger, const char *makeCard)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Creature Gnome\nPT:1/1\nT:") +
                         QString::fromLatin1(trigger) +
                         QStringLiteral(" | TriggerZones$ Battlefield | Execute$ TrigMake\nSVar:TrigMake:DB$ ") +
                         QString::fromLatin1(makeCard) + QLatin1Char('\n');
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    QStringList out;
    for (const auto &t : s.abilities) {
        out += t.reasons;
    }
    return out;
}

const char *kSpellCast = "Mode$ SpellCast | ValidCard$ Card.wasCastFromExile+!token | ValidActivatingPlayer$ You";
} // namespace

TEST(T8672MakeCard, TriggeredCardIsReadInASpellCastTrigger)
{
    const QStringList r =
        triggerReasons(kSpellCast, "MakeCard | Conjure$ True | DefinedName$ TriggeredCard | Zone$ Hand");
    EXPECT_FALSE(r.contains("param:MakeCard.DefinedName")) << r.join(",").toStdString();
    EXPECT_FALSE(r.contains("makecard:name")) << r.join(",").toStdString();
}

TEST(T8672MakeCard, TriggeredCardInASpellCastTriggerStillNeedsAZoneAndConjure)
{
    EXPECT_TRUE(triggerReasons(kSpellCast, "MakeCard | Conjure$ True | DefinedName$ TriggeredCard")
                    .contains("zone:MakeCard.none"));
    EXPECT_TRUE(triggerReasons(kSpellCast, "MakeCard | DefinedName$ TriggeredCard | Zone$ Hand")
                    .contains("makecard:not-conjure"));
}

TEST(T8672MakeCard, RememberedMadeCardAndOtherReferencesStayManualInASpellCastTrigger)
{
    EXPECT_TRUE(
        triggerReasons(kSpellCast,
                       "MakeCard | Conjure$ True | DefinedName$ TriggeredCard | Zone$ Hand | RememberMade$ True")
            .contains("param:MakeCard.DefinedName"));
    EXPECT_TRUE(triggerReasons(kSpellCast, "MakeCard | Conjure$ True | DefinedName$ Remembered | Zone$ Hand")
                    .contains("param:MakeCard.DefinedName"));
}

TEST(T8672MakeCard, TriggeredCardStaysManualWithoutATriggerThatRecordsACard)
{
    EXPECT_TRUE(triggerReasons("Mode$ Phase | Phase$ Upkeep",
                               "MakeCard | Conjure$ True | DefinedName$ TriggeredCard | Zone$ Hand")
                    .contains("param:MakeCard.DefinedName"));
}

namespace
{
QStringList cardReasons(const char *text)
{
    const FaceSupport s = checkSupport(CardScript::parse(QString::fromLatin1(text)).faces[0]);
    QStringList out;
    for (const auto &t : s.abilities) {
        out += t.reasons;
    }
    return out;
}
} // namespace

TEST(T8672MakeCard, KithkinBrinefarerLibraryToHandTriggerLeavesTheDump)
{
    const QStringList r = cardReasons(
        "Name:Kithkin Brinefarer\nManaCost:2 W\nTypes:Creature Kithkin\nPT:2/3\n"
        "T:Mode$ ChangesZone | Origin$ Library | Destination$ Hand | ValidCard$ Kithkin.YouOwn | TriggerZones$ "
        "Battlefield | Execute$ TrigConjure\n"
        "SVar:TrigConjure:DB$ MakeCard | Conjure$ True | DefinedName$ TriggeredCard | Zone$ Hand\n");
    EXPECT_TRUE(r.isEmpty()) << r.join(",").toStdString();
}

TEST(T8672MakeCard, ReplicatingTerrorRememberedSacrificeLeavesTheDump)
{
    const QStringList r = cardReasons(
        "Name:Replicating Terror\nManaCost:3 B\nTypes:Sorcery\n"
        "A:SP$ Sacrifice | Defined$ Opponent | SacValid$ Creature.!token | RememberSacrificed$ True | SubAbility$ "
        "DBConjure\n"
        "SVar:DBConjure:DB$ MakeCard | DefinedName$ Remembered | Conjure$ True | Zone$ Graveyard | SubAbility$ "
        "DBCleanup\n"
        "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n");
    EXPECT_TRUE(r.isEmpty()) << r.join(",").toStdString();
}

TEST(T8672MakeCard, RememberedDefinedNameStaysManualWithoutAnEarlierRemembering)
{
    const QStringList r = cardReasons("Name:Test\nManaCost:3 B\nTypes:Sorcery\n"
                                      "A:SP$ MakeCard | DefinedName$ Remembered | Conjure$ True | Zone$ Graveyard\n");
    EXPECT_TRUE(r.contains("param:MakeCard.DefinedName")) << r.join(",").toStdString();
}

TEST(T8672MakeCard, RememberedDefinedNameStillNeedsConjureAndAZone)
{
    const QStringList r = cardReasons(
        "Name:Test\nManaCost:3 B\nTypes:Sorcery\n"
        "A:SP$ Sacrifice | Defined$ Opponent | SacValid$ Creature | RememberSacrificed$ True | SubAbility$ DBM\n"
        "SVar:DBM:DB$ MakeCard | DefinedName$ Remembered\n");
    EXPECT_TRUE(r.contains("makecard:not-conjure")) << r.join(",").toStdString();
    EXPECT_TRUE(r.contains("zone:MakeCard.none")) << r.join(",").toStdString();
}
