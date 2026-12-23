// T6-LIBPOS-SHUFFLE: `Shuffle` / `NoShuffle` combinations on a ChangeZone library search.
// The search handler reads `Shuffle$ False` and `NoShuffle$ True` itself (it does not shuffle); the final ChangeZone
// check settles them once for every shape instead of demanding that a later link shuffle.
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
FaceSupport support(const char *ability, const char *extra = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ") + QString::fromLatin1(ability) +
                         QLatin1Char('\n') + QString::fromLatin1(extra);
    return checkSupport(CardScript::parse(text).faces[0]);
}

bool supported(const char *ability, const char *extra = "")
{
    const FaceSupport s = support(ability, extra);
    return s.abilities.size() == 1 && s.abilities[0].supported;
}

QStringList reasons(const char *ability, const char *extra = "")
{
    const FaceSupport s = support(ability, extra);
    return s.abilities.isEmpty() ? QStringList() : s.abilities[0].reasons;
}
} // namespace

TEST(T6LibposShuffle, SearchShuffleFalseWithoutALaterShuffleIsSupported)
{
    // Nissa's Pilgrimage, Ruin in Their Wake: the search picks the cards, the later links move the remembered picks,
    // and no link shuffles afterwards. The handler honours Shuffle$ False, so nothing is lost.
    EXPECT_TRUE(supported("ChangeZone | Origin$ Library | Destination$ Hand | ChangeType$ Card | Shuffle$ False"));
    EXPECT_TRUE(supported("ChangeZone | Origin$ Library | Destination$ Battlefield | ChangeType$ Land.Basic | "
                          "Tapped$ True | Shuffle$ False"));
}

TEST(T6LibposShuffle, SearchNoShuffleTrueWithoutALaterShuffleIsSupported)
{
    // Boreas Charger: a search that leaves the library alone; the script simply does not shuffle.
    EXPECT_TRUE(supported("ChangeZone | Origin$ Library | Destination$ Hand | ChangeType$ Plains.YouCtrl | "
                          "ChangeNum$ 1 | NoShuffle$ True"));
}

TEST(T6LibposShuffle, SearchShuffleFalseThenRememberedFollowUpsAreSupported)
{
    // Archdruid's Charm: reveal a card, leave it in the library, then move it out by the remembered name.
    EXPECT_TRUE(
        supported("ChangeZone | Origin$ Library | Destination$ Library | ChangeType$ Creature,Land | ChangeNum$ 1 | "
                  "Reveal$ True | Shuffle$ False | RememberChanged$ True | SubAbility$ DBChangeZone",
                  "SVar:DBChangeZone:DB$ ChangeZone | Defined$ Remembered | Origin$ Library | Destination$ Hand | "
                  "ForgetChanged$ True\n"));
}

TEST(T6LibposShuffle, NoShuffleIsReadEvenWhenAnotherParameterStaysManual)
{
    // Tezzeret's Reckoning / Junkyard Scrapper: both the random exile pick (#2763) and the shuffle parameter are read.
    const QStringList read =
        reasons("ChangeZone | Origin$ Library | Destination$ Exile | ChangeType$ Card | ChangeNum$ 1 | Hidden$ True | "
                "AtRandom$ True | NoShuffle$ True | Mandatory$ True | NoLooking$ True | RememberChanged$ True");
    EXPECT_FALSE(read.contains(QStringLiteral("zone:ChangeZone.NoShuffle"))) << read.join(',').toStdString();
    EXPECT_FALSE(read.contains(QStringLiteral("param:ChangeZone.AtRandom"))) << read.join(',').toStdString();
    // A random pick with an opponent as its chooser is still manual, but the shuffle parameter is not what blocks it.
    const QStringList r =
        reasons("ChangeZone | Origin$ Library | Destination$ Exile | ChangeType$ Card | ChangeNum$ 1 | Hidden$ True | "
                "AtRandom$ True | NoShuffle$ True | Mandatory$ True | NoLooking$ True | RememberChanged$ True | "
                "Chooser$ Opponent");
    EXPECT_FALSE(r.contains(QStringLiteral("zone:ChangeZone.NoShuffle"))) << r.join(',').toStdString();
    EXPECT_TRUE(r.contains(QStringLiteral("param:ChangeZone.AtRandom"))) << r.join(',').toStdString();
}

TEST(T6LibposShuffle, ShuffleFalseAfterAOneSidedBranchIsSupported)
{
    // One branch of the follow-up does not shuffle: the search itself still does not shuffle, as the script says.
    EXPECT_TRUE(supported(
        "ChangeZone | Origin$ Library | Destination$ Hand | ChangeType$ Card | Shuffle$ False | SubAbility$ DBBranch",
        "SVar:Y:Count$Valid Creature.YouCtrl\n"
        "SVar:DBBranch:DB$ Branch | BranchConditionSVar$ Y | TrueSubAbility$ DBTrue | FalseSubAbility$ DBNothing\n"
        "SVar:DBTrue:DB$ Shuffle\n"
        "SVar:DBNothing:DB$ Nothing\n"));
}

TEST(T6LibposShuffle, UnreadShuffleValuesStayManual)
{
    EXPECT_FALSE(supported("ChangeZone | Origin$ Library | Destination$ Hand | ChangeType$ Card | Shuffle$ Maybe"));
    EXPECT_FALSE(supported("ChangeZone | Origin$ Library | Destination$ Hand | ChangeType$ Card | NoShuffle$ Maybe"));
}
