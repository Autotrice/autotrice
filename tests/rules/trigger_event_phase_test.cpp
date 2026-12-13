// ChangesZone `Phase$`: the phases (a comma list, a `A->B` range, or one named step) in which an entering or dying card
// sets the trigger off. A name the parser can't place keeps the trigger manual under a coverage reason.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/trigger_spec.h>

using namespace rules;

namespace
{
TriggerSpec specOf(const QString &params)
{
    return TriggerSpec::parse(ScriptAbility::parse(params));
}
const QString kEnter = QStringLiteral("Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Creature | "
                                      "TriggerZones$ Battlefield | Execute$ X | ");
const QString kDies = QStringLiteral("Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | "
                                     "ValidCard$ Card.Self | Execute$ X | ");
} // namespace

TEST(TriggerEventPhase, MainPhaseListIsBothMainPhases)
{
    const TriggerSpec spec = specOf(kEnter + "Phase$ Main1,Main2");
    EXPECT_TRUE(spec.matches(TriggerSpec::Event::Entered)) << spec.unsupported.join(",").toStdString();
    EXPECT_EQ(spec.eventPhases, (QList<int>{3, 9}));
}

TEST(TriggerEventPhase, RangeCoversEveryCombatStep)
{
    const TriggerSpec spec = specOf(kDies + "Phase$ BeginCombat->EndCombat");
    EXPECT_TRUE(spec.matches(TriggerSpec::Event::Dies)) << spec.unsupported.join(",").toStdString();
    EXPECT_EQ(spec.eventPhases, (QList<int>{4, 5, 6, 7, 8}));
}

TEST(TriggerEventPhase, NamedStepAndAbsentPhase)
{
    const TriggerSpec step = specOf(kEnter + "Phase$ Declare Attackers");
    EXPECT_TRUE(step.matches(TriggerSpec::Event::Entered));
    EXPECT_EQ(step.eventPhases, (QList<int>{5}));
    const TriggerSpec none = specOf(kEnter + "Execute$ Y");
    EXPECT_TRUE(none.eventPhases.isEmpty()) << "no Phase$ means any phase";
}

TEST(TriggerEventPhase, UnknownNameStaysManualWithReason)
{
    for (const QString &bad : {QStringLiteral("Phase$ Bogus"), QStringLiteral("Phase$ Main1,Bogus"),
                               QStringLiteral("Phase$ EndCombat->BeginCombat"), QStringLiteral("Phase$ ")}) {
        const TriggerSpec spec = specOf(kEnter + bad);
        EXPECT_FALSE(spec.supported()) << bad.toStdString();
        EXPECT_TRUE(spec.unsupported.contains(QStringLiteral("trigger-param:ChangesZone.Phase")))
            << bad.toStdString() << ": " << spec.unsupported.join(",").toStdString();
    }
}

TEST(TriggerEventPhase, PlayerTurnBesideItStillGates)
{
    const TriggerSpec spec = specOf(kEnter + "PlayerTurn$ True | Phase$ Main1,Main2");
    EXPECT_TRUE(spec.matches(TriggerSpec::Event::Entered)) << spec.unsupported.join(",").toStdString();
    EXPECT_TRUE(spec.gate.conditional) << "the your-turn condition is still judged";
}
