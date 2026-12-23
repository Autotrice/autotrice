// t5b-static-mayplay: the look part of a MayPlay line, and the ValidSA$ restriction, are read without
// turning the whole play permission manual. Scripts are made-up cards; the shapes are the ones Forge
// cards use (a typed top-of-library selector, a self-referential host, an exiled card, a cast mode).
//
// The reasons here are the ones PlayPermissionStatic and LookTopStatic put on a line; the static
// wrapper names them `static:MayPlay:` / `static:MayLookAt:` in may_play.cpp.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/play_permission_static.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
PlayPermissionStatic playOf(const char *line)
{
    return PlayPermissionStatic::parse(ScriptAbility::parse(QString::fromUtf8(line)));
}

LookTopStatic lookOf(const char *line)
{
    return LookTopStatic::parse(ScriptAbility::parse(QString::fromUtf8(line)));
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

// A typed top-card selector ("as long as the top card is a creature ... you may cast it") is judged by
// the play part, which already strips TopLibrary; the look part must not veto it.
TEST(T5StaticMayplayTest, CombinedLibraryLookReadsTypedTopSelectors)
{
    const char *lines[] = {
        "Mode$ Continuous | Affected$ Creature.TopLibrary+YouCtrl+nonLand | AffectedZone$ Library | "
        "EffectZone$ Battlefield | MayPlay$ True | MayLookAt$ You",
        "Mode$ Continuous | Affected$ Faerie.TopLibrary+YouOwn,Instant.TopLibrary+YouOwn | AffectedZone$ Library | "
        "EffectZone$ Battlefield | MayPlay$ True | MayLookAt$ You",
        "Mode$ Continuous | Affected$ "
        "Land.TopLibrary+YouCtrl,Creature.TopLibrary+YouCtrl,Enchantment.TopLibrary+YouCtrl "
        "| AffectedZone$ Library | EffectZone$ Battlefield | MayPlay$ True | MayLookAt$ You",
    };
    for (const char *line : lines) {
        const PlayPermissionStatic permission = playOf(line);
        EXPECT_TRUE(permission.isSupported()) << line << ": " << joined(permission.reasons).toStdString();
        EXPECT_TRUE(permission.mayLookPrivate) << line;
        EXPECT_FALSE(permission.mayLookPublic) << line;
    }
}

// A host that is itself the top card ("as long as CARDNAME is on top of your library") works from any
// zone, and its selector names its own card, so it is a look at the controller's library only.
TEST(T5StaticMayplayTest, CombinedLibraryLookAllowsASelfReferentialHost)
{
    const char *line = "Mode$ Continuous | Affected$ Card.Self+TopLibrary | AffectedZone$ Library | EffectZone$ All | "
                       "MayPlay$ True | MayLookAt$ You";
    const PlayPermissionStatic permission = playOf(line);
    EXPECT_TRUE(permission.isSupported()) << joined(permission.reasons).toStdString();
    EXPECT_TRUE(permission.mayLookPrivate);
    EXPECT_FALSE(lookOf(line).allLibraries);
}

// A private look over every player's library still cannot be shown for an opponent's top card; a
// public reveal can.
TEST(T5StaticMayplayTest, CombinedLibraryLookKeepsAPrivateLookOverEveryLibraryManual)
{
    const PlayPermissionStatic everyLibrary =
        playOf("Mode$ Continuous | Affected$ Card.TopLibrary | AffectedZone$ Library | MayPlay$ True | "
               "MayLookAt$ You");
    EXPECT_TRUE(names(everyLibrary.reasons, "mayplay:look-at")) << joined(everyLibrary.reasons).toStdString();

    const PlayPermissionStatic revealed =
        playOf("Mode$ Continuous | Affected$ Card.TopLibrary | AffectedZone$ Library | MayPlay$ True | "
               "MayLookAt$ Player");
    EXPECT_TRUE(revealed.isSupported()) << joined(revealed.reasons).toStdString();
    EXPECT_TRUE(revealed.mayLookPublic);
    EXPECT_FALSE(revealed.mayLookPrivate);
}

// `MayLookAt$ True` on a combined line is the plain "you may look at it" (a private look).
TEST(T5StaticMayplayTest, CombinedExileLookReadsTrueAsAPrivateLook)
{
    const PlayPermissionStatic exiled =
        playOf("Mode$ Continuous | Affected$ Card.IsRemembered | AffectedZone$ Exile | MayPlay$ True | "
               "MayLookAt$ True");
    EXPECT_TRUE(exiled.isSupported()) << joined(exiled.reasons).toStdString();
    EXPECT_TRUE(exiled.mayLookPrivate);

    const PlayPermissionStatic shared =
        playOf("Mode$ Continuous | Affected$ Card.IsRemembered | AffectedZone$ Exile | MayPlay$ True | "
               "MayLookAt$ Player");
    EXPECT_TRUE(names(shared.reasons, "mayplay:look-at")) << joined(shared.reasons).toStdString();
}

// The condition, price words and selector of a combined line belong to the play part: the look part
// must not name them as its own reason.
TEST(T5StaticMayplayTest, CombinedLookLeavesThePlayPartItsConditionAndPrice)
{
    const PlayPermissionStatic gated =
        playOf("Mode$ Continuous | Affected$ Card.TopLibrary+YouCtrl | AffectedZone$ Library | MayPlay$ True | "
               "MayLookAt$ You | IsPresent$ Card.Self+IsSolved");
    EXPECT_FALSE(names(gated.reasons, "mayplay:look-at")) << joined(gated.reasons).toStdString();

    const PlayPermissionStatic priced =
        playOf("Mode$ Continuous | Affected$ Card.TopLibrary+YouCtrl | AffectedZone$ Library | MayPlay$ True | "
               "MayLookAt$ You | MayPlayWithoutManaCost$ True");
    EXPECT_FALSE(names(priced.reasons, "mayplay:look-at")) << joined(priced.reasons).toStdString();
}

// Without MayPlay$ the look stands alone: its selector must name the top card, as before.
TEST(T5StaticMayplayTest, StandaloneLookStillNamesATypedTopSelector)
{
    const LookTopStatic typed =
        lookOf("Mode$ Continuous | Affected$ Creature.TopLibrary+YouCtrl | AffectedZone$ Library | MayLookAt$ You");
    EXPECT_TRUE(names(typed.reasons, "maylookat:selector")) << joined(typed.reasons).toStdString();

    const LookTopStatic topCard =
        lookOf("Mode$ Continuous | Affected$ Card.TopLibrary+YouCtrl | AffectedZone$ Library | MayLookAt$ You");
    EXPECT_TRUE(topCard.isSupported()) << joined(topCard.reasons).toStdString();
}

// A comma list of zones is one permission over each of them (`you may play it from your graveyard or
// exile`), and the host may sit in any zone the EffectZone$ list names.
TEST(T5StaticMayplayTest, ZoneAndEffectZoneListsAreRead)
{
    const PlayPermissionStatic both = playOf("Mode$ Continuous | Affected$ Card.Self | AffectedZone$ Exile,Graveyard | "
                                             "EffectZone$ Exile,Graveyard | MayPlay$ True");
    EXPECT_TRUE(both.isSupported()) << joined(both.reasons).toStdString();
    EXPECT_TRUE(both.coversZone(QStringLiteral("Exile")));
    EXPECT_TRUE(both.coversZone(QStringLiteral("Graveyard")));
    EXPECT_FALSE(both.coversZone(QStringLiteral("Library")));

    // One zone the server has no place for keeps its own reason; the readable one beside it is still read.
    const PlayPermissionStatic sideboard =
        playOf("Mode$ Continuous | Affected$ Card.YouOwn | AffectedZone$ Sideboard,Graveyard | MayPlay$ True");
    EXPECT_TRUE(names(sideboard.reasons, "mayplay:zone.Sideboard")) << joined(sideboard.reasons).toStdString();
    EXPECT_FALSE(names(sideboard.reasons, "mayplay:zone.Graveyard")) << joined(sideboard.reasons).toStdString();
}

// A ValidSA$ naming a cast mode is read when the server runs that mode (`Spell.Blitz`), and stays manual
// otherwise (mutate, bestow, warp). The plain `Spell` form is read.
TEST(T5StaticMayplayTest, ValidSAReadsAPlainSpellAndARunningCastMode)
{
    const PlayPermissionStatic plain =
        playOf("Mode$ Continuous | Affected$ Card.Self | AffectedZone$ Graveyard | MayPlay$ True | ValidSA$ Spell");
    EXPECT_FALSE(names(plain.reasons, "mayplay:valid-sa")) << joined(plain.reasons).toStdString();

    const PlayPermissionStatic blitz = playOf(
        "Mode$ Continuous | Affected$ Card.Self | AffectedZone$ Graveyard | MayPlay$ True | ValidSA$ Spell.Blitz");
    EXPECT_FALSE(names(blitz.reasons, "mayplay:valid-sa")) << joined(blitz.reasons).toStdString();
    EXPECT_EQ(blitz.castMode, QStringLiteral("Blitz"));

    for (const char *mode : {"Spell.Mutate", "Spell.Bestow", "Spell.Warp"}) {
        const QByteArray text = (QStringLiteral("Mode$ Continuous | Affected$ Card.Self | AffectedZone$ Graveyard | "
                                                "MayPlay$ True | ValidSA$ ") +
                                 QLatin1String(mode))
                                    .toUtf8();
        const PlayPermissionStatic manual = playOf(text.constData());
        EXPECT_TRUE(names(manual.reasons, "mayplay:valid-sa")) << mode << ": " << joined(manual.reasons).toStdString();
    }
}
