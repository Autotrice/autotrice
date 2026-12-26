// t6-choices-pick-params: the pick a RemoveCounter may carry (Choices$, ChoiceZone$, ChoiceAmount$,
// MinChoiceAmount$, ChoiceOptional$) and the shapes that stay manual (a kind list, DividedAsYouChoose$, ChoiceNum$).
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList reasonsFor(const char *ability, const char *extra = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ") + QString::fromLatin1(ability) +
                         QLatin1Char('\n') + QString::fromLatin1(extra);
    const FaceSupport support = checkSupport(CardScript::parse(text).faces[0]);
    return support.abilities.isEmpty() ? QStringList() : support.abilities.first().reasons;
}

bool supported(const char *ability, const char *extra = "")
{
    return reasonsFor(ability, extra).isEmpty();
}

std::string joined(const QStringList &reasons)
{
    return reasons.join(QStringLiteral(", ")).toStdString();
}
} // namespace

TEST(ChoicesPickParamsT6, RemoveCounterPicksPermanents)
{
    // Galloping Lizrog: pick any number of creatures, take any counters off each.
    EXPECT_TRUE(supported("RemoveCounter | Choices$ Creature.YouCtrl+counters_GE1_P1P1 | ChoiceOptional$ True | "
                          "CounterType$ P1P1 | CounterNum$ Any | RememberAmount$ True"))
        << joined(reasonsFor("RemoveCounter | Choices$ Creature.YouCtrl+counters_GE1_P1P1 | ChoiceOptional$ True | "
                             "CounterType$ P1P1 | CounterNum$ Any | RememberAmount$ True"));
    // A fixed number per picked permanent, with a cap and a minimum.
    EXPECT_TRUE(supported("RemoveCounter | Choices$ Creature.YouCtrl | CounterType$ STUN | CounterNum$ 2 | "
                          "ChoiceAmount$ 3 | MinChoiceAmount$ 0"))
        << joined(reasonsFor("RemoveCounter | Choices$ Creature.YouCtrl | CounterType$ STUN | CounterNum$ 2 | "
                             "ChoiceAmount$ 3 | MinChoiceAmount$ 0"));
    // Naming the battlefield as the pool is the default.
    EXPECT_TRUE(supported("RemoveCounter | Choices$ Creature.OppCtrl | ChoiceZone$ Battlefield | "
                          "CounterType$ P1P1 | CounterNum$ 1"))
        << joined(reasonsFor("RemoveCounter | Choices$ Creature.OppCtrl | ChoiceZone$ Battlefield | "
                             "CounterType$ P1P1 | CounterNum$ 1"));
}

TEST(ChoicesPickParamsT6, RemoveCounterPickShapesThatStayManual)
{
    // The pool is the battlefield: another zone is not read.
    EXPECT_TRUE(reasonsFor("RemoveCounter | Choices$ Card.YouOwn | ChoiceZone$ Graveyard | CounterType$ P1P1 | "
                           "CounterNum$ 1")
                    .contains(QStringLiteral("param:RemoveCounter.ChoiceZone")));
    // Any kind is read (the kind is picked from what the permanent holds); a kind list is not one kind.
    EXPECT_FALSE(reasonsFor("RemoveCounter | Choices$ Creature.YouCtrl | CounterType$ Any | CounterNum$ 2")
                     .contains(QStringLiteral("param:RemoveCounter.Choices")));
    EXPECT_TRUE(reasonsFor("RemoveCounter | Choices$ Permanent.YouCtrl | CounterType$ P1P1,CHARGE | "
                           "CounterNum$ 2")
                    .contains(QStringLiteral("param:RemoveCounter.Choices")));
    // Only True is understood.
    EXPECT_TRUE(reasonsFor("RemoveCounter | Choices$ Creature.YouCtrl | CounterType$ P1P1 | CounterNum$ 1 | "
                           "ChoiceOptional$ False")
                    .contains(QStringLiteral("param:RemoveCounter.ChoiceOptional")));
    // A split total and a pick number are not read yet.
    EXPECT_TRUE(reasonsFor("RemoveCounter | Choices$ Creature.YouCtrl | CounterType$ P1P1 | CounterNum$ 2 | "
                           "DividedAsYouChoose$ 2")
                    .contains(QStringLiteral("param:RemoveCounter.DividedAsYouChoose")));
    EXPECT_TRUE(reasonsFor("RemoveCounter | Choices$ Creature.YouCtrl | CounterType$ P1P1 | CounterNum$ 2 | "
                           "ChoiceNum$ 1")
                    .contains(QStringLiteral("param:RemoveCounter.ChoiceNum")));
}

TEST(ChoicesPickParamsT6, ThePickIsRemoveCounterOnly)
{
    // MoveCounter's own forms are unchanged: a Choices$ pool is not read there.
    EXPECT_TRUE(reasonsFor("MoveCounter | Choices$ Creature.YouCtrl | CounterType$ P1P1 | CounterNum$ 1")
                    .contains(QStringLiteral("param:MoveCounter.Choices")));
}
