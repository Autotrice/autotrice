/**
 * @file t6u_library_hand_test.cpp
 * @brief u-library-hand: Dig / reveal / draw / discard / mill params and DigNum expressions read from shared seams.
 *
 * The Dig family's support checks live in effects/library_look.cpp and effects/dig_until.cpp; the generic
 * param/amount checks live in script_support.cpp. Made-up lines in Forge's script syntax.
 */

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList check(const QString &line, const QMap<QString, QString> &svars = {})
{
    return checkAbilityLink(ScriptAbility::parse(line), false, svars.isEmpty() ? nullptr : &svars);
}

bool supported(const QString &line, const QMap<QString, QString> &svars = {})
{
    return check(line, svars).isEmpty();
}

QMap<QString, QString> svars(std::initializer_list<QPair<QString, QString>> pairs)
{
    QMap<QString, QString> map;
    for (const auto &pair : pairs) {
        map.insert(pair.first, pair.second);
    }
    return map;
}
} // namespace

// The surveil's Amount defaults to 1, exactly like a Scry's ScryNum (the handler reads a missing Amount as 1).
TEST(T6uLibraryHand, SurveilWithoutAmountIsSurveilOne)
{
    EXPECT_EQ(check(QStringLiteral("SP$ Surveil")), QStringList{});
    EXPECT_EQ(check(QStringLiteral("SP$ Surveil | Amount$ 3")), QStringList{});
}

TEST(T6uLibraryHand, SurveilZeroOrUnreadableAmountStaysManual)
{
    EXPECT_TRUE(check(QStringLiteral("SP$ Surveil | Amount$ 0")).contains(QStringLiteral("expr:Surveil.Amount")));
    EXPECT_TRUE(
        check(QStringLiteral("SP$ Surveil | Amount$ NoSuchCount")).contains(QStringLiteral("expr:Surveil.Amount")));
}

// UnlessAI$ is an AI hint: the server asks the human payer, so any value is safe to accept.
TEST(T6uLibraryHand, MillUnlessAiHintIsAccepted)
{
    EXPECT_EQ(check(QStringLiteral("SP$ Mill | NumCards$ 2 | UnlessAI$ Never")), QStringList{});
}

// ReduceAmount$ belongs with ReduceCost$: the cost is priced where the ability is paid, not by the effect.
TEST(T6uLibraryHand, DrawReduceAmountIsACostParam)
{
    const QMap<QString, QString> vars = svars({{QStringLiteral("X"), QStringLiteral("Count$Valid Creature.YouCtrl")}});
    EXPECT_EQ(check(QStringLiteral("AB$ Draw | Cost$ 1 U | ReduceCost$ 1 U | ReduceAmount$ X"), vars), QStringList{});
}

// DIG-PARAMS: FromBottom$ looks at the bottom cards of the library.
TEST(T6uLibraryHand, DigFromBottomIsAccepted)
{
    EXPECT_EQ(check(QStringLiteral("SP$ Dig | DigNum$ 1 | ChangeNum$ All | FromBottom$ True | DestinationZone$ "
                                   "Exile")),
              QStringList{});
    EXPECT_TRUE(check(QStringLiteral("SP$ Dig | DigNum$ 1 | ChangeNum$ All | FromBottom$ Maybe | DestinationZone$ "
                                     "Exile"))
                    .contains(QStringLiteral("param:Dig.FromBottom")));
}

// DIG-PARAMS: DestZone2Optional$ asks before the rest goes to DestinationZone2$.
TEST(T6uLibraryHand, DigDestinationZone2OptionalIsAccepted)
{
    EXPECT_EQ(check(QStringLiteral("SP$ Dig | DigNum$ 1 | Reveal$ True | ChangeNum$ All | ChangeValid$ Creature | "
                                   "DestinationZone$ Hand | DestinationZone2$ Graveyard | DestZone2Optional$ True")),
              QStringList{});
}

// DIG-PARAMS: ExileWithCounters$ exiles the picked cards with a counter of that type.
TEST(T6uLibraryHand, DigExileWithCountersIsAccepted)
{
    EXPECT_EQ(check(QStringLiteral("SP$ Dig | DigNum$ 1 | ChangeNum$ All | DestinationZone$ Exile | "
                                   "ExileWithCounters$ COLLECTION")),
              QStringList{});
}

// DIG-AMOUNT: a DigNum the count parser can work out from the face's SVars is read at resolve.
TEST(T6uLibraryHand, DigNumComputedFromSVarIsAccepted)
{
    const QMap<QString, QString> vars = svars({{QStringLiteral("X"), QStringLiteral("Count$Valid Creature.YouCtrl")}});
    EXPECT_EQ(check(QStringLiteral("SP$ Dig | DigNum$ X | ChangeNum$ All | DestinationZone$ Hand"), vars),
              QStringList{});
}

// DIG-AMOUNT: `SVar$CostCountersRemoved` names another SVar of the face; the count parser follows it.
TEST(T6uLibraryHand, DigNumFollowsAnSVarNamingAnotherSVar)
{
    const QMap<QString, QString> vars = svars({{QStringLiteral("X"), QStringLiteral("SVar$CostCountersRemoved")},
                                               {QStringLiteral("CostCountersRemoved"), QStringLiteral("3")}});
    EXPECT_EQ(check(QStringLiteral("AB$ Dig | Cost$ 3 T SubCounter<All/EYEBALL> | DigNum$ X | ChangeNum$ 1 | "
                                   "DestinationZone$ Hand"),
                    vars),
              QStringList{});
}

// DIG-UNTIL: MinTotalCMC$ reveals until the revealed cards' total mana value reaches N.
TEST(T6uLibraryHand, DigUntilMinTotalCmcIsAccepted)
{
    EXPECT_EQ(check(QStringLiteral("SP$ DigUntil | Defined$ Opponent | Valid$ Card | FoundDestination$ Exile | "
                                   "RevealedDestination$ Exile | MinTotalCMC$ 5")),
              QStringList{});
}

// DIG-UNTIL: MaxRevealed$ caps the reveal (X read from the face's SVars).
TEST(T6uLibraryHand, DigUntilMaxRevealedIsAccepted)
{
    const QMap<QString, QString> vars = svars({{QStringLiteral("X"), QStringLiteral("2")}});
    EXPECT_EQ(check(QStringLiteral("AB$ DigUntil | Cost$ X T | ValidTgts$ Opponent | MaxRevealed$ X | Valid$ Artifact "
                                   "| RevealedDestination$ Graveyard | FoundDestination$ Battlefield | "
                                   "GainControl$ True"),
                    vars),
              QStringList{});
}

// DIG-UNTIL: the NoMoveFound / NoneFound* / ShuffleCondition shapes of Tunnel Vision.
TEST(T6uLibraryHand, DigUntilNoMoveFoundNoneFoundAndShuffleConditionAreAccepted)
{
    EXPECT_EQ(check(QStringLiteral("DB$ DigUntil | ValidTgts$ Player | Valid$ Card.NamedCard | NoMoveFound$ True | "
                                   "FoundDestination$ Library | FoundLibraryPosition$ 0 | RevealedDestination$ "
                                   "Graveyard | NoneFoundDestination$ Library | NoneFoundLibraryPosition$ 0 | "
                                   "Shuffle$ True | ShuffleCondition$ NoneFound")),
              QStringList{});
}

// T8-740: OptionalNoDestination$ names where a declined found card goes; the server routes it, but only beside
// OptionalFoundMove$.
TEST(T6uLibraryHand, DigUntilOptionalNoDestinationNeedsOptionalFoundMove)
{
    EXPECT_FALSE(check(QStringLiteral("DB$ DigUntil | Valid$ Aura | FoundDestination$ Battlefield | "
                                      "OptionalFoundMove$ True | OptionalNoDestination$ Hand | RevealedDestination$ "
                                      "Library | RevealedLibraryPosition$ -1 | RevealRandomOrder$ True"))
                     .contains(QStringLiteral("param:DigUntil.OptionalNoDestination")));
    EXPECT_TRUE(check(QStringLiteral("DB$ DigUntil | Valid$ Aura | FoundDestination$ Battlefield | "
                                     "OptionalNoDestination$ Hand"))
                    .contains(QStringLiteral("param:DigUntil.OptionalNoDestination")));
}
