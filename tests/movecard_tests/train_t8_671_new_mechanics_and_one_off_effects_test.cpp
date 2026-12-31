// t8-671: MakeCard `DefinedName$ TriggeredCard` is read (Kithkin Brinefarer); the other card references stay manual.

#include <gtest/gtest.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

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

namespace
{
QStringList chosenReasons(const char *makeCardParams)
{
    const QString text =
        QStringLiteral("Name:Test\nManaCost:1\nTypes:Creature Illusion\nPT:1/1\n"
                       "A:AB$ ChooseCard | Cost$ U | ActivationZone$ Hand | Mandatory$ True | ChoiceZone$ Hand | "
                       "Choices$ Creature.YouOwn | Amount$ 1 | SubAbility$ DBConjure\n"
                       "SVar:DBConjure:DB$ MakeCard | Conjure$ True | DefinedName$ ChosenCard | Zone$ Hand") +
        QString::fromLatin1(makeCardParams) +
        QStringLiteral(" | SubAbility$ DBCleanup\n"
                       "SVar:DBCleanup:DB$ Cleanup | ClearChosenCard$ True\n");
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    QStringList out;
    for (const auto &a : s.abilities) {
        out += a.reasons;
    }
    return out;
}
} // namespace

TEST(T8671MakeCard, DefinedNameChosenCardIsReadAfterAChooseCardLink)
{
    const QStringList r = chosenReasons("");
    EXPECT_FALSE(r.contains("param:MakeCard.DefinedName")) << r.join(",").toStdString();
    EXPECT_FALSE(r.contains("makecard:name")) << r.join(",").toStdString();
}

TEST(T8671MakeCard, DefinedNameChosenCardStaysManualWhenTheMadeCardIsRemembered)
{
    EXPECT_TRUE(chosenReasons(" | RememberMade$ True").contains("param:MakeCard.DefinedName"));
}

namespace
{
QStringList chosenReasonsWith(const QString &chooseParams, const QString &extraLine = QString())
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Creature Illusion\nPT:1/1\n"
                                        "A:AB$ ChooseCard | Cost$ U | ActivationZone$ Hand | Mandatory$ True | "
                                        "ChoiceZone$ Hand | Choices$ Creature.YouOwn | ") +
                         chooseParams +
                         QStringLiteral(" | SubAbility$ DBConjure\n"
                                        "SVar:DBConjure:DB$ MakeCard | Conjure$ True | DefinedName$ ChosenCard | "
                                        "Zone$ Hand | SubAbility$ DBCleanup\n"
                                        "SVar:DBCleanup:DB$ Cleanup | ClearChosenCard$ True\n") +
                         extraLine;
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    QStringList out;
    for (const auto &a : s.abilities) {
        out += a.reasons;
    }
    return out;
}
} // namespace

TEST(T8671MakeCard, DefinedNameChosenCardStaysManualBehindAMultiPickChooseCard)
{
    EXPECT_FALSE(chosenReasonsWith("Amount$ 1").contains("param:MakeCard.DefinedName"));
    EXPECT_TRUE(chosenReasonsWith("Amount$ 2").contains("param:MakeCard.DefinedName"));
    EXPECT_TRUE(chosenReasonsWith("Amount$ X").contains("param:MakeCard.DefinedName"));
    EXPECT_TRUE(chosenReasonsWith("Amount$ 1 | ChooseEach$ Creature & Land").contains("param:MakeCard.DefinedName"));
    EXPECT_TRUE(chosenReasonsWith("Amount$ 1 | Defined$ Player").contains("param:MakeCard.DefinedName"));
}

TEST(T8671MakeCard, DefinedNameChosenCardIsNotProducedByUnrelatedRememberedMemory)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Creature Illusion\nPT:1/1\n"
                                        "A:AB$ Draw | Cost$ U | RememberDrawn$ True | SubAbility$ DBConjure\n"
                                        "SVar:DBConjure:DB$ MakeCard | Conjure$ True | DefinedName$ ChosenCard | "
                                        "Zone$ Hand\n");
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    QStringList out;
    for (const auto &a : s.abilities) {
        out += a.reasons;
    }
    EXPECT_TRUE(out.contains("param:MakeCard.DefinedName"));
}
