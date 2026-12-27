// T5b flow: a Prompt or Branch whose inputs come from an earlier link of the same resolve (changezone, discard,
// token, sacrifice, draw ...). A pick that asks nobody, or one the resolver can ask when its step is reached, stands
// after an earlier change; a Branch count no earlier link writes stands too. Made-up scripts only.

#include <QMap>
#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/link_facts.h>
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
QStringList afterEarlier(const QString &earlier, const QString &later)
{
    return reasonsOf(earlier + QStringLiteral(" | SubAbility$ Later"), {{QStringLiteral("Later"), later}});
}

const QString kBoardChange = QStringLiteral("SP$ Token | TokenAmount$ 1 | TokenScript$ w_1_1_soldier");
const QString kHandChange = QStringLiteral("SP$ ChangeZone | Origin$ Battlefield | Destination$ Hand | Defined$ Self");
const QString kBranch = QStringLiteral("DB$ Branch | BranchConditionSVar$ X | BranchConditionSVarCompare$ GE1 | "
                                       "TrueSubAbility$ TrueArm | FalseSubAbility$ FalseArm");

/// A Branch on SVar X, with two plain arms.
QMap<QString, QString> branchSvars(const QString &count)
{
    return {{QStringLiteral("X"), count},
            {QStringLiteral("TrueArm"), QStringLiteral("DB$ GainLife | LifeAmount$ 1")},
            {QStringLiteral("FalseArm"), QStringLiteral("DB$ LoseLife | LifeAmount$ 1")}};
}

/// The same Branch, with an arm the resolver can't guard: a count it can't re-read stays manual.
QMap<QString, QString> unguardableBranchSvars(const QString &count)
{
    QMap<QString, QString> svars = branchSvars(count);
    svars.insert(QStringLiteral("TrueArm"), QStringLiteral("DB$ GainLife | Optional$ True | LifeAmount$ 1"));
    return svars;
}

void expectEmptyReasons(const QStringList &reasons)
{
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(' ').toStdString();
}

void expectReason(const QStringList &reasons, const QString &reason)
{
    EXPECT_TRUE(reasons.contains(reason)) << reasons.join(' ').toStdString();
}
} // namespace

TEST(FlowPromptBranchAfter, RandomDiscardAfterAnEarlierHandChangeIsAccepted)
{
    // Tourach's Canticle: a chosen discard, then a random one. The random pick asks nobody, so it is taken when its
    // step runs, against the hand as it is then.
    expectEmptyReasons(afterEarlier(QStringLiteral("SP$ Discard | ValidTgts$ Opponent | Mode$ RevealYouChoose | "
                                                   "NumCards$ 1"),
                                    QStringLiteral("DB$ Discard | Defined$ Targeted | NumCards$ 1 | Mode$ Random")));
}

TEST(FlowPromptBranchAfter, RandomDiscardWithItsOwnPlayerTargetIsAccepted)
{
    expectEmptyReasons(
        afterEarlier(kHandChange, QStringLiteral("DB$ Discard | ValidTgts$ Player | NumCards$ 1 | Mode$ Random")));
}

TEST(FlowPromptBranchAfter, UnlessCostDiscardAfterABounceIsAccepted)
{
    // Force Away: the unless cost is asked when the discard step runs, in the resumed segment too.
    expectEmptyReasons(
        afterEarlier(kHandChange, QStringLiteral("DB$ Discard | Defined$ You | NumCards$ 1 | Mode$ TgtChoose | "
                                                 "UnlessCost$ Draw<1/You> | UnlessPayer$ You | "
                                                 "UnlessSwitched$ True")));
}

TEST(FlowPromptBranchAfter, SacrificeAfterAConjureIsAccepted)
{
    // Grave Studies: a conjured card is on the battlefield before the sacrifice pick is asked.
    expectEmptyReasons(afterEarlier(QStringLiteral("SP$ MakeCard | Conjure$ True | Name$ Test Goblin | Zone$ "
                                                   "Battlefield"),
                                    QStringLiteral("DB$ Sacrifice | SacValid$ Creature | Defined$ Player")));
}

TEST(FlowPromptBranchAfter, DiscardAfterASeekIsAccepted)
{
    expectEmptyReasons(afterEarlier(QStringLiteral("SP$ Seek | Num$ 2 | Type$ Card.nonLand"),
                                    QStringLiteral("DB$ Discard | Defined$ You | NumCards$ 1 | Mode$ TgtChoose")));
}

TEST(FlowPromptBranchAfter, TheConditionWordingDoesNotKeepASacrificeManual)
{
    // Feast of Worms: the gate is read from the link, the ConditionDescription$ only words it.
    expectEmptyReasons(
        afterEarlier(QStringLiteral("SP$ Destroy | ValidTgts$ Land"),
                     QStringLiteral("DB$ Sacrifice | Defined$ TargetedController | SacValid$ Land | "
                                    "ConditionDefined$ Targeted | ConditionPresent$ Land.Legendary | "
                                    "ConditionCompare$ EQ1 | ConditionDescription$ If that land was legendary,")));
}

TEST(FlowPromptBranchAfter, PicksThatNeedAnAnswerStayManual)
{
    // Optional and any-number picks ask more than the pause can carry.
    expectReason(afterEarlier(kBoardChange, QStringLiteral("DB$ Sacrifice | SacValid$ Creature | Optional$ True")),
                 QStringLiteral("prompt:after-token"));
    expectReason(
        afterEarlier(kHandChange, QStringLiteral("DB$ Discard | Defined$ You | Mode$ TgtChoose | AnyNumber$ True")),
        QStringLiteral("prompt:after-changezone"));
    // Remembering what the pick took asks nothing more (#3294).
    expectEmptyReasons(afterEarlier(
        kHandChange, QStringLiteral("DB$ Discard | Defined$ You | Mode$ TgtChoose | RememberDiscarded$ True")));
    // A count the pick can't read when it is asked.
    expectReason(afterEarlier(kHandChange, QStringLiteral("DB$ Discard | Defined$ You | Mode$ Random | NumCards$ X")),
                 QStringLiteral("prompt:after-changezone"));
}

TEST(FlowPromptBranchAfter, BranchOnACastFixedCountAfterAnEarlierLinkIsAccepted)
{
    // Verdant Mastery: AltCostPaid is fixed when the spell is cast.
    QMap<QString, QString> svars = unguardableBranchSvars(QStringLiteral("Count$AltCost.1.0"));
    svars.insert(QStringLiteral("Later"), kBranch);
    expectEmptyReasons(reasonsOf(QStringLiteral("SP$ Draw | NumCards$ 1 | SubAbility$ Later"), svars));
}

TEST(FlowPromptBranchAfter, BranchOnAStoredExcessAmountIsAccepted)
{
    // Brazen Boarding: the excess damage is computed by the earlier link and written to the plan's SVars.
    QMap<QString, QString> svars = unguardableBranchSvars(QString());
    svars.insert(QStringLiteral("Later"), kBranch);
    expectEmptyReasons(reasonsOf(
        QStringLiteral("SP$ DealDamage | ValidTgts$ Creature | NumDmg$ 4 | ExcessSVar$ X | SubAbility$ Later"), svars));
}

TEST(FlowPromptBranchAfter, BranchOnForetoldAfterAChooseTypeIsAccepted)
{
    // Haunting Voyage: foretold is fixed before the cast. (The Branch reader accepts the count itself now; so
    // this pins only that no earlier-link reason is added.)
    QMap<QString, QString> svars = unguardableBranchSvars(QStringLiteral("Count$Foretold.1.0"));
    svars.insert(QStringLiteral("Later"), kBranch);
    EXPECT_FALSE(reasonsOf(QStringLiteral("SP$ ChooseType | Defined$ You | Type$ Creature | SubAbility$ Later"), svars)
                     .contains(QStringLiteral("branch:after-choosetype")));
}

TEST(FlowPromptBranchAfter, BranchOnMoreLandsThanYouAfterAnEarlierLinkIsAccepted)
{
    QMap<QString, QString> svars =
        unguardableBranchSvars(QStringLiteral("PlayerCountOpponents$HasPropertywithMoreLandsThanYou"));
    svars.insert(QStringLiteral("Later"), kBranch);
    expectEmptyReasons(reasonsOf(QStringLiteral("SP$ Draw | NumCards$ 1 | SubAbility$ Later"), svars));
}

TEST(FlowPromptBranchAfter, BranchReadsThatEarlierLinksWriteStayManual)
{
    // Remembered cards may be pending, so a remembered count stays manual.
    QMap<QString, QString> remembered = unguardableBranchSvars(QStringLiteral("Remembered$Amount"));
    remembered.insert(QStringLiteral("Later"), kBranch);
    expectReason(
        reasonsOf(QStringLiteral("SP$ ChangeZone | Origin$ Hand | Destination$ Exile | RememberChanged$ True | "
                                 "SubAbility$ Later"),
                  remembered),
        QStringLiteral("branch:after-changezone"));
    // A counter the earlier link just added is read when the Branch is planned, before it was added.
    QMap<QString, QString> counters = unguardableBranchSvars(QStringLiteral("Count$CardCounters.POINT"));
    counters.insert(QStringLiteral("Later"), kBranch);
    // t8-1008: a plain Optional$ arm is now planned after a pause, so this arm also targets, which keeps it manual.
    counters.insert(QStringLiteral("TrueArm"),
                    QStringLiteral("DB$ GainLife | Optional$ True | ValidTgts$ Player | LifeAmount$ 1"));
    expectReason(reasonsOf(QStringLiteral("SP$ PutCounter | Defined$ Self | CounterType$ POINT | CounterNum$ 1 | "
                                          "SubAbility$ Later"),
                           counters),
                 QStringLiteral("branch:after-putcounter"));
    // The chosen set is set by an earlier link.
    QMap<QString, QString> chosen = unguardableBranchSvars(QStringLiteral("Count$ChosenSize"));
    chosen.insert(QStringLiteral("Later"), kBranch);
    expectReason(reasonsOf(QStringLiteral("SP$ ChooseCard | Defined$ You | Choices$ Card | SubAbility$ Later"), chosen),
                 QStringLiteral("branch:after-choosecard"));
    // A count that can't be read at all reads everything.
    QMap<QString, QString> compare = unguardableBranchSvars(QStringLiteral("Count$Compare Y GE1"));
    compare.insert(QStringLiteral("Later"), kBranch);
    expectReason(reasonsOf(QStringLiteral("SP$ Draw | NumCards$ 1 | SubAbility$ Later"), compare),
                 QStringLiteral("branch:after-draw"));
}

TEST(FlowPromptBranchAfter, BranchCountOfACounterKindReadsThatKind)
{
    const ScriptAbility branch = ScriptAbility::parse(QStringLiteral("DB$ Branch | BranchConditionSVar$ X"));
    linkfacts::Writes p1p1;
    p1p1.add(
        ScriptAbility::parse(QStringLiteral("DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ 1")));
    EXPECT_TRUE(linkfacts::conflicts(linkfacts::branchReads(branch, {{"X", "Count$CardCounters.P1P1"}}), p1p1));
    EXPECT_FALSE(linkfacts::conflicts(linkfacts::branchReads(branch, {{"X", "Count$CardCounters.CHARGE"}}), p1p1));
}

TEST(FlowPromptBranchAfter, BranchCountOfACastFixedValueReadsNothing)
{
    const ScriptAbility branch = ScriptAbility::parse(QStringLiteral("DB$ Branch | BranchConditionSVar$ X"));
    linkfacts::Writes search;
    search.add(
        ScriptAbility::parse(QStringLiteral("DB$ ChangeZone | Origin$ Library | Destination$ Library | ChangeNum$ 4")));
    EXPECT_FALSE(linkfacts::conflicts(linkfacts::branchReads(branch, {{"X", "Count$AltCost.1.0"}}), search));
    EXPECT_FALSE(linkfacts::conflicts(linkfacts::branchReads(branch, {{"X", "Number$0"}}), search));
}
