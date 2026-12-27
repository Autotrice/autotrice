// F1-2: a later link's condition is disturbed by an earlier link only when that link can write something the
// condition reads. Fixtures are made-up scripts in Forge's syntax.

#include <QMap>
#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/link_condition.h>
#include <libcockatrice/rules/link_facts.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList reasonsOf(const QString &spell, const QMap<QString, QString> &svars)
{
    CardFace face;
    face.abilities.append(ScriptAbility::parse(spell));
    for (auto it = svars.begin(); it != svars.end(); ++it) {
        face.svars.insert(it.key(), it.value());
    }
    return checkSupport(face).abilities[0].reasons;
}

bool afterReason(const QStringList &reasons)
{
    for (const QString &reason : reasons) {
        if (reason.startsWith(QLatin1String("condition:after-")) || reason.startsWith(QLatin1String("branch:after-"))) {
            return true;
        }
    }
    return false;
}

// F1-5: a plain Draw behind a writer is now guarded at step time, so the probe asks (Optional$), which keeps it manual
// and shows whether the fact conflicts.
const QString kDraw = QStringLiteral("DB$ Draw | Optional$ True | ConditionPresent$ %1 | ConditionCompare$ GE1");
} // namespace

TEST(LinkFacts, DamageDoesNotChangeSubtypeCount)
{
    const QString spell = QStringLiteral("SP$ DealDamage | ValidTgts$ Any | NumDmg$ 5 | SubAbility$ B");
    EXPECT_FALSE(afterReason(reasonsOf(spell, {{"B", kDraw.arg("Dragon.YouCtrl")}})));
    // Counters of the kinds damage can add (wither, infect, loyalty) and marked damage are written.
    EXPECT_TRUE(afterReason(reasonsOf(spell, {{"B", kDraw.arg("Creature.YouCtrl+counters_GE1_M1M1")}})));
    EXPECT_TRUE(afterReason(reasonsOf(spell, {{"B", kDraw.arg("Creature.YouCtrl+damaged")}})));
    // Wither and infect put -1/-1 counters, which annihilate +1/+1 counters (CR 704.5q): +1/+1 reads are written too.
    EXPECT_TRUE(afterReason(reasonsOf(spell, {{"B", kDraw.arg("Creature.YouCtrl+counters_GE1_P1P1")}})));
    EXPECT_FALSE(afterReason(reasonsOf(spell, {{"B", kDraw.arg("Creature.YouCtrl+counters_GE1_CHARGE")}})));
}

TEST(LinkFacts, PumpChangesPowerReads)
{
    const QString spell = QStringLiteral("SP$ Pump | ValidTgts$ Creature | NumAtt$ 2 | SubAbility$ B");
    EXPECT_TRUE(afterReason(reasonsOf(spell, {{"B", kDraw.arg("Creature.YouCtrl+powerGE4")}})));
    EXPECT_TRUE(afterReason(reasonsOf(spell, {{"B", kDraw.arg("Creature.YouCtrl+withFlying")}})));
    // Nothing a Pump writes is read by a tapped test or a subtype count.
    EXPECT_FALSE(afterReason(reasonsOf(spell, {{"B", kDraw.arg("Creature.YouCtrl+tapped")}})));
    EXPECT_FALSE(afterReason(reasonsOf(spell, {{"B", kDraw.arg("Dragon.YouCtrl")}})));
}

TEST(LinkFacts, UnknownEffectWritesAll)
{
    const QString spell = QStringLiteral("SP$ MadeUpEffect | SubAbility$ B");
    for (const char *read : {"Creature.YouCtrl+tapped", "Dragon.YouCtrl", "Creature.YouCtrl+counters_GE1_P1P1"}) {
        EXPECT_TRUE(afterReason(reasonsOf(spell, {{"B", kDraw.arg(read)}}))) << read;
    }
    linkfacts::Writes writes;
    writes.add(ScriptAbility::parse(QStringLiteral("DB$ MadeUpEffect")));
    EXPECT_TRUE(linkfacts::conflicts(linkfacts::Reads::everything(), writes));
    linkfacts::Reads life;
    life.facts.bits = linkfacts::Life;
    EXPECT_TRUE(linkfacts::conflicts(life, writes));
}

TEST(LinkFacts, LifeGainNeverVouchesForPower)
{
    const QString spell = QStringLiteral("SP$ GainLife | LifeAmount$ 3 | SubAbility$ B");
    EXPECT_TRUE(afterReason(reasonsOf(spell, {{"B", kDraw.arg("Creature.YouCtrl+powerGE4")}})));
    EXPECT_TRUE(afterReason(reasonsOf(spell, {{"B", kDraw.arg("Creature.YouCtrl+toughnessLE1")}})));
    EXPECT_FALSE(afterReason(reasonsOf(spell, {{"B", kDraw.arg("Creature.YouCtrl+tapped")}})));
}

TEST(LinkFacts, KeywordsCanComeFromAnything)
{
    // A flying counter grants flying, and a static may tie a keyword to the life total.
    const QString counter =
        QStringLiteral("SP$ PutCounter | ValidTgts$ Creature | CounterType$ FLYING | SubAbility$ B");
    EXPECT_TRUE(afterReason(reasonsOf(counter, {{"B", kDraw.arg("Creature.YouCtrl+withFlying")}})));
    const QString life = QStringLiteral("SP$ GainLife | LifeAmount$ 3 | SubAbility$ B");
    EXPECT_TRUE(afterReason(reasonsOf(life, {{"B", kDraw.arg("Creature.YouCtrl+withFlying")}})));
}

TEST(LinkFacts, TransformingChangesWhatACountSees)
{
    const ScriptAbility branch = ScriptAbility::parse(QStringLiteral("DB$ Branch | BranchConditionSVar$ X"));
    linkfacts::Writes writes;
    writes.add(ScriptAbility::parse(QStringLiteral("DB$ SetState | Defined$ Self | Mode$ Transform")));
    EXPECT_TRUE(linkfacts::conflicts(linkfacts::branchReads(branch, {{"X", "Count$Valid Creature.YouCtrl"}}), writes));
}

TEST(LinkFacts, BranchCountOfRememberedCardsReadsEverything)
{
    const ScriptAbility branch = ScriptAbility::parse(QStringLiteral("DB$ Branch | BranchConditionSVar$ X"));
    linkfacts::Writes writes;
    writes.add(ScriptAbility::parse(QStringLiteral("DB$ Draw | NumCards$ 1")));
    EXPECT_TRUE(linkfacts::conflicts(linkfacts::branchReads(branch, {{"X", "Count$Valid Card.IsRemembered"}}), writes));
    EXPECT_FALSE(linkfacts::conflicts(linkfacts::branchReads(branch, {{"X", "Count$Valid Demon.YouCtrl"}}), writes));
}

TEST(LinkFacts, CountersOfOtherKindsAreNotDisturbed)
{
    const QString spell = QStringLiteral("SP$ PutCounter | ValidTgts$ Creature | CounterType$ P1P1 | SubAbility$ B");
    EXPECT_TRUE(afterReason(reasonsOf(spell, {{"B", kDraw.arg("Creature.YouCtrl+counters_GE1_P1P1")}})));
    EXPECT_FALSE(afterReason(reasonsOf(spell, {{"B", kDraw.arg("Creature.YouCtrl+counters_GE1_LOYALTY")}})));
    const QString unnamed = QStringLiteral("SP$ PutCounter | ValidTgts$ Creature | CounterType$ Any | SubAbility$ B");
    EXPECT_TRUE(afterReason(reasonsOf(unnamed, {{"B", kDraw.arg("Creature.YouCtrl+counters_GE1_LOYALTY")}})));
}

TEST(LinkFacts, MovedTargetsAreLastKnownButTheBoardIsNot)
{
    const QString bounce = QStringLiteral("SP$ ChangeZone | ValidTgts$ Creature | Origin$ Battlefield | "
                                          "Destination$ Hand | SubAbility$ B");
    const QString about = QStringLiteral("DB$ GainLife | Optional$ True | LifeAmount$ 2 | ConditionDefined$ Targeted | "
                                         "ConditionPresent$ %1");
    EXPECT_FALSE(afterReason(reasonsOf(bounce, {{"B", about.arg("Card.tapped")}})));
    EXPECT_TRUE(afterReason(reasonsOf(bounce, {{"B", kDraw.arg("Dragon.YouCtrl")}})));
    const QString destroy = QStringLiteral("SP$ Destroy | ValidTgts$ Creature | SubAbility$ B");
    // The gate is read before the Destroy runs; the server refuses a target with a regeneration shield.
    EXPECT_FALSE(afterReason(reasonsOf(destroy, {{"B", about.arg("Card.tapped")}})));
    // What another permanent is like after the Destroy is not last known information.
    EXPECT_TRUE(afterReason(reasonsOf(destroy, {{"B", kDraw.arg("Creature.YouCtrl")}})));
    EXPECT_FALSE(afterReason(reasonsOf(destroy, {{"B", about.arg("Card.YouCtrl")}})));
}

TEST(LinkFacts, AMoveBetweenZonesOffTheBattlefieldLeavesTheBoardGateAlone)
{
    const QString back = QStringLiteral("SP$ ChangeZone | ValidTgts$ Creature.YouOwn | Origin$ Graveyard | "
                                        "Destination$ Hand | SubAbility$ B");
    EXPECT_FALSE(afterReason(reasonsOf(back, {{"B", kDraw.arg("Artifact.YouCtrl")}})));
    // the gate still sees a move into the hand
    EXPECT_TRUE(afterReason(reasonsOf(back, {{"B", kDraw.arg("Card.inZoneHand")}})));
    for (const char *forms : {"Origin$ Graveyard | Destination$ Battlefield", "Origin$ Hand | Destination$ Battlefield",
                              "Origin$ Graveyard | Destination$ Hand | GainControl$ True", "Destination$ Hand"}) {
        const QString move = QStringLiteral("SP$ ChangeZone | ValidTgts$ Creature | %1 | SubAbility$ B").arg(forms);
        EXPECT_TRUE(afterReason(reasonsOf(move, {{"B", kDraw.arg("Artifact.YouCtrl")}}))) << forms;
    }
}

TEST(LinkFacts, BranchCountIsReadAgainstWhatEarlierLinksWrite)
{
    const QString branch = QStringLiteral("DB$ Branch | BranchConditionSVar$ X | BranchConditionSVarCompare$ GT0 | "
                                          "TrueSubAbility$ T | FalseSubAbility$ F");
    const QMap<QString, QString> svars = {{"X", "Count$Valid Demon.YouCtrl"},
                                          {"T", "DB$ GainLife | Optional$ True | LifeAmount$ 2"},
                                          {"F", "DB$ LoseLife | LifeAmount$ 2"}};
    EXPECT_FALSE(afterReason(reasonsOf(QStringLiteral("SP$ Draw | SubAbility$ Br"), [&] {
        auto m = svars;
        m.insert("Br", branch);
        return m;
    }())));
    EXPECT_TRUE(
        afterReason(reasonsOf(QStringLiteral("SP$ Token | TokenScript$ b_6_6_demon_flying | SubAbility$ Br"), [&] {
            auto m = svars;
            m.insert("Br", branch);
            return m;
        }())));
    EXPECT_TRUE(afterReason(reasonsOf(QStringLiteral("SP$ Draw | SubAbility$ Br"), [&] {
        auto m = svars;
        m.insert("Br", branch);
        m.insert("X", "Count$Compare Y GE1");
        return m;
    }())));
}

// P1a: a pausing link's gate on the chain's target is read when the pause is planned, before the earlier link has moved
// the target, so it is no longer "after" that move. What the earlier link writes can still disturb the read.
TEST(LinkFacts, PausingGateOnAMovedTargetIsReadBeforeTheMove)
{
    for (const char *move : {"SP$ ChangeZone | ValidTgts$ Creature | Origin$ Battlefield | Destination$ Hand",
                             "SP$ ChangeZone | ValidTgts$ Creature | Origin$ Battlefield | Destination$ Exile",
                             "SP$ ChangeZone | ValidTgts$ Creature | Origin$ Battlefield | Destination$ Library"}) {
        for (const char *pick : {"DB$ Scry | ScryNum$ 1", "DB$ Surveil | Amount$ 2"}) {
            const QString gated = QString::fromLatin1(pick) +
                                  QStringLiteral(" | ConditionDefined$ Targeted | ConditionPresent$ Card.cmcLE3");
            const QString spell = QString::fromLatin1(move) + QStringLiteral(" | SubAbility$ B");
            EXPECT_FALSE(afterReason(reasonsOf(spell, {{"B", gated}}))) << move << ' ' << pick;
        }
    }
}

TEST(LinkFacts, PausingGateOnADestroyedTargetIsReadBeforeTheDestroy)
{
    // The target is judged as it was (CR 608.2h). One that may regenerate (it stays, tapped and out of combat) is
    // refused by the server when the spell resolves, not here.
    const QString spell = QStringLiteral("SP$ Destroy | ValidTgts$ Creature | SubAbility$ B");
    EXPECT_FALSE(afterReason(
        reasonsOf(spell, {{"B", QStringLiteral("DB$ Scry | ScryNum$ 1 | ConditionDefined$ Targeted | ConditionPresent$ "
                                               "Card.attacking")}})));
    EXPECT_FALSE(afterReason(
        reasonsOf(spell, {{"B", QStringLiteral("DB$ Scry | ScryNum$ 1 | ConditionDefined$ Targeted | ConditionPresent$ "
                                               "Card.cmcLE3")}})));
    // Another earlier link that changes what the gate reads still disturbs it.
    EXPECT_TRUE(afterReason(
        reasonsOf(QStringLiteral("SP$ Destroy | ValidTgts$ Creature | SubAbility$ T"),
                  {{"T", QStringLiteral("DB$ Tap | Defined$ Targeted | SubAbility$ B")},
                   {"B", QStringLiteral("DB$ Scry | ScryNum$ 1 | ConditionDefined$ Targeted | ConditionPresent$ "
                                        "Card.tapped")}})));
}

// P1a: a registered link's ConditionCheckSVar count is read when the link is planned, before the earlier links have
// run. It stands when no earlier link writes a fact the count reads (link_facts.h svarReads), whatever the earlier link
// is. The ungated draw behind it touches the library the Dig writes, which keeps the step from being guarded (a tail
// that reads nothing of it would not, #3210), so the count has to stand on its own. Made-up scripts.
namespace
{
QStringList svarGateReasons(const QString &first, const QString &count, const QString &gated = QString())
{
    const QString link =
        gated.isEmpty() ? QStringLiteral("DB$ Dig | DigNum$ 2 | ChangeNum$ 1 | Destination$ Hand") : gated;
    return reasonsOf(
        first + QStringLiteral(" | SubAbility$ B"),
        {{"B", link + QStringLiteral(" | ConditionCheckSVar$ X | ConditionSVarCompare$ GE2 | SubAbility$ C")},
         {"C", QStringLiteral("DB$ Draw | NumCards$ 1")},
         {"X", count}});
}
const QString kPut = QStringLiteral("SP$ PutCounter | Defined$ Self | CounterType$ TIME | CounterNum$ 1");
const QString kRemove = QStringLiteral("SP$ RemoveCounter | Defined$ Self | CounterType$ TIME | CounterNum$ 1");
const QString kSac = QStringLiteral("SP$ Sacrifice | SacValid$ Self");
const QString kDamage = QStringLiteral("SP$ DealDamage | Defined$ You | NumDmg$ 2");
const QString kCounter = QStringLiteral("SP$ Counter | TargetType$ Spell | ValidTgts$ Card");
const QString kDig = QStringLiteral("SP$ Dig | DigNum$ 2 | ChangeNum$ 1 | Destination$ Hand");
} // namespace

TEST(LinkFacts, SvarCountOfAnotherCounterKindStandsAfterACounterLink)
{
    for (const QString &first : {kPut, kRemove}) {
        EXPECT_FALSE(afterReason(svarGateReasons(first, QStringLiteral("Count$CardCounters.CHARGE"))))
            << first.toStdString();
        EXPECT_TRUE(afterReason(svarGateReasons(first, QStringLiteral("Count$CardCounters.TIME"))))
            << first.toStdString();
    }
}

TEST(LinkFacts, SvarBoardCountStandsAfterWritersThatLeaveTheBattlefieldAlone)
{
    const QString count = QStringLiteral("Count$Valid Dragon.YouCtrl");
    for (const QString &first : {kPut, kRemove, kDamage, kCounter, kDig}) {
        EXPECT_FALSE(afterReason(svarGateReasons(first, count))) << first.toStdString();
    }
    // A sacrifice leaves the battlefield.
    EXPECT_TRUE(afterReason(svarGateReasons(kSac, count)));
}

TEST(LinkFacts, SvarLifeAndLibraryCountsAreDisturbedOnlyByTheirWriters)
{
    EXPECT_TRUE(afterReason(svarGateReasons(kDamage, QStringLiteral("Count$YourLifeTotal"))));
    EXPECT_FALSE(afterReason(svarGateReasons(kPut, QStringLiteral("Count$YourLifeTotal"))));
    EXPECT_TRUE(afterReason(svarGateReasons(kDig, QStringLiteral("Count$InYourLibrary"))));
    EXPECT_TRUE(afterReason(svarGateReasons(kCounter, QStringLiteral("Count$InYourLibrary"))));
    EXPECT_FALSE(afterReason(svarGateReasons(kSac, QStringLiteral("Count$YourLifeTotal"))));
    // A Dig that can put a card onto the battlefield may change the board as well.
    EXPECT_TRUE(
        afterReason(svarGateReasons(QStringLiteral("SP$ Dig | DigNum$ 2 | ChangeNum$ 1 | DestinationZone$ Battlefield"),
                                    QStringLiteral("Count$Valid Dragon.YouCtrl"))));
    EXPECT_FALSE(afterReason(svarGateReasons(kCounter, QStringLiteral("Count$YourLifeTotal"))));
}

TEST(LinkFacts, SvarCountThatCannotBeReadStaysManual)
{
    EXPECT_TRUE(afterReason(svarGateReasons(kPut, QStringLiteral("Count$SomethingUnknown"))));
    EXPECT_TRUE(afterReason(svarGateReasons(kPut, QStringLiteral("Count$CardCounters.TIME"),
                                            QStringLiteral("DB$ Dig | DigNum$ 2 | ChangeNum$ 1 | Optional$ True"))));
}

// #1911: a link carrying both presence spellings keeps the Forge key for its own parser (one count can't stand
// for two gates), so the support check stays manual and names it instead of dropping the second condition.
TEST(LinkFacts, BothPresenceSpellingsStayManualWithTheForgeKeyNamed)
{
    const QStringList reasons = reasonsOf(
        QStringLiteral("SP$ GainLife | LifeAmount$ 1 | SubAbility$ B"),
        {{"B",
          QStringLiteral("DB$ Draw | Optional$ True | ConditionPresent$ Card.YouCtrl | IsPresent$ Card.YouCtrl")}});
    EXPECT_TRUE(reasons.contains(QStringLiteral("param:Draw.IsPresent"))) << reasons.join(' ').toStdString();
}

// #1924: a second compare with no second count names its key and stays manual instead of being dropped.
TEST(LinkFacts, Compare2AloneStaysManualWithItsKeyNamed)
{
    const QStringList reasons =
        reasonsOf(QStringLiteral("SP$ GainLife | LifeAmount$ 1 | SubAbility$ B"),
                  {{"B", QStringLiteral("DB$ Draw | Optional$ True | ConditionCompare2$ GE1")}});
    EXPECT_TRUE(reasons.contains(QStringLiteral("param:Draw.ConditionCompare2"))) << reasons.join(' ').toStdString();
}

// #1924: the contained set needs the defined one; without it the empty form used to decide the gate.
TEST(LinkFacts, PlayerContainsWithoutDefinedStaysManual)
{
    const QStringList reasons =
        reasonsOf(QStringLiteral("SP$ GainLife | LifeAmount$ 1 | SubAbility$ B"),
                  {{"B", QStringLiteral("DB$ Draw | Optional$ True | ConditionPlayerContains$ You")}});
    EXPECT_TRUE(reasons.contains(QStringLiteral("param:Draw.ConditionPlayerDefined")))
        << reasons.join(' ').toStdString();
}

// #1974: a spell line's Forge presence keys are its cast restriction (castTimingRefusal), not a resolve gate the
// generic link gate owns; a sub-ability's or a trigger's are still owned there.
TEST(LinkFacts, ForgePresenceIsOwnedEverywhereButOnASpellLine)
{
    const auto link = [](const char *text) { return ScriptAbility::parse(QString::fromLatin1(text)); };
    EXPECT_FALSE(LinkGate::ownsForgePresence(link("SP$ GainLife | LifeAmount$ 1 | IsPresent$ Creature.YouCtrl")));
    EXPECT_TRUE(LinkGate::ownsForgePresence(link("DB$ GainLife | LifeAmount$ 1 | IsPresent$ Creature.YouCtrl")));
    EXPECT_TRUE(LinkGate::ownsForgePresence(link("Mode$ ChangesZone | IsPresent$ Creature.YouCtrl")));
}

// G7: the Self-gate refusal label (script_support.cpp, t8-1050) used to skip a hand-coded list of APIs before asking
// which earlier link's own writes conflict: Token and the five neutral APIs. disturbsBesidesTokens() asks the write
// table instead. Every API of the old list is passed over, and every other link gets the old answer (its own writes).
TEST(LinkFacts, DisturbsBesidesTokensPassesOverTheOldSkipList)
{
    const auto link = [](const char *text) { return ScriptAbility::parse(QString::fromLatin1(text)); };
    linkfacts::Reads selfGate;
    selfGate.facts.bits = linkfacts::Members;
    selfGate.facts.kinds = {QStringLiteral("P1P1")};
    selfGate.selfOnly = true;
    const linkfacts::Reads everything = linkfacts::Reads::everything();
    const QList<ScriptAbility> skipped = {
        link("DB$ Token | TokenScript$ b_2_2_zombie"),
        link("DB$ Token | TokenScript$ b_2_2_zombie | TokenAmount$ 3 | TokenOwner$ Targeted | ValidTgts$ Player"),
        link("DB$ TargetOnly | ValidTgts$ Creature"),
        link("DB$ ChoosePlayer | Choices$ Player"),
        link("DB$ Cleanup | ClearRemembered$ True"),
        link("DB$ DamageResolve"),
        link("DB$ Nothing")};
    for (const ScriptAbility &earlier : skipped) {
        EXPECT_FALSE(linkfacts::disturbsBesidesTokens(selfGate, earlier)) << earlier.api.toStdString();
        EXPECT_FALSE(linkfacts::disturbsBesidesTokens(everything, earlier)) << earlier.api.toStdString();
    }
    // The tokens themselves still conflict: only the label passes them over.
    linkfacts::Writes token;
    token.add(skipped.first());
    EXPECT_TRUE(linkfacts::conflicts(selfGate, token));

    const QList<ScriptAbility> judged = {
        link("DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ 1"),
        link("DB$ PutCounter | Defined$ Self | CounterType$ CHARGE | CounterNum$ 1"),
        link("DB$ Pump | Defined$ Self | NumAtt$ 1"),
        link("DB$ DealDamage | ValidTgts$ Any | NumDmg$ 2"),
        link("DB$ GainLife | LifeAmount$ 2"),
        link("DB$ Draw | NumCards$ 1"),
        link("DB$ Mill | NumCards$ 2"),
        link("DB$ Sacrifice | SacValid$ Creature"),
        link("DB$ Destroy | ValidTgts$ Creature"),
        link("DB$ ChangeZone | Origin$ Graveyard | Destination$ Hand | ValidTgts$ Creature"),
        link("DB$ Amass | Type$ Zombie | Num$ 2"),
        link("DB$ BidLife | BidSubAbility$ X"),
        link("DB$ Animate | Defined$ Self | Power$ 3 | Toughness$ 3")};
    for (const linkfacts::Reads &reads : {selfGate, everything}) {
        for (const ScriptAbility &earlier : judged) {
            linkfacts::Writes own;
            own.add(earlier);
            EXPECT_EQ(linkfacts::disturbsBesidesTokens(reads, earlier), linkfacts::conflicts(reads, own))
                << earlier.api.toStdString();
        }
    }
    // A link that writes the gated counter kind is still named.
    EXPECT_TRUE(linkfacts::disturbsBesidesTokens(selfGate, judged.first()));
    EXPECT_FALSE(linkfacts::disturbsBesidesTokens(selfGate, judged.at(1)));
}
