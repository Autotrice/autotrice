/** @file static_trigger_support_test.cpp
 *  @brief W22-5 slice 1: which `Static$ True` ChangesZone lines the support check treats as doing nothing (forget a
 *         card that left exile, or Cleanup), and that every other chain still reports its own blockers.
 *  @ingroup Tests
 */

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/effects/effect_static.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/trigger_mode.h>

using namespace rules;

namespace
{

/// Support reasons of the one trigger on a face with the given SVars, each written `Name:DB$ Api | ...`.
QStringList reasonsFor(const QString &line, const QStringList &svars)
{
    CardFace face;
    face.triggers.append(ScriptAbility::parse(line));
    for (const QString &svar : svars) {
        const qsizetype colon = svar.indexOf(QLatin1Char(':'));
        face.svars.insert(svar.left(colon), svar.mid(colon + 1));
    }
    const FaceSupport support = checkSupport(face);
    return support.abilities.isEmpty() ? QStringList{"none"} : support.abilities[0].reasons;
}

const QString kForgetLine = "Mode$ ChangesZone | Origin$ Exile | Destination$ Any | Static$ True | "
                            "ValidCard$ Card.IsRemembered+ExiledWithSource | Execute$ DBForget";
const QString kForget = "DBForget:DB$ Bookkeeping | ForgetObjects$ TriggeredCard";

} // namespace

TEST(StaticTriggerSupport, ForgetOnLeavingExileIsNoop)
{
    EXPECT_EQ(reasonsFor(kForgetLine, {kForget}), QStringList{});
    // Origin is mandatory on the line; Destination may be left out.
    EXPECT_EQ(reasonsFor("Mode$ ChangesZone | Origin$ Exile | Static$ True | ValidCard$ Card.IsRemembered+"
                         "ExiledWithSource | Execute$ DBForget",
                         {kForget}),
              QStringList{});
}

TEST(StaticTriggerSupport, ForgetImprintedLkiIsNoop)
{
    const QString line = "Mode$ ChangesZone | Origin$ Exile | Destination$ Any | Static$ True | "
                         "ValidCard$ Card.IsImprinted+ExiledWithSourceLKI | Execute$ DBForget";
    EXPECT_EQ(reasonsFor(line, {"DBForget:DB$ Bookkeeping | ForgetImprinted$ TriggeredCard"}), QStringList{});
    EXPECT_EQ(reasonsFor(line, {"DBForget:DB$ Bookkeeping | ForgetObjects$ TriggeredCard"}), QStringList{});
}

TEST(StaticTriggerSupport, CleanupOnlyStillAccepted)
{
    const QString line = "Mode$ ChangesZone | Origin$ Battlefield | ValidCard$ Card.Self | Destination$ Any | "
                         "Execute$ DBCleanup | Static$ True";
    EXPECT_EQ(reasonsFor(line, {"DBCleanup:DB$ Cleanup | ClearRemembered$ True"}), QStringList{});
}

TEST(StaticTriggerSupport, RememberingBookkeepingIsRead)
{
    // A memory line the resolve runs: RememberObjects$ of the trigger's own card is kept on the source.
    EXPECT_TRUE(reasonsFor(kForgetLine, {"DBForget:DB$ Bookkeeping | RememberObjects$ TriggeredCard"}).isEmpty());
    EXPECT_FALSE(reasonsFor(kForgetLine, {"DBForget:DB$ Bookkeeping | NoteNumber$ X"}).isEmpty());
    EXPECT_FALSE(reasonsFor(kForgetLine, {"DBForget:DB$ Bookkeeping | ForgetObjects$ You"}).isEmpty());
    // A forget of the same card needs no run: the moved card is already dropped, whatever it was held as.
    EXPECT_TRUE(
        reasonsFor(kForgetLine, {"DBForget:DB$ Bookkeeping | Defined$ TriggeredCard | ForgetImprinted$ TriggeredCard"})
            .isEmpty());
    EXPECT_FALSE(reasonsFor(kForgetLine, {"DBForget:DB$ Bookkeeping"}).isEmpty());
}

TEST(StaticTriggerSupport, MixedChainStaysManual)
{
    EXPECT_TRUE(reasonsFor(kForgetLine, {"DBForget:DB$ Bookkeeping | ForgetObjects$ TriggeredCard | SubAbility$ Draw",
                                         "Draw:DB$ Draw | NumCards$ 1"})
                    .contains("trigger-param:ChangesZone.Static"));
    EXPECT_TRUE(reasonsFor(kForgetLine, {"DBForget:DB$ Bookkeeping | ForgetObjects$ TriggeredCard | SubAbility$ Gone",
                                         "Gone:DB$ ChangeZone | Origin$ Command | Destination$ Exile"})
                    .contains("trigger-param:ChangesZone.Static"));
}

TEST(StaticTriggerSupport, NearMissLinesStayUnsupported)
{
    const QStringList forget = {kForget};
    const auto stays = [&](const QString &line) {
        return reasonsFor(line, forget).contains("trigger-param:ChangesZone.Static");
    };
    // Not Static$ True, a selector naming no held card, or an extra parameter the line can't judge.
    EXPECT_FALSE(reasonsFor("Mode$ ChangesZone | Origin$ Exile | Destination$ Any | "
                            "ValidCard$ Card.IsRemembered+ExiledWithSource | Execute$ DBForget | Static$ False",
                            forget)
                     .isEmpty());
    EXPECT_TRUE(stays("Mode$ ChangesZone | Origin$ Exile | Destination$ Any | Static$ True | "
                      "ValidCard$ Card.ExiledWithSource | Execute$ DBForget"));
    EXPECT_TRUE(stays("Mode$ ChangesZone | Origin$ Exile | Destination$ Any | Static$ True | "
                      "ValidCard$ Card.IsRemembered+ExiledWithSource | OptionalDecider$ You | Execute$ DBForget"));
}

TEST(StaticTriggerSupport, ForgetOfAMovedCardIsNoopInAnyZone)
{
    // The card that moved is a new object, so a chain that only forgets it changes nothing: the origin, the
    // destination and the other properties of the selector do not matter.
    const QStringList forget = {kForget};
    for (const char *line : {"Mode$ ChangesZone | Origin$ Any | Destination$ Any | Static$ True | "
                             "ValidCard$ Card.IsRemembered+ExiledWithSource | Execute$ DBForget",
                             "Mode$ ChangesZone | Origin$ Exile | Destination$ Hand | Static$ True | "
                             "ValidCard$ Card.IsRemembered | Execute$ DBForget",
                             "Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | Static$ True | "
                             "ValidCard$ Card.IsRemembered+YouCtrl | Execute$ DBForget"}) {
        EXPECT_EQ(reasonsFor(QString::fromLatin1(line), forget), QStringList{}) << line;
    }
}

TEST(StaticTriggerSupport, OtherChainReportsItsOwnBlockers)
{
    // A static ChangesZone line that is not a no-op keeps its static reason and now also shows the chain's blockers.
    const QString line = "Mode$ ChangesZone | Origin$ Battlefield | Destination$ Any | Static$ True | "
                         "ValidCard$ Card.Self | Execute$ Trig";
    const QStringList reasons = reasonsFor(line, {"Trig:DB$ Bogus | Foo$ Bar"});
    EXPECT_TRUE(reasons.contains("trigger-param:ChangesZone.Static"));
    EXPECT_GT(reasons.size(), 1);
}

namespace
{
// M1-1: made-up Effect links whose static triggers exile the Effect itself.
const QMap<QString, QString> kEndSvars{
    {"STPlay", "Mode$ Continuous | Affected$ Card.IsRemembered | MayPlay$ True | AffectedZone$ Exile"},
    {"STPump", "Mode$ Continuous | Affected$ Creature.YouCtrl | AddPower$ 1"},
    {"Play1", "Mode$ SpellCast | ValidCard$ Card.IsRemembered | ValidActivatingPlayer$ You | TriggerZones$ Command | "
              "Execute$ ExileSelf | Static$ True"},
    {"Play2", "Mode$ LandPlayed | ValidCard$ Land.IsRemembered | TriggerZones$ Command | Execute$ ExileSelf | "
              "Static$ True"},
    {"ExileSelf", "DB$ ChangeZone | Origin$ Command | Destination$ Exile"},
    {"ExileSelfDefined", "DB$ ChangeZone | Defined$ Self | Origin$ Command | Destination$ Exile"},
    {"ExileMore", "DB$ ChangeZone | Origin$ Command | Destination$ Exile | SubAbility$ ExileSelf"},
    // #2161 reads an origin-less `Origin$ Command` move as the caster's commander pick, so the near miss names the
    // Effect itself.
    {"ExileHand", "DB$ ChangeZone | Defined$ Self | Origin$ Command | Destination$ Hand"},
    {"AnyCast", "Mode$ SpellCast | ValidActivatingPlayer$ You | TriggerZones$ Command | Execute$ ExileSelfDefined | "
                "Static$ True"},
    {"CastMore", "Mode$ SpellCast | TriggerZones$ Command | Execute$ ExileMore | Static$ True"},
    {"CastHand", "Mode$ SpellCast | TriggerZones$ Command | Execute$ ExileHand | Static$ True"},
    // P3b: an Effect-hosted static line whose body can run without asking, and one that asks.
    {"HostedRun", "Mode$ SpellCast | ValidCard$ Card | Static$ True | Execute$ DBRun"},
    {"HostedAsk", "Mode$ SpellCast | ValidCard$ Card | Static$ True | Execute$ DBAsk"},
    {"HostedExile", "Mode$ SpellCast | ValidCard$ Card | Static$ True | Execute$ DBExileAfterDraw"},
    {"DBExileAfterDraw", "DB$ Draw | Defined$ You | NumCards$ 1 | SubAbility$ ExileSelf"},
    {"HostedRemember", "Mode$ ChangesZone | Origin$ Battlefield | Destination$ Any | ValidCard$ Card.IsRemembered | "
                       "Static$ True | Execute$ DBReturn"},
    {"DBRun", "DB$ Draw | Defined$ You | NumCards$ 1"},
    {"DBAsk", "DB$ Draw | Defined$ You | NumCards$ 1 | Optional$ True"},
    {"DBReturn", "DB$ ChangeZone | Origin$ Exile | Destination$ Hand | Defined$ Remembered"},
};

EffectStaticSpec parseEnds(const QString &link)
{
    return EffectStaticSpec::parse(ScriptAbility::parse(link), kEndSvars);
}
} // namespace

TEST(StaticTriggerSupport, PlayThenExileSelfIsAPlayLimitOfOne)
{
    const EffectStaticSpec spec = parseEnds("DB$ Effect | StaticAbilities$ STPlay | Triggers$ Play1,Play2 | "
                                            "RememberObjects$ Remembered | ForgetOnMoved$ Exile");
    EXPECT_EQ(spec.reasons, QStringList{});
    EXPECT_TRUE(spec.playLimitOne);
    EXPECT_TRUE(spec.triggers.isEmpty());
    EXPECT_TRUE(spec.supported());
}

TEST(StaticTriggerSupport, ExileSelfOnTheNextCastEndsTheEffect)
{
    const EffectStaticSpec spec =
        parseEnds("DB$ Effect | StaticAbilities$ STPump | Triggers$ AnyCast | RememberObjects$ Remembered");
    EXPECT_EQ(spec.reasons, QStringList{});
    EXPECT_FALSE(spec.playLimitOne);
    EXPECT_EQ(spec.triggers, QStringList{"AnyCast"});
    EXPECT_TRUE(rules::effectTriggerEndsEffect(kEndSvars, "AnyCast"));
}

TEST(StaticTriggerSupport, EndingTriggerNextToStoredGrantsStaysRefused)
{
    // A permission already handed out would outlive the Effect, so only the play-limit reading is allowed there.
    const EffectStaticSpec spec =
        parseEnds("DB$ Effect | StaticAbilities$ STPlay | Triggers$ AnyCast | RememberObjects$ Remembered");
    EXPECT_TRUE(spec.reasons.contains("trigger:endsEffect.mayPlay"));
}

TEST(StaticTriggerSupport, NearMissEndsStayRefused)
{
    EXPECT_FALSE(rules::effectTriggerEndsEffect(kEndSvars, "CastMore"));
    EXPECT_FALSE(rules::effectTriggerEndsEffect(kEndSvars, "CastHand"));
    EXPECT_FALSE(parseEnds("DB$ Effect | StaticAbilities$ STPlay | Triggers$ CastMore | RememberObjects$ Remembered")
                     .reasons.isEmpty());
    EXPECT_FALSE(parseEnds("DB$ Effect | StaticAbilities$ STPlay | Triggers$ CastHand | RememberObjects$ Remembered")
                     .reasons.isEmpty());
    // No permission to limit: the remembered-card trigger is not read as a limit, it is an ordinary ending trigger.
    const EffectStaticSpec noPermission = parseEnds("DB$ Effect | Triggers$ Play1 | RememberObjects$ Remembered");
    EXPECT_FALSE(noPermission.playLimitOne);
    EXPECT_EQ(noPermission.triggers, QStringList{"Play1"});
}

// ---- P3b: Effect-hosted static triggers the runner resolves ------------------------------------------------

TEST(StaticTriggerSupport, EffectHostedStaticLineThatAsksNothingIsSupported)
{
    const EffectStaticSpec spec = parseEnds("DB$ Effect | Triggers$ HostedRun");
    EXPECT_EQ(spec.reasons, QStringList{});
    EXPECT_EQ(spec.triggers, QStringList{"HostedRun"});
}

TEST(StaticTriggerSupport, EffectHostedStaticLineThatAsksStaysRefused)
{
    const EffectStaticSpec spec = parseEnds("DB$ Effect | Triggers$ HostedAsk");
    EXPECT_TRUE(spec.reasons.contains("trigger-param:SpellCast.Static"));
}

TEST(StaticTriggerSupport, EffectHostedStaticLineReadsTheEffectsRememberedCards)
{
    // The trigger names the remembered set and its chain reads it: the Effect keeps the set, so both are read.
    const EffectStaticSpec spec = parseEnds("DB$ Effect | Triggers$ HostedRemember | RememberObjects$ Remembered");
    EXPECT_EQ(spec.reasons, QStringList{});
    EXPECT_EQ(spec.triggers, QStringList{"HostedRemember"});
}

TEST(StaticTriggerSupport, EffectHostedStaticThatExilesTheEffectIsSupported)
{
    // The Effect exiling itself is the server retiring it, not a card move it can't plan.
    const EffectStaticSpec spec = parseEnds("DB$ Effect | Triggers$ HostedExile");
    EXPECT_EQ(spec.reasons, QStringList{});
    EXPECT_EQ(spec.triggers, QStringList{"HostedExile"});
}

// ---- M1-2: static lines the runner resolves at the end of the command --------------------------------------------

namespace
{
const QString kPhaseLine = "Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | Static$ True | Execute$ DBRun";
const QString kStaticReason = "trigger-param:%1.Static";
} // namespace

TEST(StaticTriggerSupport, PhaseChainThatAsksNothingIsSupported)
{
    EXPECT_EQ(reasonsFor(kPhaseLine, {"DBRun:DB$ Draw | Defined$ You | NumCards$ 1"}), QStringList{});
    EXPECT_EQ(reasonsFor(kPhaseLine, {"DBRun:DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ 1"}),
              QStringList{});
}

TEST(StaticTriggerSupport, SpellCastAndLandPlayedChainsAreSupported)
{
    const QString cast =
        "Mode$ SpellCast | ValidCard$ Card | ValidActivatingPlayer$ You | Static$ True | Execute$ DBRun";
    const QString land = "Mode$ LandPlayed | ValidCard$ Land.YouCtrl | Static$ True | Execute$ DBRun";
    const QStringList svars = {"DBRun:DB$ Pump | Defined$ Self | NumAtt$ +1"};
    EXPECT_EQ(reasonsFor(cast, svars), QStringList{});
    EXPECT_EQ(reasonsFor(land, svars), QStringList{});
}

TEST(StaticTriggerSupport, ZoneAndDamageAndCounterChainsAreSupported)
{
    const QStringList svars = {"DBRun:DB$ Draw | Defined$ You | NumCards$ 1"};
    EXPECT_EQ(reasonsFor("Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Card.Self | "
                         "Static$ True | Execute$ DBRun",
                         svars),
              QStringList{});
    EXPECT_EQ(reasonsFor("Mode$ DamageDone | ValidSource$ Card.Self | ValidTarget$ Player | Static$ True | "
                         "Execute$ DBRun",
                         svars),
              QStringList{});
    EXPECT_EQ(reasonsFor("Mode$ CounterAddedOnce | ValidCard$ Card.Self | CounterType$ P1P1 | Static$ True | "
                         "Execute$ DBRun",
                         svars),
              QStringList{});
}

TEST(StaticTriggerSupport, OptionalStaticStaysManual)
{
    const QStringList reasons =
        reasonsFor(kPhaseLine, {"DBRun:DB$ Draw | Defined$ You | NumCards$ 1 | Optional$ True"});
    EXPECT_TRUE(reasons.contains(kStaticReason.arg("Phase")));
    EXPECT_TRUE(reasonsFor(kPhaseLine, {"DBRun:DB$ Draw | Defined$ You | NumCards$ 1 | OptionalDecider$ You"})
                    .contains(kStaticReason.arg("Phase")));
}

TEST(StaticTriggerSupport, TargetedOrChosenStaticStaysManual)
{
    EXPECT_TRUE(reasonsFor(kPhaseLine, {"DBRun:DB$ Pump | ValidTgts$ Creature | NumAtt$ +1"})
                    .contains(kStaticReason.arg("Phase")));
    EXPECT_TRUE(reasonsFor(kPhaseLine, {"DBRun:DB$ Draw | Defined$ You | NumCards$ 1 | UnlessCost$ 2 | "
                                        "UnlessPayer$ You"})
                    .contains(kStaticReason.arg("Phase")));
}

TEST(StaticTriggerSupport, OtherModesKeepTheirReason)
{
    // A mode the runner does not cover keeps the static reason; a Phase line runs in every step since M1-3, and a
    // Drawn line is noted while the drawing command runs so its chain decides (T5B-TRIG-STATIC-CHAIN).
    EXPECT_TRUE(reasonsFor("Mode$ BecomesTarget | ValidSource$ Card.Self | Static$ True | Execute$ DBRun",
                           {"DBRun:DB$ Draw | Defined$ You | NumCards$ 1"})
                    .contains(kStaticReason.arg("BecomesTarget")));
    EXPECT_TRUE(reasonsFor("Mode$ Attacks | ValidCard$ Card.Self | Static$ True | Execute$ DBRun",
                           {"DBRun:DB$ Draw | Defined$ You | NumCards$ 1"})
                    .isEmpty());
    EXPECT_TRUE(reasonsFor("Mode$ Drawn | ValidCard$ Card.YouCtrl | Static$ True | Execute$ DBRun",
                           {"DBRun:DB$ Draw | Defined$ You | NumCards$ 1"})
                    .isEmpty());
    EXPECT_TRUE(reasonsFor("Mode$ Phase | Phase$ Untap | ValidPlayer$ You | Static$ True | Execute$ DBRun",
                           {"DBRun:DB$ Draw | Defined$ You | NumCards$ 1"})
                    .isEmpty());
}

TEST(StaticTriggerSupport, RunnableLineIsRecognizedOnlyForRunnableChains)
{
    CardFace face;
    face.triggers.append(ScriptAbility::parse(kPhaseLine));
    face.svars.insert("DBRun", "DB$ Draw | Defined$ You | NumCards$ 1");
    EXPECT_TRUE(staticTriggerRuns(face, face.triggers[0]));
    face.svars.insert("DBRun", "DB$ Cleanup | ClearRemembered$ True");
    EXPECT_FALSE(staticTriggerRuns(face, face.triggers[0])); // bookkeeping only: nothing to run
    face.svars.insert("DBRun", "DB$ Draw | Defined$ You | NumCards$ 1 | Optional$ True");
    EXPECT_FALSE(staticTriggerRuns(face, face.triggers[0]));
}

TEST(StaticTriggerSupport, EffectBorneStaticLineIsStillRefused)
{
    CardFace face;
    face.svars.insert("DBRun", "DB$ Draw | Defined$ You | NumCards$ 1");
    const ScriptAbility line = ScriptAbility::parse(kPhaseLine);
    EXPECT_FALSE(checkTriggerLine(face, line, false).isEmpty());
}

// ---- P3b rest: ExcludedDestinations$ and TriggerController$ TriggeredCardController on ChangesZone ---------------

namespace
{
/// Whether the ChangesZone event @p event, arriving in @p destination, sets @p line off.
bool eventMatches(const QString &line, TriggerSpec::Event event, const QString &destination)
{
    const TriggerSpec spec = TriggerSpec::parse(ScriptAbility::parse(line));
    const TriggerEventRule *rule = TriggerModeRegistry::instance().ruleFor(event);
    TriggerContext context;
    context.facts.typesKnown = true;
    context.facts.types = {QStringLiteral("Creature")};
    context.facts.isSource = true;
    context.destinationZone = destination;
    return rule && rule->matches(spec, context);
}
} // namespace

TEST(StaticTriggerSupport, ExcludedDestinationStaticLineIsSupported)
{
    // Kardum: the static line runs when the card leaves for anything but a graveyard.
    const QString line = "Mode$ ChangesZone | Origin$ Battlefield | ExcludedDestinations$ Graveyard | Static$ True | "
                         "Destination$ Any | ValidCard$ Card.Self | Execute$ DBCleanup";
    EXPECT_EQ(reasonsFor(line, {"DBCleanup:DB$ Cleanup | ClearRemembered$ True"}), QStringList{});
}

TEST(StaticTriggerSupport, UnknownExcludedDestinationStaysManual)
{
    const QStringList reasons =
        reasonsFor("Mode$ ChangesZone | Origin$ Battlefield | ExcludedDestinations$ Bogus | Static$ True | "
                   "Destination$ Any | ValidCard$ Card.Self | Execute$ DBCleanup",
                   {"DBCleanup:DB$ Cleanup | ClearRemembered$ True"});
    EXPECT_TRUE(reasons.contains("trigger-zone:ExcludedDestinations.Bogus"));
}

TEST(StaticTriggerSupport, ExcludedDestinationDoesNotMatchTheMove)
{
    const QString line = "Mode$ ChangesZone | Origin$ Battlefield | Destination$ Any | "
                         "ExcludedDestinations$ Graveyard | ValidCard$ Card.Self | Execute$ DBRun";
    EXPECT_TRUE(eventMatches(line, TriggerSpec::Event::Dies, "rfg"));
    EXPECT_FALSE(eventMatches(line, TriggerSpec::Event::Dies, "grave"));
}

TEST(StaticTriggerSupport, ExcludedDestinationsStandInForADestination)
{
    // A line with no Origin$ or Destination$ watches every move but the excluded ones.
    const QString line = "Mode$ ChangesZone | ExcludedDestinations$ Battlefield | ValidCard$ Creature | Static$ True | "
                         "Execute$ DBRun";
    EXPECT_EQ(reasonsFor(line, {"DBRun:DB$ Draw | Defined$ You | NumCards$ 1"}), QStringList{});
    const QString plain =
        "Mode$ ChangesZone | ExcludedDestinations$ Battlefield | ValidCard$ Creature | Execute$ DBRun";
    EXPECT_TRUE(eventMatches(plain, TriggerSpec::Event::ZoneChanged, "grave"));
    EXPECT_FALSE(eventMatches(plain, TriggerSpec::Event::ZoneChanged, "table"));
}

TEST(StaticTriggerSupport, EffectEndingOnAnExcludedDestinationIsSupported)
{
    // The Effect ends when its remembered card leaves the battlefield for anything but a graveyard.
    const QMap<QString, QString> svars = {
        {"Moved", "Mode$ ChangesZone | Origin$ Battlefield | Destination$ Any | ValidCard$ Card.IsRemembered | "
                  "ExcludedDestinations$ Graveyard | TriggerZones$ Command | Static$ True | Execute$ ExileSelf"},
        {"ExileSelf", "DB$ ChangeZone | Origin$ Command | Destination$ Exile | Defined$ Self"},
    };
    const EffectStaticSpec spec = EffectStaticSpec::parse(
        ScriptAbility::parse("DB$ Effect | Triggers$ Moved | RememberObjects$ Remembered"), svars);
    EXPECT_EQ(spec.reasons, QStringList{});
}

TEST(StaticTriggerSupport, PhasesBodyWithTappedIsRead)
{
    // t8-691 v2: Oubliette's "phase it in tapped" body is run.
    const QMap<QString, QString> svars = {
        {"Moved", "Mode$ ChangesZone | Origin$ Battlefield | Destination$ Any | ValidCard$ Card.IsRemembered | "
                  "TriggerZones$ Command | Static$ True | Execute$ PhaseIn"},
        {"PhaseIn", "DB$ Phases | Defined$ Remembered | Tapped$ True | PhaseInOrOut$ True"},
    };
    const EffectStaticSpec spec = EffectStaticSpec::parse(
        ScriptAbility::parse("DB$ Effect | Triggers$ Moved | RememberObjects$ Remembered"), svars);
    EXPECT_EQ(spec.reasons, QStringList{});
}

TEST(StaticTriggerSupport, MovedCardsControllerRunsAStaticLine)
{
    EXPECT_EQ(reasonsFor("Mode$ ChangesZone | Origin$ Battlefield | Destination$ Any | ValidCard$ Creature | "
                         "TriggerController$ TriggeredCardController | Static$ True | Execute$ DBRun",
                         {"DBRun:DB$ Draw | Defined$ You | NumCards$ 1"}),
              QStringList{});
}

TEST(StaticTriggerSupport, MovedCardsControllerOnAnOrdinaryOfferIsRead)
{
    // #2487 puts the offer on the moved card's controller's stack (ChangeZoneTriggerControllerTest).
    EXPECT_EQ(reasonsFor("Mode$ ChangesZone | Origin$ Battlefield | Destination$ Any | ValidCard$ Creature | "
                         "TriggerController$ TriggeredCardController | Execute$ DBRun",
                         {"DBRun:DB$ Draw | Defined$ You | NumCards$ 1"}),
              QStringList{});
}

TEST(StaticTriggerSupport, MovedCardsControllerWithAGateStaysManual)
{
    // The gate is judged as the watcher's controller, so a run that belongs to another player is not offered.
    EXPECT_TRUE(reasonsFor("Mode$ ChangesZone | Origin$ Battlefield | Destination$ Any | ValidCard$ Creature | "
                           "CheckSVar$ X | SVarCompare$ GE1 | "
                           "TriggerController$ TriggeredCardController | Static$ True | Execute$ DBRun",
                           {"DBRun:DB$ Draw | Defined$ You | NumCards$ 1", "X:Count$YourLifeTotal"})
                    .contains("trigger-param:ChangesZone.Static"));
}
