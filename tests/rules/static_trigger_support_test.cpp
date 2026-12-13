/** @file static_trigger_support_test.cpp
 *  @brief W22-5 slice 1: which `Static$ True` ChangesZone lines the support check treats as doing nothing (forget a card
 *         that left exile, or Cleanup), and that every other chain still reports its own blockers.
 *  @ingroup Tests
 */

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{

/// Support reasons of the one trigger on a face whose Execute$ SVar is @p chain (a name per `SVar:` pair, DBForget first).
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
