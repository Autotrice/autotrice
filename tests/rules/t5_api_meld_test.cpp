// MELD: the Meld API reads the melded pair (Name/Primary/Secondary) through SetStateSpec, so a well-formed meld
// link no longer blocks its card. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{

FaceSupport supportOf(const QString &text)
{
    return checkSupport(CardScript::parse(text).faces[0]);
}

/// The reasons of the one ability a made-up face holds.
QStringList reasonsOf(const QString &ability, const QString &extra = {})
{
    const QString text =
        QStringLiteral("Name:Test Melder\nManaCost:3\nTypes:Creature\n") + ability + QLatin1Char('\n') + extra;
    const FaceSupport support = supportOf(text);
    return support.abilities.isEmpty() ? QStringList{QStringLiteral("no ability")} : support.abilities[0].reasons;
}

const char *kPair = "Name$ Test Big | Primary$ Test Left | Secondary$ Test Right";

} // namespace

TEST(T5ApiMeld, ReadsTheMeldedPair)
{
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse(QStringLiteral("DB$ Meld | ") + QString::fromLatin1(kPair))),
              QStringList{});
    EXPECT_NE(EffectRegistry::instance().find(QStringLiteral("Meld")), nullptr);
}

TEST(T5ApiMeld, ReadsTheMeldOnlyParameters)
{
    // SecondaryType$ is the secondary card's type in the melded permanent; Tapped$/Attacking$ describe where the
    // melded permanent ends up.
    EXPECT_EQ(reasonsOf(QStringLiteral("A:AB$ Meld | Cost$ 3 | ") + QString::fromLatin1(kPair) +
                        QStringLiteral(" | SecondaryType$ Land | Tapped$ True | Attacking$ True")),
              QStringList{});
}

TEST(T5ApiMeld, ReadsAnActivationGateWhenItCanBeMeasured)
{
    EXPECT_EQ(reasonsOf(QStringLiteral("A:AB$ Meld | Cost$ 7 | ConditionPresent$ Card.Self+YouCtrl+YouOwn | "
                                       "ConditionCheckSVar$ X | SorcerySpeed$ True | ") +
                            QString::fromLatin1(kPair),
                        QStringLiteral("SVar:X:Count$Valid Artifact.YouCtrl\n")),
              QStringList{});
    // The gate's SVar is unknown: the activation condition can't be measured.
    EXPECT_FALSE(
        reasonsOf(QStringLiteral("A:AB$ Meld | ConditionCheckSVar$ X | ") + QString::fromLatin1(kPair)).isEmpty());
}

TEST(T5ApiMeld, RefusesAnIncompleteOrUnknownPair)
{
    EXPECT_TRUE(reasonsOf(QStringLiteral("A:AB$ Meld | Name$ Only")).contains(QStringLiteral("param:Meld.incomplete")));
    EXPECT_TRUE(reasonsOf(QStringLiteral("A:AB$ Meld | ") + QString::fromLatin1(kPair) + QStringLiteral(" | Bogus$ 1"))
                    .contains(QStringLiteral("param:SetState.Bogus")));
    // The pair is named by the parameters, not by Defined$.
    EXPECT_TRUE(reasonsOf(QStringLiteral("A:AB$ Meld | Defined$ Self | ") + QString::fromLatin1(kPair))
                    .contains(QStringLiteral("param:Meld.Defined")));
}

TEST(T5ApiMeld, DoesNotClaimTheSetStateModeMeld)
{
    // Meld is its own API; SetState has no Mode$ Meld.
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse(QStringLiteral("DB$ SetState | Mode$ Meld"))).isEmpty());
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse(QStringLiteral("DB$ SetState | Mode$ Unspecialize"))).isEmpty());
}

TEST(T5ApiMeld, ReadsTheMeldLineOfATwoFaceMeldCard)
{
    // The shape the server resolves: the melded card is the ALTERNATE face and the line names the pair.
    const QString text =
        QStringLiteral("Name:Test Left\nManaCost:3\nTypes:Creature\nA:AB$ Meld | Cost$ 3 | ") +
        QString::fromLatin1(kPair) +
        QStringLiteral("\nAlternateMode:Meld\n\nALTERNATE\n\nName:Test Big\nTypes:Creature\nPT:9/10\n");
    const FaceSupport support = supportOf(text);
    ASSERT_EQ(support.abilities.size(), 1);
    EXPECT_EQ(support.abilities[0].reasons, QStringList{});
}
