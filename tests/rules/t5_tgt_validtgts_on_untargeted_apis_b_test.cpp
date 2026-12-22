// T5A-VALIDTGTS-ON-UNTARGETED-B: a link whose API acts on nothing itself may still take an arrow when the parts of
// its script read that target: a Clash's win/lose branches ("that creature"), a DelayedTrigger's remembered set
// ("that player draws at the beginning of the next turn's upkeep"), a StoreSVar's `Targeted` expression and a Play of
// a card in a graveyard. The selector is judged by the shared target reader like any other link's; a target nothing
// reads stays manual. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{

FaceSupport supportOf(const QString &ability, const QString &extra = {})
{
    const QString text =
        QStringLiteral("Name:Test\nManaCost:B\nTypes:Sorcery\nA:SP$ ") + ability + QLatin1Char('\n') + extra;
    return checkSupport(CardScript::parse(text).faces[0]);
}

QStringList reasonsOf(const QString &ability, const QString &extra = {})
{
    const FaceSupport support = supportOf(ability, extra);
    QStringList out = support.vetoReasons;
    for (const AbilitySupport &each : support.abilities) {
        out.append(each.reasons);
    }
    return out;
}

/// A whole card body after the header lines, for a chain that starts on an `A:` line and runs SVars.
QStringList reasonsOfBody(const QString &body)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:B\nTypes:Sorcery\n") + body;
    const FaceSupport support = checkSupport(CardScript::parse(text).faces[0]);
    QStringList out = support.vetoReasons;
    for (const AbilitySupport &each : support.abilities) {
        out.append(each.reasons);
    }
    return out;
}

bool supported(const QString &ability, const QString &extra = {})
{
    return reasonsOf(ability, extra).isEmpty();
}

bool bodySupported(const QString &body)
{
    return reasonsOfBody(body).isEmpty();
}

bool named(const QStringList &reasons, const QString &reason)
{
    return reasons.contains(reason);
}

QString clashWithBranch(const QString &branch)
{
    return QStringLiteral("Clash | ValidTgts$ %1 | WinSubAbility$ DBWin").arg(branch);
}

const char *kClashWinDiscard = "SVar:DBWin:DB$ Discard | Defined$ Targeted | Mode$ TgtChoose";

} // namespace

// The clash takes an arrow for the branch after it: the branch's Defined$ Targeted is that target.
TEST(CarriedValidTgts, ClashHandsItsTargetToTheWinBranch)
{
    EXPECT_TRUE(supported(clashWithBranch(QStringLiteral("Player")), QString::fromLatin1(kClashWinDiscard)))
        << reasonsOf(clashWithBranch(QStringLiteral("Player")), QString::fromLatin1(kClashWinDiscard))
               .join(", ")
               .toStdString();
    EXPECT_TRUE(supported(QStringLiteral("Clash | ValidTgts$ Creature | WinSubAbility$ DBPump"),
                          QStringLiteral("SVar:DBPump:DB$ Pump | Defined$ Targeted | NumAtt$ +1")));
}

// #2170 prefixes a refused card-selector reason with the parameter that sent it (`ValidTgts.`).
TEST(CarriedValidTgts, ClashStillJudgesTheSelector)
{
    EXPECT_TRUE(named(reasonsOf(QStringLiteral("Clash | ValidTgts$ Creature.Unreadable")),
                      QStringLiteral("valid:ValidTgts.Unreadable")));
}

// The branch's own target is a second arrow the clash can't draw: that stays manual.
TEST(CarriedValidTgts, ClashStillRefusesATargetedBranch)
{
    EXPECT_TRUE(named(reasonsOf(QStringLiteral("Clash | ValidTgts$ Player | WinSubAbility$ DBTap"),
                                QStringLiteral("SVar:DBTap:DB$ Tap | ValidTgts$ Creature")),
                      QStringLiteral("param:Clash.targetedSub")));
}

// A DelayedTrigger remembers the player or card it targeted and the trigger it makes reads that set.
TEST(CarriedValidTgts, DelayedTriggerRemembersItsTarget)
{
    EXPECT_TRUE(bodySupported(QStringLiteral("A:SP$ Draw | NumCards$ 1 | SubAbility$ DBDelay\n"
                                             "SVar:DBDelay:DB$ DelayedTrigger | ValidTgts$ Player | Mode$ Phase | "
                                             "Phase$ Upkeep | RememberObjects$ Targeted | Execute$ Slow\n"
                                             "SVar:Slow:DB$ Draw | Defined$ Remembered | NumCards$ 1")))
        << reasonsOfBody(QStringLiteral("A:SP$ Draw | NumCards$ 1 | SubAbility$ DBDelay\n"
                                        "SVar:DBDelay:DB$ DelayedTrigger | ValidTgts$ Player | Mode$ Phase | "
                                        "Phase$ Upkeep | RememberObjects$ Targeted | Execute$ Slow\n"
                                        "SVar:Slow:DB$ Draw | Defined$ Remembered | NumCards$ 1"))
               .join(", ")
               .toStdString();
}

TEST(CarriedValidTgts, DelayedTriggerTargetIsOneArrow)
{
    EXPECT_TRUE(named(reasonsOfBody(QStringLiteral("A:SP$ Draw | NumCards$ 1 | SubAbility$ DBDelay\n"
                                                   "SVar:DBDelay:DB$ DelayedTrigger | ValidTgts$ Player | TargetMax$ 2 "
                                                   "| Mode$ Phase | Phase$ Upkeep | RememberObjects$ Targeted | "
                                                   "Execute$ Slow\n"
                                                   "SVar:Slow:DB$ Draw | Defined$ Remembered | NumCards$ 1")),
                      QStringLiteral("targets:many")));
}

// Nothing remembers the target, so the arrow would be dropped: still manual.
TEST(CarriedValidTgts, DelayedTriggerWithoutAReaderKeepsItsTargetManual)
{
    EXPECT_TRUE(
        named(reasonsOfBody(QStringLiteral("A:SP$ Draw | NumCards$ 1 | SubAbility$ DBDelay\n"
                                           "SVar:DBDelay:DB$ DelayedTrigger | ValidTgts$ Player | Mode$ Phase | "
                                           "Phase$ Upkeep | Execute$ Slow\n"
                                           "SVar:Slow:DB$ Draw | NumCards$ 1")),
              QStringLiteral("param:DelayedTrigger.ValidTgts")));
}

// A Targeted store reads the link's target, so the arrow is the link's own.
TEST(CarriedValidTgts, StoreSvarReadsTheTargetItStores)
{
    EXPECT_TRUE(supported(QStringLiteral("StoreSVar | ValidTgts$ Any | SVar$ Limit | Type$ Targeted | "
                                         "Expression$ Targeted$CardPower")))
        << reasonsOf(QStringLiteral("StoreSVar | ValidTgts$ Any | SVar$ Limit | Type$ Targeted | "
                                    "Expression$ Targeted$CardPower"))
               .join(", ")
               .toStdString();
}

TEST(CarriedValidTgts, StoreSvarOnlyReadsATargetForATargetedStore)
{
    EXPECT_TRUE(named(reasonsOf(QStringLiteral("StoreSVar | ValidTgts$ Any | SVar$ X | Type$ Number | "
                                               "Expression$ 1")),
                      QStringLiteral("param:StoreSVar.ValidTgts")));
}

// A Play of a targeted card in a graveyard draws one arrow: the card it casts.
TEST(CarriedValidTgts, PlayCastsATargetedCardWithItsCount)
{
    EXPECT_TRUE(supported(QStringLiteral("Play | ValidTgts$ Card | TgtZone$ Graveyard | TargetMin$ 1 | "
                                         "TargetMax$ 1")))
        << reasonsOf(QStringLiteral("Play | ValidTgts$ Card | TgtZone$ Graveyard | TargetMin$ 1 | TargetMax$ 1"))
               .join(", ")
               .toStdString();
}

TEST(CarriedValidTgts, PlayStillNeedsTheZoneItTargets)
{
    EXPECT_TRUE(named(reasonsOf(QStringLiteral("Play | ValidTgts$ Card | TargetMin$ 1 | TargetMax$ 1")),
                      QStringLiteral("param:Play.TgtZone")));
}
