// F1-2: a later link's condition is disturbed by an earlier link only when that link can write something the
// condition reads. Fixtures are made-up scripts in Forge's syntax.

#include <QMap>
#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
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
    EXPECT_TRUE(afterReason(reasonsOf(destroy, {{"B", about.arg("Card.tapped")}}))); // regeneration taps it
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

TEST(LinkFacts, PausingGateOnAMovedTargetStaysManualWhenTheEarlierLinkChangesIt)
{
    // A destroyed creature may regenerate: it stays, tapped and out of combat, so a combat read is disturbed.
    const QString spell = QStringLiteral("SP$ Destroy | ValidTgts$ Creature | SubAbility$ B");
    EXPECT_TRUE(afterReason(
        reasonsOf(spell, {{"B", QStringLiteral("DB$ Scry | ScryNum$ 1 | ConditionDefined$ Targeted | ConditionPresent$ "
                                               "Card.attacking")}})));
    EXPECT_FALSE(afterReason(
        reasonsOf(spell, {{"B", QStringLiteral("DB$ Scry | ScryNum$ 1 | ConditionDefined$ Targeted | ConditionPresent$ "
                                               "Card.cmcLE3")}})));
}
