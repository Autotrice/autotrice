// t8-495 Casting with blitz or surge from other zones: a MayPlay permission may name one cast mode
// (`ValidSA$ Spell.Blitz` / `Spell.Surge`), `K:Surge` is priced as an alternative cost gated on a spell already cast
// this turn, and `K:Blitz` expands into its alternative cost plus the haste / dies-draw / end-step sacrifice riders.
// `Condition$ Surge` and `Condition$ Blitzed` are cast flags read from the card, like `Condition$ Evoked`.
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/alt_cast_spec.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/link_condition.h>
#include <libcockatrice/rules/play_permission_static.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/turn_history.h>

using namespace rules;

namespace
{
PlayPermissionStatic playOf(const char *text)
{
    return PlayPermissionStatic::parse(ScriptAbility::parse(text));
}

bool names(const QStringList &list, const QString &name)
{
    for (const QString &item : list) {
        if (item.startsWith(name)) {
            return true;
        }
    }
    return false;
}

ScriptAbility link(const char *text)
{
    return ScriptAbility::parse(text);
}

FaceSupport support(const QString &text)
{
    return checkSupport(CardScript::parse(text).faces[0]);
}

bool hasReason(const FaceSupport &s, const QString &reason)
{
    for (const AbilitySupport &ability : s.abilities) {
        for (const QString &text : ability.reasons) {
            if (text.contains(reason)) {
                return true;
            }
        }
    }
    return false;
}

TurnCast castBy(int playerId, quintptr card, int zoneChanges)
{
    TurnCast cast;
    cast.casterId = playerId;
    cast.card = card;
    cast.cardZoneChanges = zoneChanges;
    return cast;
}
} // namespace

// The permission field: `Spell.<mode>` is read for a mode the server runs, and kept on the permission.
TEST(T8_495CastingWithBlitzOrSurgeFromOther, MayPlayValidSAReadsARunningCastMode)
{
    const PlayPermissionStatic blitz = playOf(
        "Mode$ Continuous | Affected$ Card.Self | AffectedZone$ Graveyard | MayPlay$ True | ValidSA$ Spell.Blitz");
    EXPECT_TRUE(blitz.isSupported()) << blitz.reasons.join(' ').toStdString();
    EXPECT_FALSE(names(blitz.reasons, "mayplay:valid-sa")) << blitz.reasons.join(' ').toStdString();
    EXPECT_EQ(blitz.castMode, QStringLiteral("Blitz"));

    const PlayPermissionStatic surge =
        playOf("Mode$ Continuous | Affected$ Card.Self | AffectedZone$ Exile | MayPlay$ True | ValidSA$ Spell.Surge");
    EXPECT_TRUE(surge.isSupported()) << surge.reasons.join(' ').toStdString();
    EXPECT_EQ(surge.castMode, QStringLiteral("Surge"));

    // The plain form names no mode.
    const PlayPermissionStatic plain =
        playOf("Mode$ Continuous | Affected$ Card.Self | AffectedZone$ Graveyard | MayPlay$ True | ValidSA$ Spell");
    EXPECT_TRUE(plain.isSupported()) << plain.reasons.join(' ').toStdString();
    EXPECT_TRUE(plain.castMode.isEmpty());
}

TEST(T8_495CastingWithBlitzOrSurgeFromOther, MayPlayValidSAKeepsAnUnrunModeManual)
{
    for (const char *mode : {"Spell.Warp", "Spell.Bestow", "Spell.Mutate", "Spell.Teamwork"}) {
        const QByteArray text = (QStringLiteral("Mode$ Continuous | Affected$ Card.Self | AffectedZone$ Graveyard | "
                                                "MayPlay$ True | ValidSA$ ") +
                                 QLatin1String(mode))
                                    .toUtf8();
        const PlayPermissionStatic manual = playOf(text.constData());
        EXPECT_TRUE(names(manual.reasons, "mayplay:valid-sa"))
            << mode << ": " << manual.reasons.join(' ').toStdString();
        EXPECT_TRUE(manual.castMode.isEmpty()) << mode;
    }
}

// K:Surge is an alternative cost, like Prowl/Mayhem, with its own flag.
TEST(T8_495CastingWithBlitzOrSurgeFromOther, SurgeKeywordIsAnAlternativeCost)
{
    const CardScript script = CardScript::parse(
        QStringLiteral("Name:Test Surge\nManaCost:3 U\nTypes:Sorcery\nK:Surge:1 U\nA:SP$ Draw | NumCards$ 1\n"));
    const QList<AlternativeCostStatic> alts = AlternativeCostStatic::forSpell(script.faces[0]);
    ASSERT_EQ(alts.size(), 1);
    EXPECT_TRUE(alts[0].surge);
    EXPECT_TRUE(alts[0].isSupported()) << alts[0].reasons.join(' ').toStdString();
    EXPECT_EQ(alts[0].effectZone, QStringLiteral("Hand"));
    EXPECT_FALSE(alts[0].cost.mana.isEmpty());

    EXPECT_EQ(AltCastSpec::parse(QStringLiteral("Surge:1 U")).kind, AltCastSpec::Surge);
    // Only a mana cost: the condition is read from the turn's history.
    EXPECT_TRUE(
        AltCastSpec::parse(QStringLiteral("Surge:Sac<1/Creature>")).reasons.contains(QStringLiteral("surge:cost:Sac")));
}

TEST(T8_495CastingWithBlitzOrSurgeFromOther, SurgeHoldsAfterAnotherSpellThisTurn)
{
    TurnHistory history;
    EXPECT_EQ(surgeHolds(history, 2, 0, 0), Match::No); // the first spell of the turn
    history.casts.append(castBy(2, 0x100, 3));
    EXPECT_EQ(surgeHolds(history, 2, 0x200, 4), Match::Yes); // an earlier spell of theirs
    EXPECT_EQ(surgeHolds(history, 1, 0x300, 5), Match::No);  // someone else's cast is not theirs
}

TEST(T8_495CastingWithBlitzOrSurgeFromOther, SurgeDoesNotCountItself)
{
    TurnHistory history;
    history.casts.append(castBy(2, 0x100, 3));
    // The spell being cast is already on the stack: its own record is not a spell cast before it.
    EXPECT_EQ(surgeHolds(history, 2, 0x100, 3), Match::No);
    // The same card cast again is a new object (another zone-change count), so the first cast counts.
    EXPECT_EQ(surgeHolds(history, 2, 0x100, 4), Match::Yes);
}

TEST(T8_495CastingWithBlitzOrSurgeFromOther, SurgeIsUnknownWhenTheHistoryWasTruncated)
{
    TurnHistory history;
    history.castsTruncated = true;
    EXPECT_EQ(surgeHolds(history, 2, 0x100, 3), Match::Unknown);
}

// K:Blitz expands like Evoke: the alternative cost plus the three riders, run only for a blitzed permanent.
TEST(T8_495CastingWithBlitzOrSurgeFromOther, BlitzKeywordExpandsIntoCostAndRiders)
{
    const CardScript script =
        CardScript::parse(QStringLiteral("Name:Test Blitz\nManaCost:2 R\nTypes:Creature Human\nPT:2/1\nK:Blitz:1 R\n"));
    const CardFace &face = script.faces[0];

    bool foundAlt = false;
    for (const ScriptAbility &line : face.statics) {
        if (line.api != QLatin1String("AlternativeCost")) {
            continue;
        }
        foundAlt = line.param(QStringLiteral("Blitz")).trimmed() == QLatin1String("True");
    }
    EXPECT_TRUE(foundAlt);

    const QList<AlternativeCostStatic> alts = AlternativeCostStatic::forSpell(face);
    ASSERT_EQ(alts.size(), 1);
    EXPECT_TRUE(alts[0].blitz);
    EXPECT_FALSE(alts[0].evoke);
    EXPECT_TRUE(alts[0].isSupported()) << alts[0].reasons.join(' ').toStdString();

    EXPECT_TRUE(face.svars.contains(QStringLiteral("BlitzEnter")));
    EXPECT_TRUE(face.svars.contains(QStringLiteral("BlitzSchedule")));
    EXPECT_TRUE(face.svars.contains(QStringLiteral("BlitzSac")));
    EXPECT_TRUE(face.svars.contains(QStringLiteral("BlitzDraw")));
    // The card has left by the time the draw resolves, so the link has no gate of its own (#2982).
    EXPECT_FALSE(face.svars.value(QStringLiteral("BlitzDraw")).contains(QStringLiteral("Condition$")));
    // The enters trigger and the dies trigger, both only for a permanent that was blitzed.
    ASSERT_EQ(face.triggers.size(), 2);
    for (const ScriptAbility &trigger : face.triggers) {
        EXPECT_EQ(trigger.param(QStringLiteral("ValidCard")).trimmed(), QStringLiteral("Card.Self+blitzed"));
    }
}

TEST(T8_495CastingWithBlitzOrSurgeFromOther, SurgeAndBlitzedConditionsAreCastFlags)
{
    EXPECT_TRUE(hasSurgedCondition(link("DB$ Draw | Condition$ Surge")));
    EXPECT_FALSE(hasSurgedCondition(link("DB$ Draw | Condition$ Kicked")));
    EXPECT_TRUE(hasBlitzedCondition(link("DB$ Draw | Condition$ Blitzed")));
    // Like Evoked, neither is a named LinkCondition: the resolver reads them from the card.
    EXPECT_FALSE(LinkGate::hasNamedCondition(link("DB$ Draw | Condition$ Surge")));
    EXPECT_FALSE(LinkGate::hasNamedCondition(link("DB$ Draw | Condition$ Blitzed")));

    // checkSupport judges the effect without the flag: no `param:<api>.Condition` reason for it.
    const FaceSupport s =
        support(QStringLiteral("Name:Test\nManaCost:2 U\nTypes:Sorcery\n"
                               "A:SP$ Draw | NumCards$ 1 | SubAbility$ DBToken\n"
                               "SVar:DBToken:DB$ Token | TokenScript$ u_8_8_octopus | TokenOwner$ You "
                               "| Condition$ Surge\nK:Surge:1 U\n"));
    EXPECT_FALSE(hasReason(s, QStringLiteral("param:Token.Condition")))
        << (s.abilities.isEmpty() ? QString() : s.abilities[0].reasons.join(' ')).toStdString();
}
