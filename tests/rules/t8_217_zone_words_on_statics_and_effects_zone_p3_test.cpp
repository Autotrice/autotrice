// t8-217 (part 3): zone words on statics. One shared reader (rules::staticZoneOk) reads a static's EffectZone list,
// so every static accepts the zones it can actually run and refuses the rest with the same `zone:<word>` reason.

#include <gtest/gtest.h>
#include <libcockatrice/rules/attack_restrict.h>
#include <libcockatrice/rules/cant_action_static.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/cast_restriction.h>
#include <libcockatrice/rules/combat_restriction.h>
#include <libcockatrice/rules/hand_size_static.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{

ScriptAbility line(const char *text)
{
    return ScriptAbility::parse(QString::fromLatin1(text));
}

bool has(const QStringList &reasons, const char *reason)
{
    return reasons.contains(QString::fromLatin1(reason));
}

std::string joined(const QStringList &reasons)
{
    return reasons.join(QStringLiteral(", ")).toStdString();
}

/// Every reason a whole face raises: its static/replacement vetoes and each ability's own.
QStringList faceReasons(const QString &script)
{
    const FaceSupport support = checkSupport(CardScript::parse(script).faces[0]);
    QStringList reasons = support.vetoReasons;
    for (const AbilitySupport &ability : support.abilities) {
        reasons.append(ability.reasons);
    }
    return reasons;
}

} // namespace

// ---------------------------------------------------------------- the shared reader

TEST(T8_217ZoneWordsP3, SharedReaderReadsEveryZoneWord)
{
    QStringList reasons;
    // No EffectZone$: the battlefield, with nothing to refuse.
    EXPECT_TRUE(staticZoneOk(line("Mode$ Continuous"), {QStringLiteral("Battlefield")}, reasons));
    EXPECT_TRUE(reasons.isEmpty()) << joined(reasons);

    // `All` is every zone: it sets the flag instead of naming one zone.
    bool everyZone = false;
    EXPECT_TRUE(staticZoneOk(line("Mode$ Continuous | EffectZone$ All"), {QStringLiteral("Battlefield")}, reasons,
                             QStringLiteral("EffectZone"), &everyZone));
    EXPECT_TRUE(everyZone);
    EXPECT_TRUE(reasons.isEmpty()) << joined(reasons);

    // Command is only taken when the caller can run it, and only then is the flag set.
    bool commandZone = false;
    EXPECT_FALSE(staticZoneOk(line("Mode$ Continuous | EffectZone$ Command"), {QStringLiteral("Battlefield")}, reasons,
                              QStringLiteral("EffectZone"), nullptr, &commandZone));
    EXPECT_TRUE(has(reasons, "zone:Command")) << joined(reasons);
    EXPECT_FALSE(commandZone);

    reasons.clear();
    EXPECT_TRUE(staticZoneOk(line("Mode$ Continuous | EffectZone$ Command"),
                             {QStringLiteral("Battlefield"), QStringLiteral("Command")}, reasons,
                             QStringLiteral("EffectZone"), nullptr, &commandZone));
    EXPECT_TRUE(commandZone);
    EXPECT_TRUE(reasons.isEmpty()) << joined(reasons);
}

TEST(T8_217ZoneWordsP3, SharedReaderReadsAList)
{
    // A list names each zone: Battlefield is fine, Exile is refused on its own.
    QStringList reasons;
    EXPECT_FALSE(staticZoneOk(line("Mode$ Continuous | EffectZone$ Battlefield,Exile"), {QStringLiteral("Battlefield")},
                              reasons));
    EXPECT_TRUE(has(reasons, "zone:Exile")) << joined(reasons);
    EXPECT_EQ(reasons.size(), 1) << joined(reasons);
}

// ---------------------------------------------------------------- static readers

TEST(T8_217ZoneWordsP3, AttackRestrictionFromCommandZone)
{
    // An attack restriction from an emblem or effect in the command zone is as active as a battlefield one.
    const AttackRestrict parsed =
        AttackRestrict::parse(line("Mode$ AttackRestrict | MaxAttackers$ 1 | EffectZone$ Command"));
    EXPECT_TRUE(parsed.reasons.isEmpty()) << joined(parsed.reasons);
}

TEST(T8_217ZoneWordsP3, AttackRestrictionRefusesOtherZones)
{
    const AttackRestrict parsed =
        AttackRestrict::parse(line("Mode$ AttackRestrict | MaxAttackers$ 1 | EffectZone$ Graveyard"));
    EXPECT_TRUE(has(parsed.reasons, "zone:Graveyard")) << joined(parsed.reasons);
}

TEST(T8_217ZoneWordsP3, AttackRequirementFromCommandZone)
{
    const AttackRequirement parsed = AttackRequirement::parse(
        line("Mode$ AttackRequirement | ValidCard$ Creature | ValidAttacker$ Creature | EffectZone$ Command"));
    EXPECT_TRUE(parsed.reasons.isEmpty()) << joined(parsed.reasons);
}

TEST(T8_217ZoneWordsP3, HandSizeStaticFromCommandZone)
{
    const HandSizeStatic parsed =
        HandSizeStatic::parse(line("Mode$ Continuous | Affected$ You | SetMaxHandSize$ 7 | EffectZone$ Command"), {});
    EXPECT_TRUE(parsed.reasons.isEmpty()) << joined(parsed.reasons);
}

TEST(T8_217ZoneWordsP3, CantDrawFromCommandZone)
{
    const CantDrawStatic parsed =
        CantDrawStatic::parse(line("Mode$ CantDraw | ValidPlayer$ Player | EffectZone$ Command"));
    EXPECT_TRUE(parsed.reasons.isEmpty()) << joined(parsed.reasons);
    EXPECT_TRUE(parsed.commandZone);
}

TEST(T8_217ZoneWordsP3, CastWithFlashFromCommandZone)
{
    const CastRestrictionStatic parsed = CastRestrictionStatic::parse(
        line("Mode$ CastWithFlash | ValidCard$ Enchantment | ValidSA$ Spell | Caster$ Player | EffectZone$ Command"));
    EXPECT_TRUE(parsed.reasons.isEmpty()) << joined(parsed.reasons);
    EXPECT_TRUE(parsed.commandZone);
}

TEST(T8_217ZoneWordsP3, CantBeCastFromCommandZoneIsRead)
{
    // t8-615: a vanguard or scheme card's cast prohibition is read from the command zone (server_cast_restrictions).
    const CastRestrictionStatic parsed =
        CastRestrictionStatic::parse(line("Mode$ CantBeCast | ValidCard$ Card | EffectZone$ Command"));
    EXPECT_FALSE(has(parsed.reasons, "zone:Command")) << joined(parsed.reasons);
    EXPECT_TRUE(parsed.commandZone);
}

TEST(T8_217ZoneWordsP3, FaceVetoNamesTheZoneOnce)
{
    // The whole face reports the shared reason, not one per key.
    const QStringList reasons =
        faceReasons(QStringLiteral("Name:Test Static\nManaCost:1\nTypes:Creature\n"
                                   "S:Mode$ Continuous | Affected$ You | SetMaxHandSize$ 7 | EffectZone$ Graveyard\n"));
    EXPECT_TRUE(has(reasons, "zone:Graveyard")) << joined(reasons);
    EXPECT_EQ(reasons.count(QStringLiteral("zone:Graveyard")), 1) << joined(reasons);
}

// ---------------------------------------------------------------- still manual
// Each pins the exact reason a card below still raises; the PR names what is missing for each.

TEST(T8_217ZoneWordsP3, PresenceInCommandZoneStaysManual)
{
    // Underbridge Warlock: a boon is an Effect living in the command zone, and the board has no list of them.
    // Missing: boon objects recorded on the board so `IsPresent$ Boon.YouOwn | PresentZone$ Command` can count.
    const QStringList reasons = faceReasons(
        QStringLiteral("Name:Test Boon\nManaCost:1\nTypes:Creature\n"
                       "T:Mode$ Phase | Phase$ End of Turn | IsPresent$ Boon.YouOwn | PresentZone$ Command | "
                       "ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigMill\n"
                       "SVar:TrigMill:DB$ Mill | NumCards$ 3\n"));
    EXPECT_TRUE(has(reasons, "zone:Command")) << joined(reasons);
}

TEST(T8_217ZoneWordsP3, PresenceOnTheStackStaysManual)
{
    // Molten Disaster: a static that applies while its own spell is on the stack. The board has no stack list, and a
    // static on the spell is not evaluated while it is being cast. Missing: a source-on-stack read.
    const QStringList reasons =
        faceReasons(QStringLiteral("Name:Test Split\nManaCost:1\nTypes:Sorcery\n"
                                   "S:Mode$ Continuous | IsPresent$ Card.Self+kicked | PresentZone$ Stack | "
                                   "CharacteristicDefining$ True | AddKeyword$ Split second\n"));
    EXPECT_TRUE(has(reasons, "zone:Stack")) << joined(reasons);
}

TEST(T8_217ZoneWordsP3, ChangeZoneAllFromLibraryStaysManual)
{
    // Doomsday: one ChangeZoneAll sweeps the graveyard and the library into exile. The handler plans one origin per
    // move, and a library sweep reveals the hidden library order. Missing: a per-origin plan that keeps the exile
    // face down.
    const QStringList reasons =
        checkAbilityLink(ScriptAbility::parse(QStringLiteral(
                             "DB$ ChangeZoneAll | Defined$ You | Origin$ Graveyard,Library | Destination$ Exile | "
                             "ChangeType$ Card.!IsRemembered")),
                         false);
    EXPECT_TRUE(has(reasons, "zone:ChangeZoneAll.Origin.Library")) << joined(reasons);
}
