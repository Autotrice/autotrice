// T5B-TRIG-STATIC-CHAIN: Static$ True trigger lines with a non-Cleanup chain. The runner now decides by the chain,
// not by a hardcoded event list, for the modes the automation notes while a command runs (a drawn card, an
// attachment), a Bookkeeping memory line runs and keeps its result, and a memory line that only forgets the card
// that moved is a no-op whatever zone it left. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/trigger_spec.h>

using namespace rules;

namespace
{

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

const QString kDraw = "Trig:DB$ Draw | Defined$ You | NumCards$ 1";
const QString kEnterLine = "Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | "
                           "Static$ True | Execute$ Trig";

QString staticReason(const QString &mode)
{
    return QStringLiteral("trigger-param:%1.Static").arg(mode);
}

} // namespace

TEST(TrigStaticChain, PhaseSpellCastZoneAndLandLinesRunTheirChain)
{
    const QStringList draw = {kDraw};
    EXPECT_EQ(reasonsFor("Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | TriggerZones$ Battlefield | Static$ True | "
                         "Execute$ Trig",
                         draw),
              QStringList{});
    EXPECT_EQ(reasonsFor("Mode$ SpellCast | ValidCard$ Card | ValidActivatingPlayer$ You | TriggerZones$ Battlefield | "
                         "Static$ True | Execute$ Trig",
                         draw),
              QStringList{});
    EXPECT_EQ(reasonsFor(kEnterLine, draw), QStringList{});
    EXPECT_EQ(reasonsFor("Mode$ LandPlayed | ValidCard$ Land.YouCtrl | TriggerZones$ Battlefield | Static$ True | "
                         "Execute$ Trig",
                         draw),
              QStringList{});
}

TEST(TrigStaticChain, DrawnAndAttachedLinesRunTheirChain)
{
    // These events are noted while a command runs and offered when it ends, so the runner may take them too.
    const QStringList draw = {kDraw};
    EXPECT_EQ(reasonsFor("Mode$ Drawn | ValidCard$ Card.YouCtrl | Static$ True | Execute$ Trig", draw), QStringList{});
    EXPECT_EQ(reasonsFor("Mode$ Attached | ValidSource$ Card.Self | Static$ True | Execute$ Trig", draw),
              QStringList{});
    // A state trigger stays manual: its condition is checked again after the run, so a chain that leaves it true
    // would run once per pass.
    EXPECT_TRUE(reasonsFor("Mode$ Always | IsPresent$ Creature.YouCtrl | Static$ True | Execute$ Trig", draw)
                    .contains(staticReason("Always")));
}

TEST(TrigStaticChain, RunnerEventsAreParsedForEachMode)
{
    for (const char *line :
         {"Mode$ Drawn | ValidCard$ Card.YouCtrl | Static$ True | Execute$ X",
          "Mode$ Attached | ValidSource$ Card.Self | Static$ True | Execute$ X",
          "Mode$ Phase | Phase$ Upkeep | Static$ True | Execute$ X",
          "Mode$ SpellCast | ValidCard$ Card | Static$ True | Execute$ X",
          "Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Card.Self | "
          "Static$ True | Execute$ X",
          "Mode$ LandPlayed | ValidCard$ Land.YouCtrl | Static$ True | Execute$ X"}) {
        EXPECT_TRUE(TriggerSpec::parse(ScriptAbility::parse(QString::fromLatin1(line))).staticRuns) << line;
    }
    // A mode whose offers are never made at the end of a command stays out of the runner, as does a state trigger.
    EXPECT_FALSE(TriggerSpec::parse(ScriptAbility::parse(QStringLiteral(
                                        "Mode$ BecomesTarget | ValidSource$ Card.Self | Static$ True | Execute$ X")))
                     .staticRuns);
    EXPECT_FALSE(TriggerSpec::parse(ScriptAbility::parse(QStringLiteral(
                                        "Mode$ Always | IsPresent$ Creature.YouCtrl | Static$ True | Execute$ X")))
                     .staticRuns);
}

TEST(TrigStaticChain, AChainThatAsksStaysManual)
{
    const auto stays = [](const QString &line, const QStringList &svars, const QString &mode) {
        return reasonsFor(line, svars).contains(staticReason(mode));
    };
    for (const char *line : {"Mode$ Drawn | ValidCard$ Card.YouCtrl | Static$ True | Execute$ Trig",
                             "Mode$ Attached | ValidSource$ Card.Self | Static$ True | Execute$ Trig",
                             "Mode$ Always | IsPresent$ Creature.YouCtrl | Static$ True | Execute$ Trig",
                             "Mode$ Phase | Phase$ Upkeep | Static$ True | Execute$ Trig",
                             "Mode$ SpellCast | ValidCard$ Card | Static$ True | Execute$ Trig"}) {
        const QString text = QString::fromLatin1(line);
        const QString mode = TriggerSpec::parse(ScriptAbility::parse(text)).mode;
        EXPECT_TRUE(stays(text, {"Trig:DB$ Draw | Defined$ You | NumCards$ 1 | Optional$ True"}, mode)) << line;
        EXPECT_TRUE(stays(text, {"Trig:DB$ Pump | ValidTgts$ Creature | NumAtt$ +1"}, mode)) << line;
        EXPECT_TRUE(stays(text, {"Trig:DB$ NoSuchEffect"}, mode)) << line;
    }
}

TEST(TrigStaticChain, CleanupOnlyChainIsBookkeeping)
{
    // Nothing to run: the line is supported and never offered.
    EXPECT_EQ(reasonsFor(kEnterLine, {"Trig:DB$ Cleanup | ClearRemembered$ True"}), QStringList{});
}

TEST(TrigStaticChain, ForgetOnlyMemoryLineIsNoopWhateverZoneTheCardLeft)
{
    const QString forget = "Trig:DB$ Bookkeeping | ForgetObjects$ TriggeredCard";
    // A remembered card that moved is a new object, so the server's own views already drop it.
    EXPECT_EQ(reasonsFor("Mode$ ChangesZone | Origin$ Battlefield | Destination$ Any | ValidCard$ Card.IsRemembered | "
                         "TriggerZones$ Battlefield | Static$ True | Execute$ Trig",
                         {forget}),
              QStringList{});
    EXPECT_EQ(reasonsFor("Mode$ ChangesZone | Origin$ Exile | Destination$ Hand | ValidCard$ Card.IsRemembered | "
                         "Static$ True | Execute$ Trig",
                         {forget}),
              QStringList{});
    // The same line with extra properties, and the imprinted form.
    EXPECT_EQ(reasonsFor("Mode$ ChangesZone | Origin$ Any | Destination$ Any | ValidCard$ Card.IsRemembered+YouCtrl | "
                         "Static$ True | Execute$ Trig",
                         {forget}),
              QStringList{});
    EXPECT_EQ(reasonsFor("Mode$ ChangesZone | Origin$ Exile | Destination$ Any | "
                         "ValidCard$ Card.IsImprinted+ExiledWithSourceLKI | Static$ True | Execute$ Trig",
                         {"Trig:DB$ Bookkeeping | ForgetImprinted$ TriggeredCard"}),
              QStringList{});
}

TEST(TrigStaticChain, RememberingAndForgettingBookkeepingAreSupported)
{
    // A memory line the resolve runs: it fills this chain's remembered set and keeps the result on the source.
    EXPECT_EQ(reasonsFor(kEnterLine, {"Trig:DB$ Bookkeeping | Defined$ TriggeredCardController | "
                                      "RememberObjects$ TriggeredCardController"}),
              QStringList{});
    EXPECT_EQ(reasonsFor(kEnterLine, {"Trig:DB$ Bookkeeping | RememberObjects$ TriggeredCard"}), QStringList{});
    // A forget of the card that moved needs no run: the server's memory views already drop it.
    EXPECT_EQ(reasonsFor("Mode$ ChangesZone | Origin$ Battlefield | Destination$ Any | "
                         "ValidCard$ Card.IsRemembered | TriggerZones$ Battlefield | Static$ True | Execute$ Trig",
                         {"Trig:DB$ Bookkeeping | ForgetObjects$ TriggeredCard"}),
              QStringList{});
}

TEST(TrigStaticChain, BookkeepingFormsTheResolveCannotRunStayManual)
{
    const auto stays = [&](const QString &chain) {
        return reasonsFor(kEnterLine, {"Trig:" + chain}).contains(staticReason("ChangesZone"));
    };
    EXPECT_TRUE(stays("DB$ Bookkeeping | NoteNumber$ X"));
    // #2502: RememberAll$ is a memory form the resolve runs (the battlefield when RememberZone$ is not given).
    EXPECT_FALSE(stays("DB$ Bookkeeping | RememberAll$ Creature.YouCtrl"));
    EXPECT_TRUE(stays("DB$ Bookkeeping | ForgetImprinted$ TriggeredCard"));
    EXPECT_TRUE(stays("DB$ Bookkeeping | ForgetObjects$ You"));
    EXPECT_TRUE(stays("DB$ Bookkeeping"));
    // A forget is never run: a chain that remembers then forgets stays manual.
    EXPECT_TRUE(reasonsFor(kEnterLine, {"Trig:DB$ Bookkeeping | RememberObjects$ TriggeredCard | SubAbility$ DBForget",
                                        "DBForget:DB$ Bookkeeping | ForgetObjects$ TriggeredCard"})
                    .contains(staticReason("ChangesZone")));
}
