// ZONE-KEYWORDS: `AffectedZone$ Hand | AddKeyword$ Cycling:<cost>` (and `Miracle:<cost>`) is supported; every other
// keyword stays manual.
// The lines are shaped like real Forge `S:` lines; the cards are not copied.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/keyword_grant.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
ZoneKeywordGrant grant(const char *line)
{
    return ZoneKeywordGrant::parse(ScriptAbility::parse(QString::fromLatin1(line)));
}

FaceSupport supportOf(const char *line)
{
    CardFace face;
    face.statics.append(ScriptAbility::parse(QString::fromLatin1(line)));
    return checkSupport(face);
}
} // namespace

TEST(ZoneKeywordGrant, PlainCyclingInHandIsSupported)
{
    const ZoneKeywordGrant g = grant("Mode$ Continuous | Affected$ Land.YouOwn | AffectedZone$ Hand | "
                                     "AddKeyword$ Cycling:R | Description$ Each land card in your hand has cycling {R}.");
    EXPECT_TRUE(g.supported());
    EXPECT_EQ(g.keywords, QStringList({"Cycling:R"}));
    EXPECT_TRUE(supportOf("Mode$ Continuous | Affected$ Land.YouOwn | AffectedZone$ Hand | AddKeyword$ Cycling:R")
                    .vetoReasons.isEmpty());
    EXPECT_TRUE(supportOf("Mode$ Continuous | Affected$ Card.Historic+YouOwn | EffectZone$ Battlefield | "
                          "AffectedZone$ Hand | AddKeyword$ Cycling:2 W")
                    .vetoReasons.isEmpty());
}

TEST(ZoneKeywordGrant, OtherKeywordsStayManualWithAReason)
{
    // Miracle:<cost> is read since KW-MIRACLE (miracle_spec_test); a bare Miracle has no cost to cast for.
    for (const char *keyword : {"TypeCycling:Sliver:3", "Miracle", "Foretell", "Warp:3", "Ninjutsu:1 U B"}) {
        const QString line =
            QStringLiteral("Mode$ Continuous | Affected$ Card.YouOwn | AffectedZone$ Hand | AddKeyword$ ") +
            QString::fromLatin1(keyword);
        CardFace face;
        face.statics.append(ScriptAbility::parse(line));
        const FaceSupport s = checkSupport(face);
        const QString name = QString::fromLatin1(keyword).section(QLatin1Char(':'), 0, 0).section(QLatin1Char(' '), 0, 0);
        EXPECT_TRUE(s.vetoReasons.contains(QStringLiteral("zone-keyword:") + name)) << keyword;
    }
}

TEST(ZoneKeywordGrant, GatesAndOtherZonesStayManual)
{
    EXPECT_FALSE(grant("Mode$ Continuous | Affected$ Card.YouOwn | AffectedZone$ Hand | AddKeyword$ Cycling:2 | "
                       "Condition$ PlayerTurn")
                     .supported());
    EXPECT_FALSE(grant("Mode$ Continuous | Affected$ Card | AffectedZone$ Hand | EffectZone$ Command | "
                       "AddKeyword$ Cycling:2")
                     .supported());
    EXPECT_FALSE(grant("Mode$ Continuous | Affected$ Card.YouOwn | AffectedZone$ Hand | AddKeyword$ Cycling:CardManaCost")
                     .supported());
    EXPECT_FALSE(grant("Mode$ Continuous | Affected$ Card.YouOwn | AffectedZone$ Hand,Graveyard | AddKeyword$ Cycling:2")
                     .present);
    EXPECT_FALSE(grant("Mode$ Continuous | Affected$ Card.YouOwn | AffectedZone$ Graveyard | AddKeyword$ Cycling:2")
                     .present);
    // Granting Flashback to graveyard cards is read since PLAY-PERMISSIONS (#1111); other graveyard grants stay manual.
    EXPECT_FALSE(supportOf("Mode$ Continuous | Affected$ Card.YouOwn | AffectedZone$ Graveyard | AddKeyword$ Flashback")
                     .vetoReasons.contains("zone:Continuous.AffectedZone.Graveyard"));
    EXPECT_FALSE(supportOf("Mode$ Continuous | Affected$ Card.YouOwn | AffectedZone$ Hand | AddKeyword$ Cycling:2 | "
                           "Condition$ PlayerTurn")
                     .vetoReasons.isEmpty());
}
