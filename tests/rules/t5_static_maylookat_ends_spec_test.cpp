// t5b-static-maylookat-ends: the look part of a MayLookAt static beyond the plain top-of-library form
// (a host in the command zone, a condition on the host, a zone list, a standalone exile look), and an
// Effect whose own trigger ends it while its MayPlay grants are stored. Scripts are made-up cards in
// Forge's syntax; the shapes are the ones Forge cards use.
//
// The reasons here are the ones LookTopStatic and EffectStaticSpec put on a line; the static wrapper
// names them `static:MayLookAt:` in may_play.cpp.

#include <gtest/gtest.h>
#include <libcockatrice/rules/effects/effect_static.h>
#include <libcockatrice/rules/play_permission_static.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
LookTopStatic lookOf(const char *line)
{
    return LookTopStatic::parse(ScriptAbility::parse(QString::fromUtf8(line)));
}

EffectStaticSpec effectOf(const char *link, const QMap<QString, QString> &svars)
{
    return EffectStaticSpec::parse(ScriptAbility::parse(QString::fromUtf8(link)), svars);
}

bool names(const QStringList &reasons, const char *reason)
{
    return reasons.contains(QLatin1String(reason));
}

QString joined(const QStringList &reasons)
{
    return reasons.join(QLatin1Char(','));
}
} // namespace

// GameStage$ Play is the stage every running game is in, so it says nothing extra; another stage (never seen in
// Forge's scripts) is not read.
TEST(T5StaticMayLookAtEnds, GameStagePlayIsReadAndAnotherStageStaysManual)
{
    const LookTopStatic play = lookOf("Mode$ Continuous | Affected$ Card.TopLibrary+YouCtrl | AffectedZone$ Library | "
                                      "MayLookAt$ Player | GameStage$ Play");
    EXPECT_TRUE(play.isSupported()) << joined(play.reasons).toStdString();

    const LookTopStatic other = lookOf("Mode$ Continuous | Affected$ Card.TopLibrary+YouCtrl | "
                                       "AffectedZone$ Library | MayLookAt$ Player | GameStage$ Sideboard");
    EXPECT_TRUE(names(other.reasons, "maylookat:param.GameStage")) << joined(other.reasons).toStdString();
}

// A condition on the host is the same gate a Continuous static carries elsewhere: the parser records it, and the
// server judges it when it applies the static.
TEST(T5StaticMayLookAtEnds, HostConditionIsRecordedNotRefused)
{
    const LookTopStatic gated =
        lookOf("Mode$ Continuous | Affected$ Card.TopLibrary+YouCtrl | AffectedZone$ Library | MayLookAt$ You | "
               "IsPresent$ Card.Self | PresentCompare$ GE1 | Secondary$ True");
    EXPECT_TRUE(gated.isSupported()) << joined(gated.reasons).toStdString();
    EXPECT_TRUE(gated.condition.conditional);
    EXPECT_TRUE(gated.condition.hasPresence);

    // `IsSolved` is a Case designation the selector reads, so the condition is recorded rather than refused.
    const LookTopStatic solved =
        lookOf("Mode$ Continuous | Affected$ Card.TopLibrary+YouCtrl | AffectedZone$ Library | MayLookAt$ You | "
               "IsPresent$ Card.Self+IsSolved | Secondary$ True");
    EXPECT_TRUE(solved.isSupported()) << joined(solved.reasons).toStdString();
    EXPECT_TRUE(solved.condition.conditional);
    EXPECT_FALSE(names(solved.reasons, "maylookat:selector:IsSolved")) << joined(solved.reasons).toStdString();

    // A compare the condition reader can't parse is a reason too.
    const LookTopStatic unknown =
        lookOf("Mode$ Continuous | Affected$ Card.TopLibrary+YouCtrl | AffectedZone$ Library | MayLookAt$ You | "
               "IsPresent$ Card.Self | PresentCompare$ Bogus");
    EXPECT_FALSE(unknown.isSupported());
    EXPECT_TRUE(names(unknown.reasons, "maylookat:compare:Bogus")) << joined(unknown.reasons).toStdString();
}

// A vanguard / plane / emblem static sits in the command zone: the top card may still be revealed.
TEST(T5StaticMayLookAtEnds, ACommandZoneHostMayRevealTheTopCard)
{
    const LookTopStatic skybreen = lookOf("Mode$ Continuous | EffectZone$ Command | Affected$ Card.TopLibrary | "
                                          "AffectedZone$ Library | MayLookAt$ Player");
    EXPECT_TRUE(skybreen.isSupported()) << joined(skybreen.reasons).toStdString();
    EXPECT_EQ(skybreen.show, LookTopStatic::Show::Reveal);
    EXPECT_TRUE(skybreen.allLibraries);
}

// AffectedZone$ may name a list: the library part shows the top card, the battlefield part lets you look at
// face-down creatures.
TEST(T5StaticMayLookAtEnds, AZoneListReadsEachPart)
{
    const LookTopStatic lens =
        lookOf("Mode$ Continuous | Affected$ Card.TopLibrary+YouCtrl,Creature.faceDown+YouDontCtrl "
               "| AffectedZone$ Library,Battlefield | MayLookAt$ You");
    EXPECT_TRUE(lens.isSupported()) << joined(lens.reasons).toStdString();
    EXPECT_TRUE(lens.coversZone(QStringLiteral("Library")));
    EXPECT_TRUE(lens.coversZone(QStringLiteral("Battlefield")));
    EXPECT_FALSE(lens.coversZone(QStringLiteral("Exile")));
}

// A hand shown to every player is read since #3221; one only you may look at stays manual.
TEST(T5StaticMayLookAtEnds, OnlyAHandRevealToEveryoneIsRead)
{
    const LookTopStatic telepathy =
        lookOf("Mode$ Continuous | AffectedZone$ Hand | Affected$ Card.OppOwn | MayLookAt$ Player");
    EXPECT_TRUE(telepathy.isSupported()) << joined(telepathy.reasons).toStdString();
    const LookTopStatic mine = lookOf("Mode$ Continuous | AffectedZone$ Hand | Affected$ Card.OppOwn | MayLookAt$ You");
    EXPECT_FALSE(mine.isSupported());
    EXPECT_TRUE(names(mine.reasons, "maylookat:zone.Hand")) << joined(mine.reasons).toStdString();
}

// A private look at exiled cards with nothing to play is read: the owner is shown the faces of the cards.
TEST(T5StaticMayLookAtEnds, ExileLookWithoutPlayIsRead)
{
    const LookTopStatic broker =
        lookOf("Mode$ Continuous | Affected$ Card.ExiledWithSource | AffectedZone$ Exile | MayLookAt$ You");
    EXPECT_TRUE(broker.isSupported()) << joined(broker.reasons).toStdString();
    EXPECT_TRUE(broker.coversZone(QStringLiteral("Exile")));
}

// The SNC "shield" cycle: an Effect imprints itself, grants MayPlay for the imprinted card in exile, and ends when
// that card is cast. The cast takes the card out of exile, so the grant can't outlive the Effect.
TEST(T5StaticMayLookAtEnds, EndingTriggerOnTheGrantedCardIsRead)
{
    const QMap<QString, QString> svars{
        {"Land", "Mode$ Continuous | AffectedZone$ Battlefield | Affected$ Card.IsRemembered+!IsImprinted | "
                 "AddAbility$ Mana"},
        {"Mana", "AB$ Mana | Cost$ T | Produced$ Combo U B R | Amount$ 1"},
        {"MayPlay", "Mode$ Continuous | MayPlay$ True | Affected$ Card.IsImprinted+IsRemembered | "
                    "AffectedZone$ Exile | Secondary$ True"},
        {"Cast", "Mode$ SpellCast | ValidCard$ Card.IsImprinted+IsRemembered+wasCastFromExile | Execute$ ExileSelf | "
                 "Static$ True"},
        {"ExileSelf", "DB$ ChangeZone | Origin$ Command | Destination$ Exile | Defined$ Self"}};
    const EffectStaticSpec spec =
        effectOf("DB$ Effect | RememberObjects$ Targeted & Self | StaticAbilities$ Land,MayPlay | Triggers$ Cast | "
                 "ImprintCards$ Self | Duration$ Permanent | ForgetOnMoved$ Exile",
                 svars);
    EXPECT_FALSE(names(spec.reasons, "trigger:endsEffect.mayPlay")) << joined(spec.reasons).toStdString();
    EXPECT_TRUE(spec.supported()) << joined(spec.reasons).toStdString();
    // The ending trigger is read as an ordinary trigger: it ends the Effect when the card is cast.
    EXPECT_TRUE(spec.triggers.contains(QStringLiteral("Cast")));
}

// The same ending trigger beside a grant for some other card still outlives the Effect, so it stays refused.
TEST(T5StaticMayLookAtEnds, EndingTriggerBesideAnUnrelatedGrantStaysRefused)
{
    const QMap<QString, QString> svars{
        {"MayPlay", "Mode$ Continuous | MayPlay$ True | Affected$ Card.IsRemembered | AffectedZone$ Graveyard"},
        {"Cast", "Mode$ SpellCast | ValidCard$ Card.IsImprinted+IsRemembered+wasCastFromExile | Execute$ ExileSelf | "
                 "Static$ True"},
        {"ExileSelf", "DB$ ChangeZone | Origin$ Command | Destination$ Exile | Defined$ Self"}};
    const EffectStaticSpec spec =
        effectOf("DB$ Effect | RememberObjects$ Targeted & Self | StaticAbilities$ MayPlay | Triggers$ Cast | "
                 "ImprintCards$ Self | Duration$ Permanent | ForgetOnMoved$ Exile",
                 svars);
    EXPECT_TRUE(names(spec.reasons, "trigger:endsEffect.mayPlay")) << joined(spec.reasons).toStdString();
}
