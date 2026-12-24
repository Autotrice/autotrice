// t8-615: cast permissions and restrictions in statics: MayPlay with a ValidSA cast mode from the graveyard, CantBeCast
// from the command zone, CastWithFlash from the command zone.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/cast_restriction.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/play_permission_static.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList coverageReasons(const char *line)
{
    CardFace face;
    return checkStaticLine(face, ScriptAbility::parse(QString::fromLatin1(line)));
}
PlayPermissionStatic play(const char *line)
{
    return PlayPermissionStatic::parse(ScriptAbility::parse(QString::fromLatin1(line)));
}
CastRestrictionStatic restrict(const char *line)
{
    return CastRestrictionStatic::parse(ScriptAbility::parse(QString::fromLatin1(line)));
}
} // namespace

TEST(T8615CastStatics, MayPlayBlitzFromGraveyardIsRead)
{
    const char *line = "Mode$ Continuous | Affected$ Card.Self | MayPlay$ True | ValidSA$ Spell.Blitz | "
                       "AffectedZone$ Graveyard | EffectZone$ Graveyard";
    const PlayPermissionStatic p = play(line);
    EXPECT_TRUE(p.reasons.isEmpty()) << p.reasons.join(",").toStdString();
    EXPECT_EQ(p.castMode, QStringLiteral("Blitz"));
    EXPECT_TRUE(coverageReasons(line).isEmpty()) << coverageReasons(line).join(",").toStdString();
}

TEST(T8615CastStatics, MayPlayWarpMutateBestowStayManualUntilTheServerRunsThem)
{
    for (const char *mode : {"Warp", "Mutate", "Bestow"}) {
        const QByteArray line = QByteArray("Mode$ Continuous | Affected$ Card.Self | MayPlay$ True | ValidSA$ Spell.") +
                                mode + " | AffectedZone$ Graveyard | EffectZone$ Graveyard";
        CardFace face;
        const QStringList r = checkStaticLine(face, ScriptAbility::parse(QString::fromLatin1(line)));
        EXPECT_FALSE(r.isEmpty()) << mode << ": " << r.join(",").toStdString();
    }
}

TEST(T8615CastStatics, CantBeCastFromCommandZone)
{
    const char *line = "Mode$ CantBeCast | EffectZone$ Command | ValidCard$ Instant,Sorcery | Caster$ You";
    const CastRestrictionStatic s = restrict(line);
    EXPECT_TRUE(s.isSupported()) << s.reasons.join(",").toStdString();
    EXPECT_TRUE(coverageReasons(line).isEmpty()) << coverageReasons(line).join(",").toStdString();
}

TEST(T8615CastStatics, CastWithFlashFromCommandZone)
{
    const char *line = "Mode$ CastWithFlash | ValidCard$ Artifact,Creature,Enchantment | ValidSA$ Spell | "
                       "EffectZone$ Command | Caster$ You";
    const CastRestrictionStatic s = restrict(line);
    EXPECT_TRUE(s.isSupported()) << s.reasons.join(",").toStdString();
    EXPECT_TRUE(coverageReasons(line).isEmpty()) << coverageReasons(line).join(",").toStdString();
}
