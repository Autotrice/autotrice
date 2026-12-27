// A vote spliced after a link that asks its question at resolve time (a library search) would be asked while the chain
// is planned, before that question (CR 608.2c), so the cast is refused until slice 995b orders the prompts.
#include <QFile>
#include <QProcessEnvironment>
#include <QStringList>
#include <gtest/gtest.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>

RNG_Abstract *rng = nullptr;

namespace
{
QStringList reasonsOf(const QString &script)
{
    QStringList all;
    for (const auto &ability : rules::checkSupport(rules::CardScript::parse(script).faces.first()).abilities) {
        all << ability.reasons;
    }
    return all;
}

const char *kVote =
    "SVar:DBVote:DB$ Vote | Defined$ Player | Choices$ DBPlaneswalk,DBChaos | VoteTiedAbility$ DBChaos\n"
    "SVar:DBPlaneswalk:DB$ Planeswalk | SpellDescription$ Planeswalk\n"
    "SVar:DBChaos:DB$ ChaosEnsues | SpellDescription$ Chaos\n";
} // namespace

TEST(VoteAfterAskedLinkTest, PathOfTheAnimistRefusesBecauseItsVoteFollowsTheLibrarySearch)
{
    const QString folder = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    QFile file(folder + "/p/path_of_the_animist.txt");
    if (folder.isEmpty() || !file.open(QIODevice::ReadOnly)) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    const QStringList reasons = reasonsOf(QString::fromUtf8(file.readAll()));
    EXPECT_EQ(reasons, QStringList{"vote:after-asked-ChangeZone"});
}

TEST(VoteAfterAskedLinkTest, ALibrarySearchBeforeTheVoteRefusesWhateverTheLinksBetween)
{
    const QString script =
        QStringLiteral(
            "Name:Test Search Vote\nManaCost:1\nTypes:Sorcery\n"
            "A:SP$ ChangeZone | Origin$ Library | Destination$ Hand | ChangeType$ Land | SubAbility$ DBGain\n"
            "SVar:DBGain:DB$ GainLife | LifeAmount$ 1 | SubAbility$ DBVote\n") +
        kVote;
    EXPECT_EQ(reasonsOf(script), QStringList{"vote:after-asked-ChangeZone"});
}

TEST(VoteAfterAskedLinkTest, AVoteWithNoEarlierQuestionStaysSupported)
{
    const QString script = QStringLiteral("Name:Test Plain Vote\nManaCost:1\nTypes:Sorcery\n"
                                          "A:SP$ GainLife | LifeAmount$ 2 | SubAbility$ DBSpace\n"
                                          "SVar:DBSpace:DB$ BlankLine | SubAbility$ DBVote\n") +
                           kVote;
    EXPECT_EQ(reasonsOf(script), QStringList{});
}
