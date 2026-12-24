// T6 flow, second pass: a Prompt or Branch whose inputs come from an earlier link of the same resolve
// (changezone, discard, token, sacrifice, draw ...). A choice, vote, dice roll or clash is spliced into the chain, and
// the server only pauses a chain it can follow link by link (pausableChain), so a pick inside a branch after an
// earlier change stays manual (#2443); a sacrifice of the source that asks nobody is made when its step runs. Made-up
// scripts only.

#include <QMap>
#include <gtest/gtest.h>
#include <iostream>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList reasonsOf(const QString &spell, const QMap<QString, QString> &svars = {})
{
    CardFace face;
    face.abilities.append(ScriptAbility::parse(spell));
    for (auto it = svars.begin(); it != svars.end(); ++it) {
        face.svars.insert(it.key(), it.value());
    }
    return checkSupport(face).abilities[0].reasons;
}

/// The reasons of a chain whose second link (Later) is reached after @p earlier ran.
QStringList afterEarlier(const QString &earlier, const QString &later, const QMap<QString, QString> &svars = {})
{
    QMap<QString, QString> all = svars;
    all.insert(QStringLiteral("Later"), later);
    return reasonsOf(earlier + QStringLiteral(" | SubAbility$ Later"), all);
}

const QString kBoardChange = QStringLiteral("SP$ Token | TokenAmount$ 1 | TokenScript$ w_1_1_soldier");
const QString kHandChange =
    QStringLiteral("SP$ ChangeZone | Origin$ Battlefield | Destination$ Hand | ValidTgts$ Creature");

void expectEmptyReasons(const QStringList &reasons)
{
    if (!reasons.isEmpty()) {
        std::cerr << "reasons: " << reasons.join(' ').toStdString() << std::endl;
    }
    EXPECT_TRUE(reasons.isEmpty());
}

void expectReason(const QStringList &reasons, const QString &reason)
{
    if (!reasons.contains(reason)) {
        std::cerr << "reasons: " << reasons.join(' ').toStdString() << std::endl;
    }
    EXPECT_TRUE(reasons.contains(reason));
}
} // namespace

TEST(FlowPromptBranchAfter, ALaterCharmModeDiscardStaysManual)
{
    // Kolaghan's Command: mode 2's discard follows mode 1's bounce, but the server can't pause inside the spliced
    // modes (#2443), so the pick stays manual.
    expectReason(reasonsOf(QStringLiteral("SP$ Charm | Choices$ Bounce,Grab | CharmNum$ 2"),
                           {{QStringLiteral("Bounce"), QStringLiteral("DB$ ChangeZone | ValidTgts$ Creature | "
                                                                      "Origin$ Battlefield | Destination$ Hand")},
                            {QStringLiteral("Grab"),
                             QStringLiteral("DB$ Discard | Defined$ Player | NumCards$ 1 | Mode$ TgtChoose")}}),
                 QStringLiteral("prompt:after-changezone"));
}

TEST(FlowPromptBranchAfter, ALaterCharmModeSacrificeStaysManual)
{
    // Lorehold Command: a token in mode 1, a sacrifice in mode 2; the server can't pause between them (#2443).
    expectReason(
        reasonsOf(QStringLiteral("SP$ Charm | Choices$ Make,Grab | CharmNum$ 2"),
                  {{QStringLiteral("Make"), QStringLiteral("DB$ Token | TokenScript$ w_1_1_soldier")},
                   {QStringLiteral("Grab"), QStringLiteral("DB$ Sacrifice | Defined$ Player | SacValid$ Creature")}}),
        QStringLiteral("prompt:after-token"));
}

TEST(FlowPromptBranchAfter, AModePickThatAsksAnAnswerStaysManual)
{
    // Optional$ asks more than the pause can carry, even though the earlier mode changed the hand.
    expectReason(
        reasonsOf(
            QStringLiteral("SP$ Charm | Choices$ Bounce,Grab | CharmNum$ 2"),
            {{QStringLiteral("Bounce"), QStringLiteral("DB$ ChangeZone | ValidTgts$ Creature | Origin$ Battlefield | "
                                                       "Destination$ Hand")},
             {QStringLiteral("Grab"), QStringLiteral("DB$ Discard | Defined$ You | NumCards$ 1 | Mode$ TgtChoose | "
                                                     "Optional$ True")}}),
        QStringLiteral("prompt:after-changezone"));
}

TEST(FlowPromptBranchAfter, AClashBranchPickWithNoEarlierChangeIsAsked)
{
    // Pulling Teeth: nothing before the winning branch changes a hand, so its pick is asked when the chain is planned.
    expectEmptyReasons(reasonsOf(
        QStringLiteral("SP$ Clash | ValidTgts$ Player | WinSubAbility$ Win"),
        {{QStringLiteral("Win"), QStringLiteral("DB$ Discard | Defined$ Targeted | NumCards$ 2 | Mode$ TgtChoose")}}));
}

TEST(FlowPromptBranchAfter, AFlipBranchPickAfterAnEarlierChangeStaysManual)
{
    // The flip's branch is spliced in after the bounce, where the server can't pause (#2443).
    expectReason(reasonsOf(QStringLiteral("SP$ ChangeZone | ValidTgts$ Creature | Origin$ Battlefield | Destination$ "
                                          "Hand | SubAbility$ Flip"),
                           {{QStringLiteral("Flip"), QStringLiteral("DB$ FlipCoin | WinSubAbility$ Win")},
                            {QStringLiteral("Win"),
                             QStringLiteral("DB$ Discard | Defined$ You | NumCards$ 1 | Mode$ TgtChoose")}}),
                 QStringLiteral("prompt:after-changezone"));
}

TEST(FlowPromptBranchAfter, ASelfSacrificeWithAGateAfterAnEarlierChangeIsUnprompted)
{
    // Drake Familiar: the source is sacrificed when its gate says so; the gate is read when the step runs.
    expectEmptyReasons(afterEarlier(
        QStringLiteral("SP$ ChangeZone | Origin$ Battlefield | Destination$ Hand | ValidTgts$ Enchantment | "
                       "RememberChanged$ True"),
        QStringLiteral("DB$ Sacrifice | Defined$ Self | ConditionCheckSVar$ X | ConditionSVarCompare$ LT1"),
        {{QStringLiteral("X"), QStringLiteral("Count$RememberedSize")}}));
}

TEST(FlowPromptBranchAfter, ASelfSacrificeRememberingItsCardIsUnprompted)
{
    // Search the City: remembering what was sacrificed is bookkeeping, and the gate is read when the step runs.
    expectEmptyReasons(afterEarlier(
        kBoardChange, QStringLiteral("DB$ Sacrifice | SacValid$ Self | RememberSacrificed$ True | SubAbility$ Later2"),
        {{QStringLiteral("Later2"), QStringLiteral("DB$ Cleanup")}}));
}

TEST(FlowPromptBranchAfter, ASacrificeOfSomethingElseStillNeedsItsAnswer)
{
    expectReason(afterEarlier(kBoardChange,
                              QStringLiteral("DB$ Sacrifice | Defined$ Player | SacValid$ Creature | Optional$ True")),
                 QStringLiteral("prompt:after-token"));
}

TEST(FlowPromptBranchAfter, ASelfSacrificeAfterAHandChangeNeedsNoAnswer)
{
    expectEmptyReasons(afterEarlier(kHandChange, QStringLiteral("DB$ Sacrifice | Defined$ Self | SacValid$ Self")));
}

TEST(FlowPromptBranchAfter, CardSelfIsReadLikeSelf)
{
    // No SacValid$: the source itself is sacrificed, whether it is spelled Self or Card.Self.
    EXPECT_TRUE(reasonsOf(QStringLiteral("SP$ Sacrifice | Defined$ Card.Self")).isEmpty());
    EXPECT_TRUE(reasonsOf(QStringLiteral("SP$ Sacrifice | Defined$ Self")).isEmpty());
}
