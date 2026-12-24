// t8-671: MakeCard `DefinedName$ TriggeredCard` is read (Kithkin Brinefarer); the other card references stay manual.

#include <gtest/gtest.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

RNG_Abstract *rng = nullptr;

using namespace rules;

namespace
{
QStringList reasonsOf(const char *makeCard)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ") +
                         QString::fromLatin1(makeCard) + QLatin1Char('\n');
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    QStringList out;
    for (const auto &a : s.abilities) {
        out += a.reasons;
    }
    return out;
}
} // namespace

namespace
{
QStringList triggerReasonsOf(const char *mode)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Creature Kithkin\nPT:1/1\nT:Mode$ ") +
                         QString::fromLatin1(mode) +
                         QStringLiteral(" | TriggerZones$ Battlefield | Execute$ TrigMake\n"
                                        "SVar:TrigMake:DB$ MakeCard | Conjure$ True | DefinedName$ TriggeredCard | "
                                        "Zone$ Hand\n");
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    QStringList out;
    for (const auto &t : s.abilities) {
        out += t.reasons;
    }
    return out;
}
} // namespace

TEST(T8671MakeCard, DefinedNameTriggeredCardIsReadInATriggerThatRecordsACard)
{
    for (const char *mode : {"ChangesZone | Origin$ Library | Destination$ Hand | ValidCard$ Card.YouOwn",
                             "ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Card.Self"}) {
        const QStringList r = triggerReasonsOf(mode);
        EXPECT_FALSE(r.contains("param:MakeCard.DefinedName")) << mode;
        EXPECT_FALSE(r.contains("makecard:name")) << mode;
    }
}

TEST(T8671MakeCard, DefinedNameTriggeredCardIsRefusedWithoutATriggeringCard)
{
    // A spell has no triggering card, and neither has a phase trigger: the server would refuse at every resolve.
    EXPECT_TRUE(reasonsOf("MakeCard | Conjure$ True | DefinedName$ TriggeredCard | Zone$ Hand")
                    .contains("param:MakeCard.DefinedName"));
    EXPECT_TRUE(triggerReasonsOf("Phase | Phase$ Upkeep").contains("param:MakeCard.DefinedName"));
}

TEST(T8671MakeCard, OtherCardReferencesStayManual)
{
    EXPECT_TRUE(reasonsOf("MakeCard | Conjure$ True | DefinedName$ ChosenCard | Zone$ Hand")
                    .contains("param:MakeCard.DefinedName"));
}
