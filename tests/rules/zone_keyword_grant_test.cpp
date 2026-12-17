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
    const ZoneKeywordGrant g =
        grant("Mode$ Continuous | Affected$ Land.YouOwn | AffectedZone$ Hand | "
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
        const QString name =
            QString::fromLatin1(keyword).section(QLatin1Char(':'), 0, 0).section(QLatin1Char(' '), 0, 0);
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
    EXPECT_FALSE(
        grant("Mode$ Continuous | Affected$ Card.YouOwn | AffectedZone$ Hand | AddKeyword$ Cycling:CardManaCost")
            .supported());
    EXPECT_FALSE(
        grant("Mode$ Continuous | Affected$ Card.YouOwn | AffectedZone$ Hand,Graveyard | AddKeyword$ Cycling:2")
            .present);
    EXPECT_FALSE(grant("Mode$ Continuous | Affected$ Card.YouOwn | AffectedZone$ Graveyard | AddKeyword$ Cycling:2")
                     .supported());
    // Granting Flashback to graveyard cards is read since PLAY-PERMISSIONS (#1111); other graveyard grants stay manual.
    EXPECT_FALSE(supportOf("Mode$ Continuous | Affected$ Card.YouOwn | AffectedZone$ Graveyard | AddKeyword$ Flashback")
                     .vetoReasons.contains("zone:Continuous.AffectedZone.Graveyard"));
    EXPECT_FALSE(supportOf("Mode$ Continuous | Affected$ Card.YouOwn | AffectedZone$ Hand | AddKeyword$ Cycling:2 | "
                           "Condition$ PlayerTurn")
                     .vetoReasons.isEmpty());
}

// GRANTED-INFO: the listed keywords pass in all three zones like their printed K: lines; others still refuse.
TEST(ZoneKeywordGrant, GrantedInfoKeywordsPassInEveryZone)
{
    for (const char *zone : {"Stack", "Graveyard", "Hand"}) {
        for (const char *keyword :
             {"Replicate:1 R", "Replicate", "Demonstrate", "Conspire", "Casualty:2", "Split second", "Improvise",
              "Scavenge:CardManaCost", "Encore:3 R", "Retrace", "Rebound", "Storm", "Ripple:4", "Prowl:1 B", "Delve",
              "Dredge:2", "Mayhem:CardManaCost"}) {
            const QString line = QStringLiteral("Mode$ Continuous | Affected$ Card.YouOwn | AffectedZone$ ") +
                                 QString::fromLatin1(zone) + QStringLiteral(" | AddKeyword$ ") +
                                 QString::fromLatin1(keyword);
            const ZoneKeywordGrant g = ZoneKeywordGrant::parse(ScriptAbility::parse(line));
            EXPECT_TRUE(g.supported()) << zone << " " << keyword << ": " << g.unsupported.join(',').toStdString();
            CardFace face;
            face.statics.append(ScriptAbility::parse(line));
            EXPECT_TRUE(checkSupport(face).vetoReasons.isEmpty()) << zone << " " << keyword;
        }
    }
}

TEST(ZoneKeywordGrant, KeywordsOutsideTheInfoSetStillRefuse)
{
    for (const char *zone : {"Stack", "Graveyard", "Hand"}) {
        for (const char *keyword : {"Flashback:2 R", "Ninjutsu:1 U", "Foretell", "Blitz:2 R", "Evoke:2", "Deathtouch",
                                    "Embalm:3 W", "Warp:3"}) {
            const QString line = QStringLiteral("Mode$ Continuous | Affected$ Card.YouOwn | AffectedZone$ ") +
                                 QString::fromLatin1(zone) + QStringLiteral(" | AddKeyword$ ") +
                                 QString::fromLatin1(keyword);
            const ZoneKeywordGrant g = ZoneKeywordGrant::parse(ScriptAbility::parse(line));
            EXPECT_FALSE(g.supported()) << zone << " " << keyword;
            EXPECT_TRUE(g.unsupported.contains(QStringLiteral("zone-keyword:") +
                                               QString::fromLatin1(keyword).section(QLatin1Char(':'), 0, 0)))
                << zone << " " << keyword;
        }
    }
}

TEST(ZoneKeywordGrant, InfoKeywordWithAGateOrExtraParamStaysManual)
{
    EXPECT_FALSE(grant("Mode$ Continuous | Affected$ Card.YouOwn | AffectedZone$ Stack | AddKeyword$ Storm | "
                       "Condition$ PlayerTurn")
                     .supported());
    EXPECT_FALSE(grant("Mode$ Continuous | Affected$ Card.YouOwn | AffectedZone$ Hand | AddKeyword$ Delve | "
                       "AddPower$ 1")
                     .supported());
    // One refused keyword still refuses the line.
    EXPECT_FALSE(
        grant("Mode$ Continuous | Affected$ Card.YouOwn | AffectedZone$ Stack | AddKeyword$ Storm & Ninjutsu:1")
            .supported());
}
