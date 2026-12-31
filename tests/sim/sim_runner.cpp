/** @file sim_runner.cpp
 *  @brief Hands-off 4-player Commander simulation. Every action goes through Server_Player::processGameCommand with the
 *  protobuf commands a client sends: setup is Command_DeckSelect + Command_ReadyStart, the bot discovers plays with
 *  Command_QueryCardSupport / Command_QueryValidTargets and pays only through Command_TapForMana + Command_PayCost.
 *  See docs/sim-runner.md for the simulator design and docs/sim-telemetry.md for telemetry and flags.
 *
 *  Usage (one game): sim_runner --decks a.cod b.cod c.cod d.cod [--cards <cardsfolder>] [--seed N] [--turns N]
 *                               [--transcripts <dir>]
 *  Usage (suite):    sim_runner [--transcripts <dir>] [--gtest_filter=...]   (Tier A always, Tier B with
 * FORGE_CARDSFOLDER) Invariants checked: 1 hang / action budget, 2 card conservation + pointer integrity, 3
 * CardRulesState lifecycle hygiene, 4 reconnect snapshot parity and hidden-zone privacy.
 *  @ingroup Tests
 */

#include "sim_driver.h"
#include "sim_probes.h"
#include "sim_scenario_emit.h"

using namespace sim;

namespace
{

// ----- suites
// ---------------------------------------------------------------------------------------------------------

QStringList tierADecks()
{
    QStringList out;
    for (const char *k : {"a", "b", "c", "d"}) {
        out << QString("%1/fixtures/decks/sim_pod_%2.cod").arg(g_sourceDir, k);
    }
    return out;
}

QStringList tierBDecks()
{
    QStringList out;
    for (const char *k : {"triggers", "counters", "impulse", "combat"}) {
        out << QString("%1/decks/pod_%2.cod").arg(g_sourceDir, k);
    }
    return out;
}

Options podOptions(const QStringList &decks, const QString &cards, quint64 seed)
{
    Options opt;
    opt.decks = decks;
    opt.cards = cards;
    opt.seed = seed;
    opt.transcripts = g_transcripts;
    opt.policy = g_policy;
    opt.probeUndo = g_probeUndo;
    opt.probeRate = g_probeRate;
    opt.invariants = g_invariants;
    return opt;
}

Result runPod(const Options &opt, const QString &tier)
{
    Sim sim(opt);
    const Result r = sim.run();
    emitTelemetry(opt, r, tier);
    return r;
}

/// Suite 3 (sim-invariants): the same pods with --probe-undo and/or --policy adversarial. Opt in with SIM_SUITE3=1.
bool suite3Enabled()
{
    return qEnvironmentVariable("SIM_SUITE3") == "1";
}

class PodTest : public ::testing::TestWithParam<quint64>
{
};

TEST_P(PodTest, TierASyntheticPod)
{
    const Options opt = podOptions(tierADecks(), g_sourceDir + "/fixtures/cardsfolder", GetParam());
    const Result r = runPod(opt, "A");
    EXPECT_TRUE(r.error.isEmpty()) << r.error.toStdString() << "\nbundle: " << r.bundleDir.toStdString();
    EXPECT_GE(r.turnsPlayed, 2 * SEATS) << "the pod stopped early"; // a pod may end sooner by elimination
    EXPECT_GT(r.spellsCast, 0) << "the bot never cast a spell";
    if (opt.policy == "normal") {
        EXPECT_EQ(r.manaFailures, 0) << "mana source failures";
    }
    std::cout << "[  SIM     ] seed " << GetParam() << ": turns " << r.turnsPlayed << ", spells " << r.spellsCast
              << ", taps " << r.manaTaps << ", attacks " << r.attacks << std::endl;
}

TEST_P(PodTest, TierBRealCardPod)
{
    if (g_cards.isEmpty()) {
        if (qEnvironmentVariable("VERIFY_STRICT") == "1") {
            FAIL() << "no cards folder (FORGE_CARDSFOLDER or --cards); a skip is not a pass under VERIFY_STRICT=1";
        }
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    const Result r = runPod(podOptions(tierBDecks(), g_cards, GetParam()), "B");
    EXPECT_TRUE(r.error.isEmpty()) << r.error.toStdString() << "\nbundle: " << r.bundleDir.toStdString();
}

TEST_P(PodTest, Suite3ProbeUndoTierA)
{
    if (!suite3Enabled()) {
        GTEST_SKIP() << "SIM_SUITE3=1 enables the undo probe suite";
    }
    Options opt = podOptions(tierADecks(), g_sourceDir + "/fixtures/cardsfolder", GetParam());
    opt.probeUndo = true;
    const Result r = runPod(opt, "A");
    EXPECT_TRUE(r.error.isEmpty()) << r.error.toStdString() << "\nbundle: " << r.bundleDir.toStdString();
    EXPECT_GT(r.probesResolve + r.probesMana, 0) << "no probe ran";
}

TEST_P(PodTest, Suite3AdversarialTierA)
{
    if (!suite3Enabled()) {
        GTEST_SKIP() << "SIM_SUITE3=1 enables the adversarial suite";
    }
    Options opt = podOptions(tierADecks(), g_sourceDir + "/fixtures/cardsfolder", GetParam());
    opt.probeUndo = true;
    opt.policy = "adversarial";
    const Result r = runPod(opt, "A");
    EXPECT_TRUE(r.error.isEmpty()) << r.error.toStdString() << "\nbundle: " << r.bundleDir.toStdString();
}

TEST_P(PodTest, Suite3ProbeUndoTierB)
{
    if (!suite3Enabled() || g_cards.isEmpty()) {
        GTEST_SKIP() << "SIM_SUITE3=1 and FORGE_CARDSFOLDER enable the Tier B probe";
    }
    Options opt = podOptions(tierBDecks(), g_cards, GetParam());
    opt.probeUndo = true;
    const Result r = runPod(opt, "B");
    EXPECT_TRUE(r.error.isEmpty()) << r.error.toStdString() << "\nbundle: " << r.bundleDir.toStdString();
}

TEST(ShrinkerTest, FindingStepOfUnpaidSpellIsItsPayment)
{
    const QList<QJsonObject> steps{
        {{"do", "move"}}, {{"do", "tap_for_mana"}}, {{"do", "pay_cost"}}, {{"do", "undo"}, {"what", "mana"}}};
    EXPECT_EQ(findingStepFor(steps, "unpaid: PAY_REFUSED: Shock code 3 "), 2);
}

/// A refused mana tap's finding is the tap itself, not the move that undoes the spell afterwards.
TEST(ShrinkerTest, FindingStepOfRefusedTapIsTheTap)
{
    const QList<QJsonObject> steps{{{"do", "move"}}, {{"do", "tap_for_mana"}}, {{"do", "move"}}};
    EXPECT_EQ(findingStepFor(steps, "unpaid: MANA_REFUSED: code , A tapping # for G (X)"), 1);
}

/// A refusal the rules require is a limit of the probe, not a gap; the engine's own "by hand" gaps stay findings.
TEST(ProbeLimitTest, RefusalsTheRulesRequireAreProbeLimits)
{
    for (const QString &why :
         {"unpaid: PAY_REFUSED: X code Discard</Card> isn't there to pay with: pay by hand",
          "unpaid: PAY_REFUSED: X code X can't be cast in this phase",
          "unpaid: PAY_REFUSED: X code Y forbids casting X",
          "X refused, code 3: server: X can only be activated from the graveyard",
          "X refused, code 3: server: X can only be activated as a sorcery (your main phase, empty stack)",
          "X refused, code 3: server: X can only boast if it attacked this turn",
          "X refused, code 3: server: X can't be cast now (its condition is not met)",
          "RESOLVE_REFUSED: X code 3: no legal target for X",
          "RESOLVE_REFUSED: X code 3: this spell has no legal choice of modes",
          "RESOLVE_REFUSED: X code 3: this spell's targets must have different controllers; change an arrow"}) {
        EXPECT_TRUE(refusalIsByTheRules(why)) << why.toStdString();
    }
    for (const QString &why :
         {"RESOLVE_REFUSED: X code 3: this spell has no damage amount the server can read",
          "X refused, code 3: server: X can only be activated by hand: its activation limit can't be counted ",
          "RESOLVE_REFUSED: X code 3: not automated yet ()"}) {
        EXPECT_FALSE(refusalIsByTheRules(why)) << why.toStdString();
    }
}

/// "is not a legal target" stays a finding when the arrow came from the server's own legal-target list.
TEST(ProbeLimitTest, IllegalTargetFromServerListIsAFinding)
{
    const QString why = "RESOLVE_REFUSED: X code 3: Y is not a legal target (Z)";
    EXPECT_TRUE(refusalIsByTheRules(why));
    EXPECT_FALSE(refusalIsByTheRules(why, true));
    EXPECT_TRUE(refusalIsByTheRules("no legal target for X", true));
}

/// A refused multi-record undo is a partial rewind (probe limit); a refused single-record undo must change nothing.
TEST(ProbeLimitTest, RefusedMultiRecordUndoIsPartialRewind)
{
    EXPECT_TRUE(refusedUndoIsPartialRewind(2));
    EXPECT_TRUE(refusedUndoIsPartialRewind(5));
    EXPECT_FALSE(refusedUndoIsPartialRewind(1));
    EXPECT_FALSE(refusedUndoIsPartialRewind(0));
}

/// Command-log classification turns unlogged/late refusals into "refused" while skipping rules-required refusals,
/// arrow-drawing retries in resolveStack(), intermediate Command_PromptResponse candidate retries, and refused
/// Command_UndoResolve probes handled by probeResolve().
TEST(ProbeLimitTest, FirstProbeRefusalFiltersExpectedProbePaths)
{
    const QString okLine = "[t1 A main1] A [Command_ResolveCard.ext] { card_id: 42 }  # resolve Bear -> code 1";
    EXPECT_TRUE(firstProbeRefusal({okLine}).isEmpty());

    const QString byHand = "[t1 A main1] A [Command_ResolveCard.ext] { card_id: 42 }  # resolve Foo  [refused: resolve "
                           "it by hand] -> code 11";
    EXPECT_EQ(firstProbeRefusal({okLine, byHand}), byHand);

    const QString code3Gap = "[t1 A main1] A [Command_ResolveCard.ext] { card_id: 42 }  # resolve Foo  [refused: not "
                             "automated yet] -> code 3";
    EXPECT_EQ(firstProbeRefusal({code3Gap}), code3Gap);

    const QString bareCode11 = "[t1 A main1] A [Command_ResolveCard.ext] { card_id: 42 }  # resolve Foo -> code 11";
    EXPECT_EQ(firstProbeRefusal({bareCode11}), bareCode11);

    // Rules-required refusal is still ok; illegal target from the server's own list stays refused.
    const QString noTarget = "[t1 A main1] A [Command_ResolveCard.ext] { card_id: 42 }  # resolve Foo  [refused: no "
                             "legal target for Foo] -> code 3";
    EXPECT_TRUE(firstProbeRefusal({noTarget}).isEmpty());

    const QString badServerTarget = "[t1 A main1] A [Command_ResolveCard.ext] { card_id: 42 }  # resolve Foo  "
                                    "[refused: Bar is not a legal target (Z)] -> code 3";
    EXPECT_TRUE(firstProbeRefusal({badServerTarget}, false).isEmpty());
    EXPECT_EQ(firstProbeRefusal({badServerTarget}, true), badServerTarget);

    // Arrow retry in resolveStack(): initial "draw an arrow" prompt is skipped when retried with "(arrow drawn)".
    const QString drawArrowPrompt =
        "[t1 A main1] A [Command_ResolveCard.ext] { card_id: 42 }  # resolve Foo  "
        "[refused: draw an arrow from this spell on the stack to its target, then resolve] -> code 11";
    const QString queryTargets =
        "[t1 A main1] A [Command_QueryValidTargets.ext] { card_id: 42 }  # query targets of the stack object -> code 1";
    const QString arrow =
        "[t1 A main1] A [Command_CreateArrow.ext] { start_card_id: 42 }  # arrow for the stack object -> code 1";
    const QString retryOk =
        "[t1 A main1] A [Command_ResolveCard.ext] { card_id: 42 }  # resolve Foo (arrow drawn) -> code 1";
    const QString retryRefused =
        "[t1 A main1] A [Command_ResolveCard.ext] { card_id: 42 }  # resolve Foo (arrow drawn)  "
        "[refused: resolve it by hand] -> code 11";
    EXPECT_TRUE(firstProbeRefusal({drawArrowPrompt, queryTargets, arrow, retryOk}).isEmpty());
    EXPECT_EQ(firstProbeRefusal({drawArrowPrompt, queryTargets, arrow, retryRefused}), retryRefused);
    EXPECT_EQ(firstProbeRefusal({drawArrowPrompt, queryTargets}), drawArrowPrompt);

    // Refused Command_UndoResolve probes have no [refused: ...] notice and are judged by probeResolve().
    const QString undoRefused = "[t1 A main1] A [Command_UndoResolve.ext] { }  # probe: undo Foo -> code 11";
    EXPECT_TRUE(firstProbeRefusal({okLine, undoRefused}).isEmpty());
    EXPECT_EQ(firstProbeRefusal({undoRefused, byHand}), byHand);
    const QString undoWithReason =
        "[t1 A main1] A [Command_UndoResolve.ext] { }  # probe: undo Foo  [refused: unexpected] -> code 11";
    EXPECT_EQ(firstProbeRefusal({undoWithReason}), undoWithReason);

    // Intermediate Command_PromptResponse candidate retries (e.g. PICK_TEXT nameFilter rejections) are skipped when a
    // contiguous non-cancel response for the same prompt_id succeeds with code 1.
    const QString pickTry1 = "[t1 A main1] A [Command_PromptResponse.ext] { prompt_id: 7 text: \"Lightning Bolt\" }  # "
                             "prompt kind 5 -> code 11";
    const QString pickTry2 =
        "[t1 A main1] A [Command_PromptResponse.ext] { prompt_id: 7 text: \"UnknownCard\" }  # prompt kind 5 -> code 3";
    const QString pickTry3 = "[t1 A main1] A [Command_PromptResponse.ext] { prompt_id: 7 text: \"Grizzly Bears\" }  # "
                             "prompt kind 5 -> code 1";
    const QString pickCancel =
        "[t1 A main1] A [Command_PromptResponse.ext] { prompt_id: 7 cancel: true }  # prompt kind 5 -> code 1";
    const QString otherPromptOk =
        "[t1 A main1] A [Command_PromptResponse.ext] { prompt_id: 8 text: \"Forest\" }  # prompt kind 5 -> code 1";
    const QString pickWithReason =
        "[t1 A main1] A [Command_PromptResponse.ext] { prompt_id: 7 option: 0 }  # prompt kind 1  "
        "[refused: resolve it by hand] -> code 11";
    const QString pickReasonNextOk =
        "[t1 A main1] A [Command_PromptResponse.ext] { prompt_id: 7 option: 1 }  # prompt kind 1 -> code 1";
    EXPECT_TRUE(firstProbeRefusal({pickTry1, pickTry3}).isEmpty());
    EXPECT_TRUE(firstProbeRefusal({pickTry1, pickTry2, pickTry3}).isEmpty());
    EXPECT_EQ(firstProbeRefusal({pickTry1, pickTry3, byHand}), byHand);
    EXPECT_EQ(firstProbeRefusal({pickTry1}), pickTry1);
    EXPECT_EQ(firstProbeRefusal({pickTry1, okLine, pickTry3}), pickTry1);
    EXPECT_EQ(firstProbeRefusal({pickTry1, otherPromptOk}), pickTry1);
    EXPECT_EQ(firstProbeRefusal({pickTry1, pickTry2, pickCancel}), pickTry1);
    EXPECT_EQ(firstProbeRefusal({pickWithReason, pickReasonNextOk}), pickWithReason);

    // Truncated at 400 characters.
    const QString longRefusal =
        "[t1 A main1] A [Command_ResolveCard.ext] { card_id: 42 }  # resolve Foo  [refused: " + QString(500, 'x') +
        "] -> code 11";
    EXPECT_EQ(firstProbeRefusal({longRefusal}).size(), 400);
}

/// A scenario that fails for another reason than the finding is not written.
TEST(ShrinkerTest, FailureMustBeTheFinding)
{
    EXPECT_FALSE(failureFitsFinding("(move): no card Foo in stack", "support_mismatch", "Foo refused"));
    EXPECT_FALSE(failureFitsFinding("(resolve_offer): no offered trigger from Foo", "support_mismatch",
                                    "attack trigger not offered"));
    EXPECT_FALSE(failureFitsFinding("(undo): command refused: code there is no resolved spell to undo", "undo_mismatch",
                                    "5 undo probe: state"));
    EXPECT_TRUE(failureFitsFinding("(undo): state differs from snapshot before- --- then", "undo_mismatch",
                                   "5 undo probe: state"));
    EXPECT_FALSE(failureFitsFinding("(undo): command refused: code x", "undo_mismatch", "5 undo probe: state"));
    EXPECT_TRUE(failureFitsFinding("(activate): command refused: code Foo can only boast", "support_mismatch",
                                   "Foo refused: Foo can only boast if it"));
    EXPECT_FALSE(failureFitsFinding("(activate): command refused: code other reason", "support_mismatch",
                                    "Foo refused: Foo can only boast if it"));
    EXPECT_TRUE(failureFitsFinding("(move): anything", "", ""));
    // a payment refusal's reason comes from the response issues; the key is trimmed
    EXPECT_TRUE(failureFitsFinding("(pay_cost): command refused: code 3 the pool has 0 G, not 1", "support_mismatch",
                                   "unpaid: PAY_REFUSED: X code 3 the pool has 0 G, not 1"));
    EXPECT_TRUE(failureFitsFinding("(pay_cost): command refused: code", "support_mismatch",
                                   "unpaid: PAY_REFUSED: X code 3 anything"));
    EXPECT_FALSE(failureFitsFinding("(pay_cost): command refused: code 3 the pool has 0 G, not 1", "support_mismatch",
                                    "unpaid: PAY_REFUSED: X code 3 something else"));
    // a refused tap fits only a MANA_REFUSED finding, and an empty reason fits no other step
    EXPECT_TRUE(failureFitsFinding("(tap_for_mana): command refused: code", "support_mismatch",
                                   "unpaid: MANA_REFUSED: code , A tapping # for G (X)"));
    EXPECT_TRUE(failureFitsFinding("(tap_for_mana): command refused: code 3 X is tapped", "support_mismatch",
                                   "unpaid: MANA_REFUSED: code , A tapping # for G (X)"));
    EXPECT_FALSE(failureFitsFinding("(move): command refused: code", "support_mismatch",
                                    "unpaid: MANA_REFUSED: code , A tapping # for G (X)"));
    EXPECT_FALSE(failureFitsFinding("(move): command refused: code", "support_mismatch", "X refused: something"));
    EXPECT_FALSE(failureFitsFinding("(tap_for_mana): command refused: code", "support_mismatch",
                                    "unpaid: PAY_REFUSED: X code 3 anything"));
    EXPECT_TRUE(stepMakesState("resolve"));
    EXPECT_TRUE(stepMakesState("activate"));
    EXPECT_FALSE(stepMakesState("set_phase"));
}

/// Invariant 3 lets a card keep the counters its own rules put on it in exile: the types the scripts name, read from
/// the script.
TEST(ShrinkerTest, ScriptCounterTypesAreReadFromTheScript)
{
    const QString script = "SVar:DBChange:DB$ ChangeZone | Destination$ Exile | WithCountersType$ HIT\n"
                           "SVar:TrigRemove:DB$ RemoveCounter | CounterType$ PAGE | ChoiceZone$ Exile\n"
                           "A:AB$ Draw | Cost$ SubCounter<3/LOYALTY> | Amount$ 1\n"
                           "K:etbCounter:P1P1:1\n"
                           "T:Mode$ ChangesZone | Execute$ TrigPut | CounterType$ P1P1 | Defined$ Self\n";
    EXPECT_EQ(gameinv::scriptCounterTypes(script), (QStringList{"HIT", "PAGE"}));
}

/// An earlier step fails, so dropping a later one leaves the failure as it was; a step that checks something must stay.
TEST(ShrinkerTest, KeepsStepsThatCheckSomething)
{
    if (!QFileInfo::exists(g_scenarioRunner)) {
        GTEST_SKIP() << "scenario_runner is not built";
    }
    const QString cards = g_cards;
    g_cards = QString(COCKATRICE_SOURCE_DIR) + "/tests/sim/fixtures/cardsfolder";
    const QJsonObject setup{{"active", "A"}, {"phase", "main1"}, {"A", QJsonObject{}}, {"B", QJsonObject{}}};
    const QJsonObject failing{
        {"do", "set_phase"}, {"phase", "main1"}, {"expect", QJsonObject{{"life", QJsonObject{{"A", 1}}}}}};
    const QJsonObject noise{{"do", "set_phase"}, {"phase", "main1"}};
    const QJsonObject check{{"do", "set_phase"}, {"phase", "main1"}, {"expect", QJsonObject{{"invariants", true}}}};
    const QJsonObject parity{{"do", "assert_reconnect_parity"}};
    QJsonObject o{{"name", "shrink-keeps-checks"},
                  {"cards", QJsonArray{}},
                  {"setup", setup},
                  {"steps", QJsonArray{failing, noise, check, parity}}};
    int attempts = 0;
    EXPECT_TRUE(shrinkScenario(o, "none", 50, &attempts));
    EXPECT_EQ(o["steps"].toArray(), (QJsonArray{failing, check, parity}));
    g_cards = cards;
}

/// The card probe as main() runs it for --probe-card (policy first), without the ledger or scenario output.
Result probeCardForTest(const QString &card)
{
    Options o;
    o.cards = g_cards;
    o.probeCard = g_probeName = card;
    o.policy = "normal";
    o.probeUndo = true;
    o.probeRate = 100;
    o.invariants = "every";
    o.transcripts = g_transcripts;
    Sim probe(o);
    return probe.run();
}

class TriggerProbeTest : public ::testing::Test
{
protected:
    void SetUp() override
    {
        if (g_cards.isEmpty()) {
            if (qEnvironmentVariable("VERIFY_STRICT") == "1") {
                FAIL() << "no cards folder (FORGE_CARDSFOLDER or --cards); a skip is not a pass under VERIFY_STRICT=1";
            }
            GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
        }
    }
};

TEST_F(TriggerProbeTest, SoulWardenCreatureEntersFires)
{
    const Result r = probeCardForTest("Soul Warden");
    EXPECT_TRUE(r.triggersFired.contains("ChangesZone"))
        << r.outcome.toStdString() << ": " << r.outcomeDetail.toStdString();
    EXPECT_TRUE(r.triggersSilent.isEmpty()) << r.triggersSilent.join("; ").toStdString();
}

TEST_F(TriggerProbeTest, GuttersnipeSpellCastFires)
{
    const Result r = probeCardForTest("Guttersnipe");
    EXPECT_TRUE(r.triggersFired.contains("SpellCast"))
        << r.outcome.toStdString() << ": " << r.outcomeDetail.toStdString()
        << r.triggersUnexercised.join("; ").toStdString();
    EXPECT_TRUE(r.triggersSilent.isEmpty()) << r.triggersSilent.join("; ").toStdString();
}

TEST_F(TriggerProbeTest, PhyrexianArenaUpkeepFires)
{
    const Result r = probeCardForTest("Phyrexian Arena");
    EXPECT_TRUE(r.triggersFired.contains("Phase")) << r.outcome.toStdString() << ": " << r.outcomeDetail.toStdString()
                                                   << r.triggersUnexercised.join("; ").toStdString();
    EXPECT_TRUE(r.triggersSilent.isEmpty()) << r.triggersSilent.join("; ").toStdString();
}

/// Kambal's tokens never join a ChangesZoneAll batch (#4303, fix in #4328): trigger_silent today. The harness cannot
/// flip an expected finding, so either outcome passes and the verdict is printed.
TEST_F(TriggerProbeTest, KambalTokenTriggersAreKnownSilent)
{
    const Result r = probeCardForTest("Kambal, Profiteering Mayor");
    if (!r.triggersSilent.isEmpty()) {
        std::cout << "[  PROBE   ] Kambal: trigger_silent (expected until #4328): "
                  << r.triggersSilent.join("; ").toStdString() << std::endl;
        EXPECT_EQ(r.outcome, "trigger_silent");
    } else {
        std::cout << "[  PROBE   ] Kambal: triggers now fire (#4328 landed): make this check strict; fired "
                  << r.triggersFired.join(",").toStdString() << "; unexercised "
                  << r.triggersUnexercised.join("; ").toStdString() << std::endl;
    }
}

INSTANTIATE_TEST_SUITE_P(Seeds, PodTest, ::testing::Values(quint64(1), quint64(2), quint64(3)));

} // namespace

int main(int argc, char **argv)
{
    g_cards = qEnvironmentVariable("FORGE_CARDSFOLDER");
    g_scenarioRunner = QFileInfo(QString::fromLocal8Bit(argv[0])).absolutePath() + "/../scenarios/scenario_runner.exe";
    Options cli;
    bool single = false;
    std::vector<char *> rest;
    for (int i = 0; i < argc; ++i) {
        const QString arg = QString::fromLocal8Bit(argv[i]);
        auto next = [&]() { return i + 1 < argc ? QString::fromLocal8Bit(argv[++i]) : QString(); };
        if (arg == "--decks") {
            single = true;
            for (int k = 0; k < 4 && i + 1 < argc; ++k) {
                cli.decks << next();
            }
        } else if (arg == "--cards") {
            cli.cards = next();
            g_cards = cli.cards;
        } else if (arg == "--seed") {
            cli.seed = next().toULongLong();
        } else if (arg == "--turns") {
            cli.turns = next().toInt();
        } else if (arg == "--policy" || arg.startsWith("--policy=")) {
            cli.policy = arg.startsWith("--policy=") ? arg.mid(9) : next();
            g_policy = cli.policy;
        } else if (arg == "--probe-undo") {
            cli.probeUndo = g_probeUndo = true;
        } else if (arg == "--probe-rate") {
            cli.probeRate = g_probeRate = next().toInt();
        } else if (arg == "--invariants" || arg.startsWith("--invariants=")) {
            cli.invariants = arg.startsWith("--invariants=") ? arg.mid(13) : next();
            g_invariants = cli.invariants;
        } else if (arg == "--probe-card") {
            cli.probeCard = g_probeName = next();
            single = true;
        } else if (arg == "--probe-file") {
            g_probeFile = next();
        } else if (arg == "--probe-lore") {
            cli.probeLore = next().toInt();
        } else if (arg == "--ledger") {
            g_ledger = next();
        } else if (arg == "--emit-scenario") {
            g_emitDir = next();
        } else if (arg == "--no-attack") {
            cli.noAttack = true;
        } else if (arg == "--no-shrink") {
            g_noShrink = true;
        } else if (arg == "--scenario-runner") {
            g_scenarioRunner = next();
        } else if (arg == "--shapes") {
            g_shapes = next();
        } else if (arg == "--telemetry") {
            g_telemetry = next();
        } else if (arg == "--transcripts") {
            g_transcripts = next();
        } else {
            rest.push_back(argv[i]);
        }
    }
    if (single) {
        QString probePolicy = cli.policy;
        if (!cli.probeCard.isEmpty()) {
            // --policy first|alt: first legal answer, or the alternative one (the adversarial answers and targets)
            if (probePolicy == "normal") {
                probePolicy = "first";
            }
            if (probePolicy != "first" && probePolicy != "alt") {
                std::cerr << "--policy is first or alt with --probe-card" << std::endl;
                return 2;
            }
            cli.policy = probePolicy == "alt" ? "adversarial" : "normal";
            cli.probeUndo = true;
            cli.probeRate = 100;
            cli.invariants = "every";
            if (cli.cards.isEmpty()) {
                cli.cards = g_cards;
            }
        }
        if (cli.policy != "normal" && cli.policy != "adversarial") {
            std::cerr << "--policy is normal or adversarial" << std::endl;
            return 2;
        }
        if (cli.invariants != "every" && cli.invariants != "turn" && cli.invariants != "end") {
            std::cerr << "--invariants is every, turn or end" << std::endl;
            return 2;
        }
        cli.transcripts = g_transcripts;
        if (cli.cards.isEmpty()) {
            cli.cards = g_sourceDir + "/fixtures/cardsfolder";
        }
        if (!cli.probeCard.isEmpty()) {
            if (QString err; !resolveCardName(cli.probeCard, &err)) {
                std::cerr << "error: " << err.toStdString() << std::endl;
                return 2;
            }
            g_probeName = cli.probeCard;
            Sim probe(cli);
            const Result r = probe.run();
            QJsonObject extra;
            if (r.outcome != "ok" && r.outcome != "refused" && r.outcome != "manual" && r.outcome != "probe_limit" &&
                (!g_ledger.isEmpty() || !g_emitDir.isEmpty())) {
                const Issue is = issueOf(cli, r);
                QString scenario, why;
                if (!g_emitDir.isEmpty()) {
                    scenario = emitScenario(cli, r, probePolicy, is, g_emitDir, &why);
                    if (scenario.isEmpty()) {
                        std::cerr << "no scenario for " << is.id.toStdString() << ": " << why.toStdString()
                                  << std::endl;
                    }
                }
                if (!g_ledger.isEmpty()) {
                    updateLedger(cli, is, probePolicy, scenario);
                }
                extra["signature"] = is.id;
                extra["scenario"] = scenario;
            }
            emitProbe(cli, r, probePolicy, extra);
            return 0;
        }
        Sim sim(cli);
        const Result r = sim.run();
        emitTelemetry(cli, r, "single");
        if (!r.error.isEmpty()) {
            std::cerr << "FAILED: " << r.error.toStdString() << "\nbundle: " << r.bundleDir.toStdString() << std::endl;
            return 1;
        }
        std::cout << "ok: turns " << r.turnsPlayed << ", spells " << r.spellsCast << ", taps " << r.manaTaps
                  << ", attacks " << r.attacks << ", wall " << r.wallMs << " ms" << std::endl;
        return 0;
    }
    int restCount = int(rest.size());
    ::testing::InitGoogleTest(&restCount, rest.data());
    return RUN_ALL_TESTS();
}
