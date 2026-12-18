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

TEST(StaticTriggerSupport, RememberingBookkeepingStaysManual)
{
    EXPECT_FALSE(reasonsFor(kForgetLine, {"DBForget:DB$ Bookkeeping | NoteNumber$ X"}).isEmpty());
    EXPECT_FALSE(reasonsFor(kForgetLine, {"DBForget:DB$ Bookkeeping | RememberObjects$ TriggeredCard"}).isEmpty());
    EXPECT_FALSE(reasonsFor(kForgetLine, {"DBForget:DB$ Bookkeeping | ForgetObjects$ You"}).isEmpty());
    EXPECT_FALSE(reasonsFor(kForgetLine, {"DBForget:DB$ Bookkeeping | Defined$ TriggeredCard | "
                                          "ForgetImprinted$ TriggeredCard"})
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
    // Not Static$ True, or a different origin, destination, selector or extra parameter.
    EXPECT_FALSE(reasonsFor("Mode$ ChangesZone | Origin$ Exile | Destination$ Any | "
                            "ValidCard$ Card.IsRemembered+ExiledWithSource | Execute$ DBForget | Static$ False",
                            forget)
                     .isEmpty());
    EXPECT_TRUE(stays("Mode$ ChangesZone | Origin$ Any | Destination$ Any | Static$ True | "
                      "ValidCard$ Card.IsRemembered+ExiledWithSource | Execute$ DBForget"));
    EXPECT_TRUE(stays("Mode$ ChangesZone | Origin$ Exile | Destination$ Hand | Static$ True | "
                      "ValidCard$ Card.IsRemembered+ExiledWithSource | Execute$ DBForget"));
    EXPECT_TRUE(stays("Mode$ ChangesZone | Origin$ Exile | Destination$ Any | Static$ True | "
                      "ValidCard$ Card.IsRemembered | Execute$ DBForget"));
    EXPECT_TRUE(stays("Mode$ ChangesZone | Origin$ Exile | Destination$ Any | Static$ True | "
                      "ValidCard$ Card.ExiledWithSource | Execute$ DBForget"));
    EXPECT_TRUE(stays("Mode$ ChangesZone | Origin$ Exile | Destination$ Any | Static$ True | "
                      "ValidCard$ Card.IsRemembered+ExiledWithSource+YouCtrl | Execute$ DBForget"));
    EXPECT_TRUE(stays("Mode$ ChangesZone | Origin$ Exile | Destination$ Any | Static$ True | "
                      "ValidCard$ Card.IsRemembered+ExiledWithSource | OptionalDecider$ You | Execute$ DBForget"));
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
    {"ExileHand", "DB$ ChangeZone | Origin$ Command | Destination$ Hand"},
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
    // A mode the runner does not cover keeps the static reason; a Phase line runs in every step since M1-3.
    EXPECT_TRUE(reasonsFor("Mode$ Drawn | ValidCard$ Card.YouCtrl | Static$ True | Execute$ DBRun",
                           {"DBRun:DB$ Draw | Defined$ You | NumCards$ 1"})
                    .contains(kStaticReason.arg("Drawn")));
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
