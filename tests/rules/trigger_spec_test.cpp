#include <QSet>
#include <gtest/gtest.h>
#include <libcockatrice/rules/alt_cast_spec.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/trigger_mode.h>
#include <libcockatrice/rules/trigger_spec.h>

using namespace rules;

namespace
{

TriggerSpec specOf(const QString &params)
{
    return TriggerSpec::parse(ScriptAbility::parse(params));
}

CardFacts creature(bool youControl, bool isSource)
{
    CardFacts facts;
    facts.typesKnown = true;
    facts.types = {QStringLiteral("Creature"), QStringLiteral("Elf")};
    facts.youControl = youControl;
    facts.isSource = isSource;
    return facts;
}

} // namespace

TEST(TriggerSpec, WatcherEntersAndDiesSelectorsAreSupported)
{
    const TriggerSpec enters = specOf("Mode$ ChangesZone | Destination$ Battlefield | "
                                      "ValidCard$ Creature.Other+YouCtrl | TriggerZones$ Battlefield | Execute$ X");
    EXPECT_TRUE(enters.matches(TriggerSpec::Event::Entered));
    EXPECT_FALSE(enters.selfOnly);
    EXPECT_EQ(enters.validCard.matches(creature(true, false)), Match::Yes);
    EXPECT_EQ(enters.validCard.matches(creature(true, true)), Match::No) << "Other excludes the watcher itself";
    EXPECT_EQ(enters.validCard.matches(creature(false, false)), Match::No) << "YouCtrl excludes an opponent's";

    const TriggerSpec dies = specOf("Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | "
                                    "ValidCard$ Creature.OppCtrl | TriggerZones$ Battlefield | Execute$ X");
    EXPECT_TRUE(dies.matches(TriggerSpec::Event::Dies));
    EXPECT_FALSE(dies.matches(TriggerSpec::Event::Entered));
    EXPECT_EQ(dies.validCard.matches(creature(false, false)), Match::Yes);
}

TEST(TriggerSpec, LeavingTheBattlefieldForAnyOrNamedZonesIsSupported)
{
    const TriggerSpec any = specOf("Mode$ ChangesZone | Origin$ Battlefield | Destination$ Any | "
                                   "ValidCard$ Card.Self | Execute$ X");
    EXPECT_TRUE(any.matches(TriggerSpec::Event::Dies));
    EXPECT_TRUE(any.destinationZones.isEmpty());
    const TriggerSpec list = specOf("Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard,Exile | "
                                    "ValidCard$ Card.Self | Execute$ X");
    EXPECT_TRUE(list.matches(TriggerSpec::Event::Dies));
    EXPECT_EQ(list.destinationZones, (QStringList{"grave", "rfg"}));
    const TriggerSpec exile = specOf("Mode$ ChangesZone | Origin$ Battlefield | Destination$ Exile | "
                                     "ValidCard$ Card.Self | Execute$ X");
    EXPECT_EQ(exile.destinationZones, QStringList{"rfg"});
    // Origin Any with Destination Any, and a zone a leaver cannot be judged against, stay manual.
    EXPECT_FALSE(specOf("Mode$ ChangesZone | Destination$ Any | ValidCard$ Card.Self | Execute$ X").supported());
    EXPECT_FALSE(specOf("Mode$ ChangesZone | Origin$ Battlefield | Destination$ Stack | ValidCard$ Card.Self | "
                        "Execute$ X")
                     .supported());
}

TEST(TriggerSpec, SelfTriggerStillSaysSelfOnly)
{
    const TriggerSpec self = specOf("Mode$ ChangesZone | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ X");
    EXPECT_TRUE(self.selfOnly);
    EXPECT_EQ(self.validCard.matches(creature(true, true)), Match::Yes);
    EXPECT_EQ(self.validCard.matches(creature(true, false)), Match::No);
}

TEST(TriggerSpec, WatcherShapesTheServerCannotJudgeNameTheirReason)
{
    EXPECT_TRUE(specOf("Mode$ ChangesZone | Destination$ Battlefield | ValidCard$ Creature.Green | Execute$ X")
                    .unsupported.isEmpty());
    EXPECT_EQ(
        specOf("Mode$ ChangesZone | Destination$ Battlefield | ValidCard$ Creature.nonPurple | Execute$ X").unsupported,
        QStringList{"valid:nonPurple"});
    // EnchantedBy is judged now.
    EXPECT_TRUE(specOf("Mode$ ChangesZone | Destination$ Battlefield | ValidCard$ Creature.EnchantedBy | Execute$ X")
                    .unsupported.isEmpty());
    EXPECT_EQ(specOf("Mode$ ChangesZone | Destination$ Battlefield | Execute$ X").unsupported,
              QStringList{"valid:(none)"});
    EXPECT_TRUE(specOf("Mode$ ChangesZone | Destination$ Battlefield | ValidCard$ Creature | "
                       "TriggerZones$ Exile | Execute$ X")
                    .unsupported.isEmpty());
    EXPECT_EQ(specOf("Mode$ ChangesZone | Destination$ Battlefield | ValidCard$ Creature | "
                     "TriggerZones$ Ante | Execute$ X")
                  .unsupported,
              QStringList{"trigger-zone:TriggerZones.Ante"});
    // A graveyard or command-zone watcher is judged; the zone list says where it may sit.
    const TriggerSpec grave = specOf("Mode$ ChangesZone | Destination$ Battlefield | ValidCard$ Creature | "
                                     "TriggerZones$ Graveyard | NoResolvingCheck$ True | Execute$ X");
    EXPECT_TRUE(grave.unsupported.isEmpty());
    EXPECT_TRUE(grave.watchesFrom("grave"));
    EXPECT_FALSE(grave.watchesFrom("table"));
    EXPECT_TRUE(grave.noResolvingCheck);
    EXPECT_TRUE(
        specOf("Mode$ ChangesZone | Destination$ Battlefield | ValidCard$ Creature | Execute$ X").watchesFrom("table"));
}

TEST(TriggerSpec, UnknownTypesAreNotAYes)
{
    const TriggerSpec spec = specOf("Mode$ ChangesZone | Destination$ Battlefield | ValidCard$ Artifact | Execute$ X");
    CardFacts token; // an unscripted token: no known types
    EXPECT_EQ(spec.validCard.matches(token), Match::Unknown);
}

namespace
{
TriggerSpec phaseSpec(const QString &extra)
{
    return specOf(QStringLiteral("Mode$ Phase | ") + extra + QStringLiteral(" | Execute$ X"));
}
} // namespace

TEST(TriggerSpecPhase, SupportedShapesMatchThePhaseEvent)
{
    for (const QString &p :
         QStringList{"Phase$ Upkeep | ValidPlayer$ You", "Phase$ Upkeep | ValidPlayer$ Player",
                     "Phase$ End of Turn | ValidPlayer$ Opponent", "Phase$ BeginCombat",
                     "Phase$ Upkeep | ValidPlayer$ You | OptionalDecider$ You",
                     "Phase$ End Of Turn | ValidPlayer$ Player.Opponent", "Phase$ Upkeep | TriggerZones$ Graveyard",
                     "Phase$ Upkeep | TriggerZones$ Command", "Phase$ Upkeep | TriggerZones$ Exile",
                     "Phase$ Upkeep | TriggerZones$ Battlefield,Graveyard",
                     "Phase$ Upkeep | WerewolfTransformCondition$ True | TriggerZones$ Battlefield",
                     "Phase$ Upkeep | WerewolfUntransformCondition$ True | TriggerZones$ Battlefield"}) {
        const TriggerSpec s = phaseSpec(p);
        EXPECT_TRUE(s.supported()) << p.toStdString();
        EXPECT_TRUE(s.phaseReady) << p.toStdString();
        EXPECT_TRUE(s.matches(TriggerSpec::Event::Phase)) << p.toStdString();
        EXPECT_FALSE(s.matches(TriggerSpec::Event::Entered)) << p.toStdString();
        EXPECT_TRUE(s.unsupported.isEmpty()) << s.unsupported.join(", ").toStdString();
    }
}

TEST(TriggerSpecPhase, UnsupportedShapesKeepAReason)
{
    const QList<QPair<QString, QString>> cases = {
        {"Phase$ Untap", "trigger-param:Phase.Phase"},
        {"Phase$ Upkeep | IsPresent$ Creature | PresentZone$ Hand", "trigger-param:Phase.PresentZone"},
        {"Phase$ Upkeep | IsPresent$ Creature | PresentCompare$ XX1", "trigger-param:Phase.PresentCompare"},
        {"Phase$ Upkeep | OptionalDecider$ Opponent", "trigger-param:Phase.OptionalDecider"},
        {"Phase$ Upkeep | ValidPlayer$ Opponent.descended", "trigger-param:Phase.ValidPlayer"},
        {"Phase$ Upkeep | TriggerZones$ Hand", "trigger-param:Phase.TriggerZones"},
    };
    for (const auto &[p, reason] : cases) {
        const TriggerSpec s = phaseSpec(p);
        EXPECT_FALSE(s.supported()) << p.toStdString();
        EXPECT_FALSE(s.matches(TriggerSpec::Event::Phase)) << p.toStdString();
        EXPECT_TRUE(s.unsupported.contains(reason)) << p.toStdString();
        EXPECT_FALSE(s.unsupported.contains("trigger:Phase")) << p.toStdString();
    }
}

TEST(TriggerSpecPhase, YourUpkeepAndPlayerFilters)
{
    const TriggerSpec you = phaseSpec("Phase$ Upkeep | ValidPlayer$ You | TriggerZones$ Battlefield");
    EXPECT_TRUE(you.phaseReady);
    EXPECT_EQ(you.event, TriggerSpec::Event::Phase);
    EXPECT_EQ(you.phase, 1);
    EXPECT_EQ(you.player, TriggerSpec::PlayerFilter::You);
    EXPECT_TRUE(you.unsupported.isEmpty());
    EXPECT_EQ(phaseSpec("Phase$ Upkeep | ValidPlayer$ Player").player, TriggerSpec::PlayerFilter::Any);
    EXPECT_EQ(phaseSpec("Phase$ Upkeep").player, TriggerSpec::PlayerFilter::Any);
    const TriggerSpec opp = phaseSpec("Phase$ End of Turn | ValidPlayer$ Opponent");
    EXPECT_TRUE(opp.phaseReady);
    EXPECT_EQ(opp.phase, 10);
    EXPECT_EQ(opp.player, TriggerSpec::PlayerFilter::Opponent);
}

TEST(TriggerSpecPhase, WerewolfConditionsAndWatchZones)
{
    EXPECT_EQ(phaseSpec("Phase$ Upkeep | WerewolfTransformCondition$ True").werewolf,
              TriggerSpec::WerewolfCondition::NoSpellsLastTurn);
    EXPECT_EQ(phaseSpec("Phase$ Upkeep | WerewolfUntransformCondition$ True").werewolf,
              TriggerSpec::WerewolfCondition::TwoSpellsLastTurn);
    EXPECT_EQ(phaseSpec("Phase$ Upkeep").werewolf, TriggerSpec::WerewolfCondition::None);
    const TriggerSpec grave = phaseSpec("Phase$ Upkeep | TriggerZones$ Graveyard");
    EXPECT_TRUE(grave.watchesFrom(QStringLiteral("grave")));
    EXPECT_FALSE(grave.watchesFrom(QStringLiteral("table")));
    EXPECT_EQ(phaseSpec("Phase$ End Of Turn").phase, 10);
}

TEST(TriggerSpecPhase, PhaseNamesMapToNumbers)
{
    const QList<QPair<QString, int>> table = {{"Upkeep", 1},    {"Draw", 2},  {"Main1", 3},       {"BeginCombat", 4},
                                              {"EndCombat", 8}, {"Main2", 9}, {"End of Turn", 10}};
    for (const auto &[name, number] : table) {
        const TriggerSpec s = phaseSpec("Phase$ " + name);
        EXPECT_EQ(s.phase, number) << name.toStdString();
        EXPECT_TRUE(s.phaseReady) << name.toStdString();
    }
}

TEST(TriggerSpecPhase, UntapIsNotReadyButCleanupIs)
{
    const TriggerSpec untap = phaseSpec("Phase$ Untap");
    EXPECT_EQ(untap.phase, -1);
    EXPECT_FALSE(untap.phaseReady);
    EXPECT_TRUE(untap.unsupported.contains("trigger-param:Phase.Phase"));
    // The server waits in cleanup for its triggers, so an ordinary line there is read.
    const TriggerSpec cleanup = phaseSpec("Phase$ Cleanup");
    EXPECT_EQ(cleanup.phase, 11);
    EXPECT_TRUE(cleanup.phaseReady);
    EXPECT_TRUE(cleanup.unsupported.isEmpty()) << cleanup.unsupported.join(",").toStdString();
}

TEST(TriggerSpecPhase, OtherParametersAreNotReady)
{
    const TriggerSpec present = phaseSpec("Phase$ Upkeep | IsPresent$ Creature.YouCtrl");
    EXPECT_TRUE(present.phaseReady) << "IsPresent$ is the shared gate now";
    EXPECT_TRUE(present.gate.hasPresence);
    const TriggerSpec presentSecond = phaseSpec("Phase$ Upkeep | IsPresent3$ Creature.YouCtrl");
    EXPECT_FALSE(presentSecond.phaseReady);
    EXPECT_TRUE(presentSecond.unsupported.contains("trigger-param:Phase.IsPresent3"));
    EXPECT_FALSE(phaseSpec("Phase$ Upkeep | PlayerTurn$ True").phaseReady);
    // OpponentTurn$ True is the shared gate's Condition$ NotPlayerTurn, so the mode may read it.
    const TriggerSpec opponentTurn = phaseSpec("Phase$ Upkeep | OpponentTurn$ True");
    EXPECT_TRUE(opponentTurn.phaseReady);
    EXPECT_TRUE(opponentTurn.unsupported.isEmpty()) << opponentTurn.unsupported.join(", ").toStdString();
    EXPECT_FALSE(phaseSpec("Phase$ Upkeep | TriggerZones$ Hand").phaseReady);
    EXPECT_TRUE(phaseSpec("Phase$ Upkeep | TriggerZones$ Graveyard").phaseReady);
    EXPECT_FALSE(phaseSpec("Phase$ Upkeep | Bogus$ 1").phaseReady);
    EXPECT_FALSE(phaseSpec("Phase$ Upkeep | ValidPlayer$ Opponent.descended").phaseReady);
}

TEST(TriggerSpecPhase, ChangesZoneAndOtherModesUnchanged)
{
    const TriggerSpec etb = specOf("Mode$ ChangesZone | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ X");
    EXPECT_TRUE(etb.supported());
    EXPECT_FALSE(etb.phaseReady);
    EXPECT_EQ(etb.phase, -1);
    EXPECT_TRUE(specOf("Mode$ Attacks | ValidCard$ Card.Self").unsupported.isEmpty());
}

TEST(TriggerSpecPhase, CheckSupportChecksTheExecuteChain)
{
    const QString head = QStringLiteral("Name:Test Bell\nManaCost:2\nTypes:Artifact\n");
    auto supportOf = [&](const QString &rest) {
        const CardScript script = CardScript::parse(head + rest);
        return checkSupport(script.faces[0]).abilities;
    };
    const auto draw = supportOf("T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | TriggerZones$ Battlefield | "
                                "Execute$ TrigDraw\nSVar:TrigDraw:DB$ Draw | NumCards$ 1\n");
    ASSERT_EQ(draw.size(), 1);
    EXPECT_TRUE(draw[0].supported) << draw[0].reasons.join(", ").toStdString();

    const auto unknown = supportOf("T:Mode$ Phase | Phase$ Upkeep | Execute$ TrigOdd\nSVar:TrigOdd:DB$ Bogus\n");
    ASSERT_EQ(unknown.size(), 1);
    EXPECT_FALSE(unknown[0].supported);
    EXPECT_TRUE(unknown[0].reasons.contains("api:Bogus")) << unknown[0].reasons.join(", ").toStdString();

    const auto missing = supportOf("T:Mode$ Phase | Phase$ Upkeep | Execute$ TrigGone\n");
    ASSERT_EQ(missing.size(), 1);
    EXPECT_FALSE(missing[0].supported);

    const auto triggered = supportOf("T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ Player | Execute$ TrigLose\n"
                                     "SVar:TrigLose:DB$ LoseLife | Defined$ TriggeredPlayer | LifeAmount$ 1\n");
    ASSERT_EQ(triggered.size(), 1);
    EXPECT_TRUE(triggered[0].supported) << triggered[0].reasons.join(", ").toStdString();

    const auto noCard = supportOf("T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ Player | Execute$ TrigLose\n"
                                  "SVar:TrigLose:DB$ LoseLife | Defined$ TriggeredCardController | LifeAmount$ 1\n");
    ASSERT_EQ(noCard.size(), 1);
    EXPECT_FALSE(noCard[0].supported) << "a phase trigger has no triggering card";
}

TEST(TriggerSpecBlocks, BlockModesParseTheirEventsAndFilters)
{
    const TriggerSpec blocked =
        specOf("Mode$ AttackerBlocked | ValidCard$ Card.Self | ValidBlocker$ Creature | Execute$ X");
    EXPECT_TRUE(blocked.supported());
    EXPECT_EQ(blocked.event, TriggerSpec::Event::AttackerBlocked);
    EXPECT_TRUE(blocked.selfOnly);
    const TriggerSpec pair =
        specOf("Mode$ AttackerBlockedByCreature | ValidCard$ Creature | ValidBlocker$ Card.Self | Execute$ X");
    EXPECT_TRUE(pair.supported());
    EXPECT_EQ(pair.event, TriggerSpec::Event::AttackerBlockedByCreature);
    const TriggerSpec unblocked =
        specOf("Mode$ AttackerUnblocked | ValidCard$ Card.Self | TriggerZones$ Battlefield | Execute$ X");
    EXPECT_TRUE(unblocked.supported());
    EXPECT_EQ(unblocked.event, TriggerSpec::Event::AttackerUnblocked);
    const TriggerSpec defender =
        specOf("Mode$ AttackerUnblocked | ValidCard$ Card.Self | ValidDefender$ Player | Execute$ X");
    EXPECT_TRUE(defender.supported());
    EXPECT_TRUE(defender.validDefender.accepts(AttackTargets::Kind::Player, false));
    const TriggerSpec amount =
        specOf("Mode$ AttackerBlocked | ValidCard$ Card.Self | ValidBlockerAmount$ GE2 | Execute$ X");
    EXPECT_TRUE(amount.supported());
    EXPECT_TRUE(amount.hasBlockerAmount);
    EXPECT_EQ(amount.blockerAmount.op, ConditionCompare::GE);
    EXPECT_EQ(amount.blockerAmount.value, 2);
    const TriggerSpec pairBlocked =
        specOf("Mode$ AttackerBlockedByCreature | ValidCard$ Card.Self | ValidBlocked$ Creature | Execute$ X");
    EXPECT_TRUE(pairBlocked.supported());
    EXPECT_EQ(pairBlocked.validBlocked.source, QStringLiteral("Creature"));
}

TEST(TriggerModeTable, ListsEachModeAndEventOnce)
{
    // A readable failure: QString has no gtest printer, so compare one sorted name per line instead of raw QSets.
    const auto lines = [](const QSet<QString> &set) {
        QStringList out(set.values());
        out.sort();
        return out.join(QLatin1Char('\n')).toStdString();
    };
    QSet<QString> names, apis;
    QHash<int, TriggerEventRule::Once> events;
    for (const TriggerMode &mode : TriggerModeRegistry::instance().modes()) {
        EXPECT_TRUE(mode.parse != nullptr) << mode.name.toStdString();
        EXPECT_FALSE(names.contains(mode.name)) << "duplicate mode " << mode.name.toStdString();
        names.insert(mode.name);
        for (const QString &api : mode.apis) {
            EXPECT_FALSE(apis.contains(api)) << "duplicate Mode$ " << api.toStdString();
            apis.insert(api);
        }
        for (const TriggerEventRule &rule : mode.events) {
            EXPECT_TRUE(rule.matches != nullptr);
            // Once/All variants share their base mode's event (server_trigger_offers.cpp groups them by
            // spec.batchScope); a duplicate is only wrong when neither rule is such a variant.
            const auto owner = events.constFind(int(rule.event));
            if (owner != events.constEnd()) {
                EXPECT_TRUE(rule.once != TriggerEventRule::Once::Never ||
                            owner.value() != TriggerEventRule::Once::Never)
                    << "duplicate event rule in " << mode.name.toStdString();
            } else {
                events.insert(int(rule.event), rule.once);
            }
        }
    }
    EXPECT_EQ(lines(names), lines(QSet<QString>{"AbilityCast",
                                                "Adapt",
                                                "Always",
                                                "Attached",
                                                "AttackerBlocked",
                                                "AttackerBlockedByCreature",
                                                "AttackerUnblocked",
                                                "AttackersDeclared",
                                                "AttackersDeclaredOneTarget",
                                                "Attacks",
                                                "BecomeMonarch",
                                                "BecomeMonstrous",
                                                "BecomeRenowned",
                                                "BecomesCrewed",
                                                "BecomesPlotted",
                                                "BecomesSaddled",
                                                "BecomesTarget",
                                                "Blocks",
                                                "Championed",
                                                "ChangesController",
                                                "ChangesZone",
                                                "ChangesZoneAll",
                                                "Clashed",
                                                "CollectEvidence",
                                                "CommitCrime",
                                                "Connives",
                                                "CounterAdded",
                                                "CounterAddedOnce",
                                                "CounterPlayerAddedAll",
                                                "CounterRemoved",
                                                "CounterRemovedOnce",
                                                "Countered",
                                                "Crewed",
                                                "Cycled",
                                                "DamageDone",
                                                "DamagePreventedOnce",
                                                "DayTimeChanges",
                                                "Destroyed",
                                                "Devoured",
                                                "Discarded",
                                                "DiscardedAll",
                                                "Discover",
                                                "Drawn",
                                                "DungeonCompleted",
                                                "Exerted",
                                                "Exiled",
                                                "Exploited",
                                                "Explores",
                                                "FacesDilemma",
                                                "Fight",
                                                "FightOnce",
                                                "FinalChapter",
                                                "FlippedCoin",
                                                "FlippedCoinOnce",
                                                "Foretell",
                                                "FullyUnlock",
                                                "GiveGift",
                                                "Investigated",
                                                "LandPlayed",
                                                "LifeGained",
                                                "LifeLost",
                                                "LosesGame",
                                                "ManaExpend",
                                                "ManifestDread",
                                                "Mutates",
                                                "PayCumulativeUpkeep",
                                                "PayLife",
                                                "Phase",
                                                "PhaseIn",
                                                "PhaseOut",
                                                "PhaseOutAll",
                                                "Proliferate",
                                                "RingTemptsYou",
                                                "RolledDie",
                                                "RolledDieOnce",
                                                "Sacrificed",
                                                "Saddled",
                                                "Scry",
                                                "SearchedLibrary",
                                                "Shuffled",
                                                "SpellAbilityCast",
                                                "SpellCast",
                                                "SpellCopy",
                                                "Stationed",
                                                "Surveil",
                                                "Taps",
                                                "TapsForMana",
                                                "TokenCreated",
                                                "TokenCreatedOnce",
                                                "Transformed",
                                                "TurnBegin",
                                                "TurnFaceUp",
                                                "Unattached",
                                                "UnlockDoor",
                                                "Untaps",
                                                "Vote"}));
    EXPECT_EQ(lines(apis), lines(QSet<QString>{"AbilityCast",
                                               "AbilityResolves",
                                               "AbilityTriggered",
                                               "Adapt",
                                               "Always",
                                               "Attached",
                                               "AttackerBlocked",
                                               "AttackerBlockedByCreature",
                                               "AttackerBlockedOnce",
                                               "AttackerUnblocked",
                                               "AttackerUnblockedOnce",
                                               "AttackersDeclared",
                                               "AttackersDeclaredOneTarget",
                                               "Attacks",
                                               "BecomeMonarch",
                                               "BecomeMonstrous",
                                               "BecomeRenowned",
                                               "BecomesCrewed",
                                               "BecomesPlotted",
                                               "BecomesSaddled",
                                               "BecomesTarget",
                                               "BecomesTargetOnce",
                                               "BlockersDeclared",
                                               "Blocks",
                                               "Championed",
                                               "ChangesController",
                                               "ChangesZone",
                                               "ChangesZoneAll",
                                               "Clashed",
                                               "CollectEvidence",
                                               "CommitCrime",
                                               "Connives",
                                               "CounterAdded",
                                               "CounterAddedAll",
                                               "CounterAddedOnce",
                                               "CounterPlayerAddedAll",
                                               "CounterRemoved",
                                               "CounterRemovedOnce",
                                               "CounterTypeAddedAll",
                                               "Countered",
                                               "Crewed",
                                               "Cycled",
                                               "DamageAll",
                                               "DamageDealtOnce",
                                               "DamageDone",
                                               "DamageDoneOnce",
                                               "DamagePreventedOnce",
                                               "DayTimeChanges",
                                               "Destroyed",
                                               "Devoured",
                                               "Discarded",
                                               "DiscardedAll",
                                               "Discover",
                                               "Drawn",
                                               "DungeonCompleted",
                                               "ExcessDamage",
                                               "Exerted",
                                               "Exiled",
                                               "Exploited",
                                               "Explores",
                                               "FacesDilemma",
                                               "Fight",
                                               "FightOnce",
                                               "FlippedCoin",
                                               "FlippedCoinOnce",
                                               "Foretell",
                                               "FullyUnlock",
                                               "GiveGift",
                                               "Investigated",
                                               "LandPlayed",
                                               "LifeGained",
                                               "LifeLost",
                                               "LifeLostAll",
                                               "LosesGame",
                                               "ManaAdded",
                                               "ManaExpend",
                                               "ManifestDread",
                                               "Milled",
                                               "MilledAll",
                                               "MilledOnce",
                                               "Mutates",
                                               "PayCumulativeUpkeep",
                                               "PayLife",
                                               "Phase",
                                               "PhaseIn",
                                               "PhaseOut",
                                               "PhaseOutAll",
                                               "Proliferate",
                                               "RingTemptsYou",
                                               "RolledDie",
                                               "RolledDieOnce",
                                               "Sacrificed",
                                               "SacrificedOnce",
                                               "Saddled",
                                               "Scry",
                                               "SearchedLibrary",
                                               "Shuffled",
                                               "SpellAbilityCast",
                                               "SpellAbilityCopy",
                                               "SpellCast",
                                               "SpellCastOrCopy",
                                               "SpellCopy",
                                               "Stationed",
                                               "Surveil",
                                               "TapAll",
                                               "Taps",
                                               "TapsForMana",
                                               "TokenCreated",
                                               "TokenCreatedOnce",
                                               "Transformed",
                                               "TurnBegin",
                                               "TurnFaceUp",
                                               "Unattached",
                                               "UnlockDoor",
                                               "UntapAll",
                                               "Untaps",
                                               "Vote"}));
    EXPECT_NE(TriggerModeRegistry::instance().ruleFor(TriggerSpec::Event::Attached), nullptr);
    EXPECT_NE(TriggerModeRegistry::instance().ruleFor(TriggerSpec::Event::TokenCreated), nullptr);
    EXPECT_NE(TriggerModeRegistry::instance().ruleFor(TriggerSpec::Event::TokenCreatedOnce), nullptr);
    EXPECT_NE(TriggerModeRegistry::instance().ruleFor(TriggerSpec::Event::ManaExpend), nullptr);
    EXPECT_NE(TriggerModeRegistry::instance().ruleFor(TriggerSpec::Event::Clashed), nullptr);
    EXPECT_NE(TriggerModeRegistry::instance().ruleFor(TriggerSpec::Event::RolledDie), nullptr);
    EXPECT_NE(TriggerModeRegistry::instance().ruleFor(TriggerSpec::Event::Entered), nullptr);
    EXPECT_NE(TriggerModeRegistry::instance().ruleFor(TriggerSpec::Event::Dies), nullptr);
    EXPECT_NE(TriggerModeRegistry::instance().ruleFor(TriggerSpec::Event::ZoneChanged), nullptr);
    EXPECT_NE(TriggerModeRegistry::instance().ruleFor(TriggerSpec::Event::Phase), nullptr);
    EXPECT_NE(TriggerModeRegistry::instance().ruleFor(TriggerSpec::Event::AttackersDeclared), nullptr);
    EXPECT_NE(TriggerModeRegistry::instance().ruleFor(TriggerSpec::Event::AttackerBlocked), nullptr);
    EXPECT_NE(TriggerModeRegistry::instance().ruleFor(TriggerSpec::Event::AttackerBlockedByCreature), nullptr);
    EXPECT_NE(TriggerModeRegistry::instance().ruleFor(TriggerSpec::Event::AttackerUnblocked), nullptr);
    EXPECT_NE(TriggerModeRegistry::instance().ruleFor(TriggerSpec::Event::Drawn), nullptr);
    EXPECT_NE(TriggerModeRegistry::instance().ruleFor(TriggerSpec::Event::Taps), nullptr);
    EXPECT_NE(TriggerModeRegistry::instance().ruleFor(TriggerSpec::Event::Untaps), nullptr);
    EXPECT_NE(TriggerModeRegistry::instance().ruleFor(TriggerSpec::Event::LifeGained), nullptr);
    EXPECT_NE(TriggerModeRegistry::instance().ruleFor(TriggerSpec::Event::LifeLost), nullptr);
    EXPECT_NE(TriggerModeRegistry::instance().ruleFor(TriggerSpec::Event::BecomesTarget), nullptr);
    EXPECT_NE(TriggerModeRegistry::instance().ruleFor(TriggerSpec::Event::ChapterResolved), nullptr);
    EXPECT_NE(TriggerModeRegistry::instance().ruleFor(TriggerSpec::Event::ChapterTriggered), nullptr);
    EXPECT_NE(TriggerModeRegistry::instance().ruleFor(TriggerSpec::Event::ChangesZoneAll), nullptr);
    EXPECT_NE(TriggerModeRegistry::instance().ruleFor(TriggerSpec::Event::Discarded), nullptr);
    EXPECT_NE(TriggerModeRegistry::instance().ruleFor(TriggerSpec::Event::Cycled), nullptr);
    EXPECT_EQ(TriggerModeRegistry::instance().ruleFor(TriggerSpec::Event::None), nullptr);
}

TEST(TriggerModeTable, CycledReadsItsParametersAndKeepsLimitsManual)
{
    const TriggerSpec self = specOf("Mode$ Cycled | ValidCard$ Card.Self | Execute$ X");
    EXPECT_EQ(self.event, TriggerSpec::Event::Cycled);
    EXPECT_TRUE(self.selfOnly);
    EXPECT_TRUE(self.unsupported.isEmpty());
    const TriggerSpec watcher =
        specOf("Mode$ Cycled | ValidCard$ Card.YouOwn | TriggerZones$ Battlefield | ValidPlayer$ You | Execute$ X");
    EXPECT_FALSE(watcher.selfOnly);
    EXPECT_TRUE(watcher.unsupported.isEmpty());
    // FirstTime$ True is read generically as one offer a turn (the activation counter); other limits stay manual.
    const TriggerSpec first = specOf("Mode$ Cycled | ValidCard$ Card | FirstTime$ True | Execute$ X");
    EXPECT_TRUE(first.unsupported.isEmpty());
    EXPECT_EQ(first.activationLimit, 1);
    EXPECT_TRUE(specOf("Mode$ Cycled | ValidCard$ Card | TriggerZones$ Graveyard | Execute$ X").unsupported.isEmpty());
    // A hand watcher is a watcher too: a card can carry a static trigger while it waits in hand.
    EXPECT_TRUE(specOf("Mode$ Cycled | ValidCard$ Card | TriggerZones$ Hand | Execute$ X").unsupported.isEmpty());
    EXPECT_FALSE(specOf("Mode$ Cycled | ValidCard$ Card | TriggerZones$ Ante | Execute$ X").unsupported.isEmpty());
}

TEST(AltCastSpecTypeCycling, SearchLinkIsSupported)
{
    const rules::AltCastSpec spec = rules::AltCastSpec::parse(QStringLiteral("TypeCycling:Basic:2"));
    ASSERT_TRUE(spec.isSupported());
    EXPECT_TRUE(rules::checkAbilityLink(spec.typeCyclingLink()).isEmpty());
    EXPECT_EQ(spec.typeCyclingLink().param(QStringLiteral("ChangeType")), QStringLiteral("Land.Basic"));
    EXPECT_TRUE(rules::isTypeCyclingOffer(rules::kTypeCyclingOfferBase));
    EXPECT_FALSE(rules::isTypeCyclingOffer(1000));
}

TEST(TriggerModeTable, ChangesZoneAllReadsZonesAndKeepsLimitsManual)
{
    const TriggerSpec ok = specOf("Mode$ ChangesZoneAll | ValidCards$ Creature.YouCtrl | Origin$ Battlefield | "
                                  "Destination$ Graveyard,Exile | TriggerZones$ Battlefield | Execute$ X");
    EXPECT_EQ(ok.event, TriggerSpec::Event::ChangesZoneAll);
    EXPECT_EQ(ok.originZones, QStringList{"table"});
    EXPECT_EQ(ok.destinationZones, (QStringList{"grave", "rfg"}));
    const TriggerSpec any = specOf("Mode$ ChangesZoneAll | ValidCards$ Card.YouOwn | Origin$ Graveyard | "
                                   "Destination$ Any | Execute$ X");
    EXPECT_TRUE(any.destinationZones.isEmpty());
    const TriggerSpec limited = specOf("Mode$ ChangesZoneAll | ValidCards$ Card.YouOwn | Destination$ Battlefield | "
                                       "ActivationLimit$ 1 | Execute$ X");
    // The spec lets ActivationLimit$ through; checkTrigger keeps the trigger manual.
    EXPECT_TRUE(limited.supported());
    const TriggerSpec ante = specOf("Mode$ ChangesZoneAll | ValidCards$ Card | Destination$ Ante | Execute$ X");
    EXPECT_TRUE(ante.unsupported.contains("trigger-zone:Destination.Ante"));
}

TEST(TriggerModeTable, ChangesZoneAllReadsTurnFilter)
{
    const TriggerSpec mine = specOf("Mode$ ChangesZoneAll | ValidCards$ Card.YouOwn | Destination$ Graveyard | "
                                    "PlayerTurn$ True | Execute$ X");
    EXPECT_TRUE(mine.supported());
    EXPECT_EQ(mine.turn, TriggerSpec::TurnFilter::YourTurn);
    const TriggerSpec theirs = specOf("Mode$ ChangesZoneAll | ValidCards$ Card.YouOwn | Destination$ Graveyard | "
                                      "OpponentTurn$ True | Execute$ X");
    EXPECT_TRUE(theirs.supported());
    EXPECT_EQ(theirs.turn, TriggerSpec::TurnFilter::OpponentTurn);
    const TriggerSpec both = specOf("Mode$ ChangesZoneAll | ValidCards$ Card | PlayerTurn$ True | "
                                    "OpponentTurn$ True | Execute$ X");
    EXPECT_FALSE(both.supported());

    const auto *rule = TriggerModeRegistry::instance().ruleFor(TriggerSpec::Event::ChangesZoneAll);
    ASSERT_NE(rule, nullptr);
    CardFacts facts = creature(true, false);
    facts.youOwn = true;
    facts.ownerKnown = true;
    TriggerContext context;
    context.destinationZone = QStringLiteral("grave");
    context.batch.append(facts);
    context.controllerIsTurnPlayer = true;
    EXPECT_TRUE(rule->matches(mine, context));
    EXPECT_FALSE(rule->matches(theirs, context));
    context.controllerIsTurnPlayer = false;
    EXPECT_FALSE(rule->matches(mine, context));
    EXPECT_TRUE(rule->matches(theirs, context));
}

TEST(TriggerModeTable, PhaseValidPlayerQualifiers)
{
    const TriggerSpec other = specOf("Mode$ Phase | Phase$ Upkeep | ValidPlayer$ Player.Other | Execute$ X");
    EXPECT_TRUE(other.phaseReady);
    EXPECT_EQ(other.player, TriggerSpec::PlayerFilter::Opponent);
    const TriggerSpec monarch = specOf("Mode$ Phase | Phase$ Upkeep | ValidPlayer$ Player.isMonarch | Execute$ X");
    EXPECT_TRUE(monarch.phaseReady);
    EXPECT_EQ(monarch.player, TriggerSpec::PlayerFilter::Monarch);
    const TriggerSpec enchanted = specOf("Mode$ Phase | Phase$ Upkeep | ValidPlayer$ Player.EnchantedBy | Execute$ X");
    EXPECT_TRUE(enchanted.phaseReady);
    EXPECT_EQ(enchanted.player, TriggerSpec::PlayerFilter::EnchantedPlayer);

    const auto *rule = TriggerModeRegistry::instance().ruleFor(TriggerSpec::Event::Phase);
    ASSERT_NE(rule, nullptr);
    TriggerContext context;
    context.phase = 1;
    context.turnPlayerIsMonarch = true;
    EXPECT_TRUE(rule->matches(monarch, context));
    context.turnPlayerIsMonarch = false;
    EXPECT_FALSE(rule->matches(monarch, context));
}

TEST(TriggerModeTable, UntapsLifeLostSpellCastOrCopyAndZoneChangedParse)
{
    const TriggerSpec untaps = specOf("Mode$ Untaps | ValidCard$ Card | TriggerZones$ Battlefield | Execute$ X");
    EXPECT_EQ(untaps.event, TriggerSpec::Event::Untaps);
    EXPECT_TRUE(untaps.supported());

    const TriggerSpec lifeLost = specOf("Mode$ LifeLost | ValidPlayer$ Opponent | PlayerTurn$ True | "
                                        "TriggerZones$ Battlefield | Execute$ X");
    EXPECT_EQ(lifeLost.event, TriggerSpec::Event::LifeLost);
    EXPECT_EQ(lifeLost.player, TriggerSpec::PlayerFilter::Opponent);
    EXPECT_EQ(lifeLost.turn, TriggerSpec::TurnFilter::YourTurn);
    EXPECT_TRUE(lifeLost.supported());
    // FirstTime$ True is one offer a turn, counted by the server's activation limit.
    EXPECT_TRUE(specOf("Mode$ LifeLost | ValidPlayer$ Opponent | FirstTime$ True | Execute$ X").supported());

    const TriggerSpec magecraft = specOf("Mode$ SpellCastOrCopy | ValidCard$ Instant,Sorcery | "
                                         "ValidActivatingPlayer$ You | TriggerZones$ Battlefield | Execute$ X");
    EXPECT_EQ(magecraft.event, TriggerSpec::Event::SpellCast);
    EXPECT_TRUE(magecraft.supported());

    const TriggerSpec toGrave = specOf("Mode$ ChangesZone | Origin$ Any | Destination$ Graveyard | "
                                       "ValidCard$ Creature.!token+OppOwn | TriggerZones$ Battlefield | Execute$ X");
    EXPECT_EQ(toGrave.event, TriggerSpec::Event::ZoneChanged);
    EXPECT_TRUE(toGrave.originZones.isEmpty());
    EXPECT_EQ(toGrave.destinationZones, QStringList{"grave"});
    EXPECT_TRUE(toGrave.supported());

    const TriggerSpec multiOrigin = specOf("Mode$ ChangesZone | Origin$ Hand,Graveyard,Exile,Stack,Library,Command | "
                                           "Destination$ Graveyard | ValidCard$ Creature.Other | Execute$ X");
    EXPECT_EQ(multiOrigin.event, TriggerSpec::Event::ZoneChanged);
    EXPECT_EQ(multiOrigin.originZones.size(), 6);
    EXPECT_EQ(multiOrigin.destinationZones, QStringList{"grave"});
    EXPECT_TRUE(multiOrigin.supported());

    const TriggerSpec leaveTable =
        specOf("Mode$ ChangesZone | Origin$ Battlefield | ValidCard$ Card.Self | Execute$ X");
    EXPECT_EQ(leaveTable.event, TriggerSpec::Event::Dies);
    EXPECT_TRUE(leaveTable.destinationZones.isEmpty());
    EXPECT_TRUE(leaveTable.supported());

    const TriggerSpec ante =
        specOf("Mode$ ChangesZone | Origin$ Battlefield | Destination$ Ante | ValidCard$ Card | Execute$ X");
    EXPECT_FALSE(ante.supported());
    EXPECT_TRUE(ante.unsupported.contains("trigger-zone:Destination.Ante"));
}

TEST(TriggerModeTable, UnknownModeStaysUnsupportedWithTheSameReason)
{
    EXPECT_EQ(TriggerModeRegistry::instance().find("NoSuchMode"), nullptr);
    const TriggerSpec spec = specOf("Mode$ NoSuchMode | Execute$ X");
    EXPECT_FALSE(spec.supported());
    EXPECT_EQ(spec.event, TriggerSpec::Event::None);
    EXPECT_EQ(spec.unsupported, QStringList{"trigger:NoSuchMode"});
}

TEST(TriggerModeTable, DiscardedReadsCardAndPlayerAndKeepsCauseManual)
{
    const TriggerSpec ok = specOf("Mode$ Discarded | ValidPlayer$ You | ValidCard$ Creature.YouOwn | "
                                  "TriggerZones$ Battlefield | Execute$ X");
    EXPECT_EQ(ok.event, TriggerSpec::Event::Discarded);
    EXPECT_EQ(ok.player, TriggerSpec::PlayerFilter::You);
    EXPECT_TRUE(ok.supported()) << ok.unsupported.join(",").toStdString();
    EXPECT_TRUE(specOf("Mode$ Discarded | ValidCard$ Card | Execute$ X").supported());
    EXPECT_FALSE(specOf("Mode$ Discarded | ValidCard$ Card | ValidCause$ Spell | Execute$ X").supported());
    // Player.Other is every player but the watcher's controller: the same filter as Opponent.
    const TriggerSpec other = specOf("Mode$ Discarded | ValidPlayer$ Player.Other | ValidCard$ Card | Execute$ X");
    EXPECT_EQ(other.player, TriggerSpec::PlayerFilter::Opponent);
    EXPECT_TRUE(other.supported()) << other.unsupported.join(",").toStdString();
    EXPECT_TRUE(specOf("Mode$ Discarded | ValidCard$ Card | TriggerZones$ Graveyard | Execute$ X").supported());
    // A hand watcher is a watcher too; Ante is a Forge zone the server has no place for.
    EXPECT_TRUE(specOf("Mode$ Discarded | ValidCard$ Card | TriggerZones$ Hand | Execute$ X").supported());
    EXPECT_FALSE(specOf("Mode$ Discarded | ValidCard$ Card | TriggerZones$ Ante | Execute$ X").supported());
}

TEST(TriggerSpecGate, EveryModeReadsTheSharedInterveningIf)
{
    for (const QString &line : QStringList{
             "Mode$ ChangesZone | Destination$ Battlefield | ValidCard$ Card.Self | IsPresent$ Creature.YouCtrl | "
             "PresentCompare$ GE2 | Execute$ X",
             "Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Card.Self | "
             "IsPresent$ Creature.YouCtrl | Execute$ X",
             "Mode$ Drawn | ValidCard$ Card.YouCtrl | IsPresent$ Creature.YouCtrl | Execute$ X",
             "Mode$ Attacks | ValidCard$ Card.Self | IsPresent$ Creature.YouCtrl | Execute$ X",
             "Mode$ Phase | Phase$ Upkeep | IsPresent$ Creature.YouCtrl | PresentCompare$ GE2 | Execute$ X"}) {
        const TriggerSpec s = specOf(line);
        EXPECT_TRUE(s.supported()) << line.toStdString() << ": " << s.unsupported.join(", ").toStdString();
        EXPECT_TRUE(s.gate.conditional) << line.toStdString();
        EXPECT_TRUE(s.gate.hasPresence) << line.toStdString();
    }
    const TriggerSpec ungated = specOf("Mode$ Drawn | ValidCard$ Card.YouCtrl | Execute$ X");
    EXPECT_FALSE(ungated.gate.conditional);
}

TEST(TriggerSpecGate, UnsupportedConditionsKeepTheTriggerManualWithAReason)
{
    const TriggerSpec zone =
        specOf("Mode$ Drawn | ValidCard$ Card.YouCtrl | IsPresent$ Creature | PresentZone$ Hand | Execute$ X");
    EXPECT_FALSE(zone.supported());
    EXPECT_TRUE(zone.unsupported.contains("trigger-param:Drawn.PresentZone"));
    const TriggerSpec second = specOf("Mode$ Drawn | ValidCard$ Card.YouCtrl | IsPresent3$ Creature | Execute$ X");
    EXPECT_FALSE(second.supported());
    EXPECT_TRUE(second.unsupported.contains("trigger-param:Drawn.IsPresent3"));
    const TriggerSpec named = specOf("Mode$ Drawn | ValidCard$ Card.YouCtrl | Condition$ Bogus | Execute$ X");
    EXPECT_FALSE(named.supported());
    EXPECT_TRUE(named.unsupported.contains("trigger-param:Drawn.Condition"));
}

TEST(TriggerModeTable, ScryLandPlayedAndCounterAddedOnceReadTheirParameters)
{
    const TriggerSpec scry = specOf("Mode$ Scry | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ X");
    EXPECT_EQ(scry.event, TriggerSpec::Event::Scry);
    EXPECT_EQ(scry.player, TriggerSpec::PlayerFilter::You);
    EXPECT_TRUE(scry.unsupported.isEmpty());
    EXPECT_EQ(specOf("Mode$ Surveil | ValidPlayer$ Opponent | Execute$ X").event, TriggerSpec::Event::Surveil);
    EXPECT_TRUE(specOf("Mode$ Scry | ValidPlayer$ You | ToBottom$ True | Execute$ X").unsupported.isEmpty());
    EXPECT_FALSE(specOf("Mode$ Scry | ValidPlayer$ You | ToBottom$ Bogus | Execute$ X").unsupported.isEmpty());

    const TriggerSpec land = specOf("Mode$ LandPlayed | ValidCard$ Land.YouCtrl | Origin$ Exile | Execute$ X");
    EXPECT_EQ(land.event, TriggerSpec::Event::LandPlayed);
    EXPECT_EQ(land.originZones, QStringList{"rfg"});
    EXPECT_TRUE(land.unsupported.isEmpty());
    EXPECT_FALSE(specOf("Mode$ LandPlayed | ValidCard$ Land | ValidSA$ Spell | Execute$ X").unsupported.isEmpty());

    const TriggerSpec counters =
        specOf("Mode$ CounterAddedOnce | ValidCard$ Card.Self | CounterType$ P1P1 | Execute$ X");
    EXPECT_EQ(counters.event, TriggerSpec::Event::CounterAddedOnce);
    EXPECT_EQ(counters.counterType, QStringLiteral("+1/+1"));
    EXPECT_TRUE(counters.unsupported.isEmpty());
    EXPECT_FALSE(
        specOf("Mode$ CounterAddedOnce | ValidCard$ Card | CounterType$ P1P1,M1M1 | Execute$ X").unsupported.isEmpty());
    EXPECT_FALSE(
        specOf("Mode$ CounterAddedOnce | ValidCard$ Card | ValidSource$ Card | Execute$ X").unsupported.isEmpty());
}

TEST(TriggerModeTable, CounterRemovedTriggerZonesOnlyAcceptBattlefieldAndExile)
{
    for (const QString &mode : {QStringLiteral("CounterRemoved"), QStringLiteral("CounterRemovedOnce")}) {
        const QString reason = QStringLiteral("trigger-param:") + mode + QStringLiteral(".TriggerZones");
        const QString base = QStringLiteral("Mode$ ") + mode + QStringLiteral(" | ValidCard$ Card.Self");
        const TriggerSpec omitted = specOf(base + QStringLiteral(" | Execute$ X"));
        EXPECT_TRUE(omitted.supported()) << mode.toStdString();
        EXPECT_TRUE(omitted.unsupported.isEmpty()) << omitted.unsupported.join(",").toStdString();
        for (const QString &zones :
             {QStringLiteral("Battlefield"), QStringLiteral("Exile"), QStringLiteral("Battlefield,Exile")}) {
            const TriggerSpec ok =
                specOf(base + QStringLiteral(" | TriggerZones$ ") + zones + QStringLiteral(" | Execute$ X"));
            EXPECT_TRUE(ok.supported()) << mode.toStdString() << " " << zones.toStdString();
            EXPECT_TRUE(ok.unsupported.isEmpty()) << ok.unsupported.join(",").toStdString();
        }
        for (const QString &zones :
             {QStringLiteral("Graveyard"), QStringLiteral("Command"), QStringLiteral("Hand"), QStringLiteral("Library"),
              QStringLiteral("Stack"), QStringLiteral("Battlefield,Graveyard"), QStringLiteral("Ante")}) {
            const TriggerSpec bad =
                specOf(base + QStringLiteral(" | TriggerZones$ ") + zones + QStringLiteral(" | Execute$ X"));
            EXPECT_FALSE(bad.supported()) << mode.toStdString() << " " << zones.toStdString();
            EXPECT_EQ(bad.unsupported.count(reason), 1)
                << mode.toStdString() << " " << zones.toStdString() << ": " << bad.unsupported.join(",").toStdString();
        }
    }
}

TEST(TriggerModeTable, BecomesTargetValiantTrueIsOncePerTurnOtherValuesStayManual)
{
    const TriggerSpec valiant =
        specOf("Mode$ BecomesTarget | ValidTarget$ Card.Self | ValidSource$ SpellAbility.YouCtrl | "
               "TriggerZones$ Battlefield | Valiant$ True | Execute$ X");
    EXPECT_EQ(valiant.event, TriggerSpec::Event::BecomesTarget);
    EXPECT_TRUE(valiant.unsupported.isEmpty()) << valiant.unsupported.join(",").toStdString();
    EXPECT_EQ(valiant.activationLimit, 1);
    const TriggerSpec odd = specOf("Mode$ BecomesTarget | ValidTarget$ Card.Self | Valiant$ False | Execute$ X");
    EXPECT_TRUE(odd.unsupported.contains("trigger-param:BecomesTarget.Valiant"));
    EXPECT_EQ(odd.activationLimit, 0);
    const TriggerSpec first = specOf("Mode$ BecomesTarget | ValidTarget$ Card.Self | FirstTime$ True | Execute$ X");
    EXPECT_FALSE(first.unsupported.contains("trigger-param:BecomesTarget.FirstTime")); // supported
}

// Phase$ Untap is read only on `Static$ True` lines (and an Effect's own ending line); Phase$
// Cleanup is read for ordinary lines too, since the server waits there for the step's triggers.
TEST(TriggerSpec, UntapNeedsStaticTrue)
{
    const TriggerSpec untap = specOf("Mode$ Phase | Phase$ Untap | ValidPlayer$ You | Static$ True | Execute$ X");
    EXPECT_EQ(untap.phase, 0);
    EXPECT_TRUE(untap.staticCleanup);
    EXPECT_TRUE(untap.staticRuns);
    EXPECT_TRUE(untap.unsupported.isEmpty());
    const TriggerSpec cleanup = specOf("Mode$ Phase | Phase$ Cleanup | Static$ True | Execute$ X");
    EXPECT_EQ(cleanup.phase, 11);
    EXPECT_TRUE(cleanup.staticRuns);
    const TriggerSpec plain = specOf("Mode$ Phase | Phase$ Untap | Execute$ X");
    EXPECT_FALSE(plain.phaseReady);
    EXPECT_TRUE(plain.unsupported.contains("trigger-param:Phase.Phase"));
    EXPECT_FALSE(plain.staticRuns);
    const TriggerSpec plainCleanup = specOf("Mode$ Phase | Phase$ Cleanup | Execute$ X");
    EXPECT_TRUE(plainCleanup.phaseReady);
    EXPECT_EQ(plainCleanup.phase, 11);
    EXPECT_FALSE(plainCleanup.staticRuns);
}

TEST(TriggerSpec, EndsEffectLineReadsUntapWithoutStatic)
{
    const TriggerSpec spec = specOf("Mode$ Phase | Phase$ Untap | Execute$ __kw_EndsEffectNoop");
    EXPECT_EQ(spec.phase, 0);
    EXPECT_TRUE(spec.unsupported.isEmpty());
    EXPECT_TRUE(spec.phaseReady);
}

TEST(TriggerSpec, UntapAndCleanupMatchOnlyTheirOwnStep)
{
    const TriggerSpec untap = specOf("Mode$ Phase | Phase$ Untap | ValidPlayer$ You | Static$ True | Execute$ X");
    const TriggerEventRule *rule = TriggerModeRegistry::instance().ruleFor(TriggerSpec::Event::Phase);
    ASSERT_NE(rule, nullptr);
    TriggerContext context;
    context.controllerIsTurnPlayer = true;
    context.phase = 0;
    EXPECT_TRUE(rule->matches(untap, context));
    context.phase = 1;
    EXPECT_FALSE(rule->matches(untap, context));
    context.phase = 0;
    context.controllerIsTurnPlayer = false;
    EXPECT_FALSE(rule->matches(untap, context));
}
