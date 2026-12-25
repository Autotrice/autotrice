// t8-672: MakeCard `DefinedName$ TriggeredCard` is also read in a SpellCast trigger (Scalesoul Gnome): the spell that
// was cast is the card the duplicate copies. Other card references and a remembered made card stay manual.

#include <gtest/gtest.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

RNG_Abstract *rng = nullptr;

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
