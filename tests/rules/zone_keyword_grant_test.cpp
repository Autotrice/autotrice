// ZONE-KEYWORDS: `AffectedZone$ Hand | AddKeyword$ Cycling:<cost>` (and `Miracle:<cost>`) is supported; the cost
// keywords are carried as informational (t5_kw_zone_grants_test); other keywords stay manual.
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
    // Miracle:<cost> is read since KW-MIRACLE (miracle_spec_test) and TypeCycling by the hand reader
    // (continuous_effect_zone_test).
    for (const char *keyword : {"Madness:ManaCost", "Embalm:3 W"}) {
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
    // EffectZone$ Command is a host zone the walk reads (an emblem in the command zone grants to cards in hand).
    EXPECT_TRUE(grant("Mode$ Continuous | Affected$ Card | AffectedZone$ Hand | EffectZone$ Command | "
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

// GRANTED-INFO is gone: a zone grant of a keyword the server does not read in that zone used to pass as
// informational and silently did nothing. It is now refused by family so the support badge tells the player to apply
// it by hand.
TEST(ZoneKeywordGrant, UnreadInfoKeywordsRefuseInEveryZone)
{
    for (const char *zone : {"Stack", "Graveyard", "Hand"}) {
        for (const char *keyword :
             {"Replicate:1 R", "Replicate", "Demonstrate", "Conspire", "Casualty:2", "Split second",
              "Scavenge:CardManaCost", "Encore:3 R", "Ripple:4", "Prowl:1 B", "Mayhem:CardManaCost"}) {
            const QString line = QStringLiteral("Mode$ Continuous | Affected$ Card.YouOwn | AffectedZone$ ") +
                                 QString::fromLatin1(zone) + QStringLiteral(" | AddKeyword$ ") +
                                 QString::fromLatin1(keyword);
            const ZoneKeywordGrant g = ZoneKeywordGrant::parse(ScriptAbility::parse(line));
            const QString family = QString::fromLatin1(keyword).section(QLatin1Char(':'), 0, 0);
            EXPECT_FALSE(g.supported()) << zone << " " << keyword;
            EXPECT_TRUE(g.unsupported.contains(QStringLiteral("zone-keyword:") + family))
                << zone << " " << keyword << ": " << g.unsupported.join(',').toStdString();
            CardFace face;
            face.statics.append(ScriptAbility::parse(line));
            EXPECT_FALSE(checkSupport(face).vetoReasons.isEmpty()) << zone << " " << keyword;
        }
    }
    // Retrace and Beam me up are read only in a graveyard.
    for (const char *keyword : {"Retrace", "Beam me up"}) {
        for (const char *zone : {"Stack", "Hand"}) {
            const QString line = QStringLiteral("Mode$ Continuous | Affected$ Card.YouOwn | AffectedZone$ ") +
                                 QString::fromLatin1(zone) + QStringLiteral(" | AddKeyword$ ") +
                                 QString::fromLatin1(keyword);
            const ZoneKeywordGrant g = ZoneKeywordGrant::parse(ScriptAbility::parse(line));
            EXPECT_FALSE(g.supported()) << zone << " " << keyword;
            EXPECT_TRUE(g.unsupported.contains(QStringLiteral("zone-keyword:") + QString::fromLatin1(keyword)))
                << zone << " " << keyword;
        }
        const ZoneKeywordGrant grave = ZoneKeywordGrant::parse(ScriptAbility::parse(
            QStringLiteral("Mode$ Continuous | Affected$ Card.YouOwn | AffectedZone$ Graveyard | AddKeyword$ ") +
            QString::fromLatin1(keyword)));
        EXPECT_TRUE(grave.supported()) << keyword << ": " << grave.unsupported.join(',').toStdString();
    }
}

TEST(ZoneKeywordGrant, ForetellIsReadInHandOnly)
{
    // Dream Devourer (#2791): a card is foretold from the hand, for its mana cost reduced by {2}.
    const QString line = QStringLiteral("Mode$ Continuous | Affected$ Card.nonLand+YouOwn+withoutForetell | "
                                        "AffectedZone$ %1 | AddKeyword$ Foretell");
    const ZoneKeywordGrant hand = ZoneKeywordGrant::parse(ScriptAbility::parse(line.arg(QStringLiteral("Hand"))));
    EXPECT_TRUE(hand.supported()) << hand.unsupported.join(',').toStdString();
    EXPECT_EQ(hand.keywords, QStringList({"Foretell"}));
    for (const char *zone : {"Stack", "Graveyard"}) {
        const ZoneKeywordGrant g = ZoneKeywordGrant::parse(ScriptAbility::parse(line.arg(QString::fromLatin1(zone))));
        EXPECT_TRUE(g.unsupported.contains(QStringLiteral("zone-keyword:Foretell"))) << zone;
    }
}

TEST(ZoneKeywordGrant, KeywordsOutsideTheInfoSetStillRefuse)
{
    for (const char *zone : {"Stack", "Graveyard", "Hand"}) {
        for (const char *keyword : {"Madness:ManaCost", "Embalm:3 W"}) {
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

TEST(ZoneKeywordGrant, AStackGateIsReadWhileOtherKeysStillRefuse)
{
    // STACK-GATE: the stack reader measures the gate on every call; the other zones do not.
    EXPECT_TRUE(grant("Mode$ Continuous | Affected$ Card.YouOwn | AffectedZone$ Stack | AddKeyword$ Undaunted | "
                      "Condition$ PlayerTurn")
                    .supported());
    EXPECT_FALSE(grant("Mode$ Continuous | Affected$ Card.YouOwn | AffectedZone$ Hand | AddKeyword$ Casualty:2 | "
                       "AddPower$ 1")
                     .supported());
    // One refused keyword still refuses the line.
    EXPECT_FALSE(grant("Mode$ Continuous | Affected$ Card.YouOwn | AffectedZone$ Stack | AddKeyword$ Storm & Foretell")
                     .supported());
}
