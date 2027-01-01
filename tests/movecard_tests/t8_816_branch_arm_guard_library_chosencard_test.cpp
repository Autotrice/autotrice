// Branch arms that start in the library (a move of the remembered cards to hand or the library bottom) and a guard that
// reads ChosenCard from an earlier ChooseCard. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

namespace
{
const char *kHead =
    "Name:Test\nManaCost:B\nTypes:Sorcery\n"
    "A:SP$ PeekAndReveal | PeekAmount$ 9 | NoReveal$ True | RememberPeeked$ True | SubAbility$ Pick\n"
    "SVar:Pick:DB$ ChooseCard | Defined$ You | Amount$ 1 | Choices$ Card.Gate+IsRemembered | "
    "ChoiceZone$ Library | SubAbility$ MoveChosen\n"
    "SVar:MoveChosen:DB$ ChangeZone | Origin$ Library | Destination$ Battlefield | Defined$ ChosenCard | "
    "SubAbility$ DBBranch\n"
    "SVar:X:Count$Valid Gate.YouCtrl\n";

bool supported(const QString &gate, const QString &arms)
{
    const QString text =
        QString::fromLatin1(kHead) +
        QStringLiteral("SVar:DBBranch:DB$ Branch | BranchConditionSVar$ X | BranchConditionSVarCompare$ ") + gate +
        QStringLiteral(" | TrueSubAbility$ Hand | FalseSubAbility$ Bottom | SubAbility$ Clean\n") + arms +
        QStringLiteral("SVar:Clean:DB$ Cleanup | ClearRemembered$ True | ClearChosenCard$ True\n");
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return !s.abilities.empty() && s.abilities[0].supported;
}
} // namespace

TEST(BranchArmLibrary, ArmsMovingRememberedCardsOutOfTheLibraryAreSupported)
{
    EXPECT_TRUE(
        supported(QStringLiteral("GE9"),
                  QStringLiteral("SVar:Bottom:DB$ ChangeZoneAll | ChangeType$ Card.IsRemembered | Origin$ Library | "
                                 "Destination$ Library | LibraryPosition$ -1 | RandomOrder$ True\n"
                                 "SVar:Hand:DB$ ChangeZoneAll | ChangeType$ Card.IsRemembered | Origin$ Library | "
                                 "Destination$ Hand\n")));
}

TEST(BranchArmLibrary, ALibrarySearchArmStaysManual)
{
    EXPECT_FALSE(supported(
        QStringLiteral("GE9"),
        QStringLiteral("SVar:Bottom:DB$ ChangeZone | Origin$ Library | Destination$ Hand | ChangeType$ Card | "
                       "ChangeNum$ 1\n"
                       "SVar:Hand:DB$ ChangeZoneAll | ChangeType$ Card.IsRemembered | Origin$ Library | "
                       "Destination$ Hand\n")));
}

TEST(BranchArmLibrary, AnOrderedLibraryPlacementArmStaysManual)
{
    // Ordering the cards asks the owner while the arm is planned, before the Branch condition is read.
    EXPECT_FALSE(
        supported(QStringLiteral("GE9"),
                  QStringLiteral("SVar:Bottom:DB$ ChangeZoneAll | ChangeType$ Card.IsRemembered | Origin$ Library | "
                                 "Destination$ Library | LibraryPosition$ -1\n"
                                 "SVar:Hand:DB$ ChangeZoneAll | ChangeType$ Card.IsRemembered | Origin$ Library | "
                                 "Destination$ Hand\n")));
}
