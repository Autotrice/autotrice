// Vote counts: StoreVoteNum and Vote Defined voter forms.
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>
#include <string>

using namespace rules;

namespace
{
bool supported(const char *ability, const char *extra = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ") + QString::fromLatin1(ability) +
                         QLatin1Char('\n') + QString::fromLatin1(extra);
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return s.abilities.size() == 1 && s.abilities[0].supported;
}
const char *kBranches = "SVar:DBA:DB$ GainLife | Defined$ You | LifeAmount$ VoteNum | SpellDescription$ A\n"
                        "SVar:DBB:DB$ LoseLife | Defined$ Opponent | LifeAmount$ SVar$VoteNum/Times.2 | "
                        "SpellDescription$ B";
} // namespace

TEST(VoteCountsSpecTest, StoreVoteNumLetsEachBranchReadItsCount)
{
    EXPECT_TRUE(supported("Vote | Defined$ Player | Choices$ DBA,DBB | StoreVoteNum$ True", kBranches));
}

TEST(VoteCountsSpecTest, VoteNumIsUnreadableWithoutStoreVoteNum)
{
    EXPECT_FALSE(supported("Vote | Defined$ Player | Choices$ DBA,DBB", kBranches));
}

TEST(VoteCountsSpecTest, StoreVoteNumMustBeTrue)
{
    EXPECT_FALSE(supported("Vote | Defined$ Player | Choices$ DBA,DBB | StoreVoteNum$ False", kBranches));
}

TEST(VoteCountsSpecTest, TieAbilityHasNoVoteNum)
{
    const char *tie = "Vote | Defined$ Player | Choices$ DBA,DBB | StoreVoteNum$ True | VoteTiedAbility$ DBT";
    // The tie branch has no count of its own: reading VoteNum there is refused, while the choices still read theirs.
    EXPECT_TRUE(
        supported(tie, (std::string(kBranches) + "\nSVar:DBT:DB$ GainLife | Defined$ You | LifeAmount$ 2").c_str()));
    EXPECT_FALSE(supported(
        tie, (std::string(kBranches) + "\nSVar:DBT:DB$ GainLife | Defined$ You | LifeAmount$ VoteNum").c_str()));
}

TEST(VoteCountsSpecTest, VoterFormsOtherThanPlayer)
{
    EXPECT_TRUE(supported("Vote | Defined$ Opponent | Choices$ DBA,DBB | StoreVoteNum$ True", kBranches));
    EXPECT_TRUE(supported("Vote | Defined$ You | Choices$ DBA,DBB | StoreVoteNum$ True", kBranches));
    EXPECT_FALSE(supported("Vote | Defined$ Bogus | Choices$ DBA,DBB | StoreVoteNum$ True", kBranches));
}

TEST(VoteCountsSpecTest, EachVoteChecksEachChoiceAsAPassOverItsVoter)
{
    // Expropriate's shape (#2255): each choice runs once per vote as a RepeatEach over the voter, including the
    // money choice that takes a permanent owned by the voter.
    const char *expropriate =
        "SVar:DBTime:DB$ AddTurn | Defined$ You | NumTurns$ 1 | SpellDescription$ Time\n"
        "SVar:DBMoney:DB$ ChooseCard | Defined$ You | Choices$ Permanent.RememberedPlayerOwn | Mandatory$ True | "
        "SubAbility$ DBControl | SpellDescription$ Money\n"
        "SVar:DBControl:DB$ GainControl | Defined$ ChosenCard | NewController$ You\n";
    EXPECT_TRUE(supported("Vote | Defined$ Player | Choices$ DBTime,DBMoney | EachVote$ True", expropriate));
}

TEST(VoteCountsSpecTest, SecretVotesAreSupportedAndCardVotesStayManual)
{
    EXPECT_TRUE(
        supported("Vote | Defined$ Player | Choices$ DBA,DBB | StoreVoteNum$ True | Secretly$ True", kBranches));
    // VotePlayer$ (voting for a player) is deferred to a later slice: it stays manual here.
    EXPECT_FALSE(supported("Vote | Defined$ Player | VotePlayer$ Player | StoreVoteNum$ True", kBranches));
    EXPECT_FALSE(supported("Vote | Defined$ Player | Choices$ DBA,DBB | VoteCard$ Creature", kBranches));
}
