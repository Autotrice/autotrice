// ZONE-GRANT-INFO: a Continuous `AffectedZone$ Hand|Stack|Graveyard | AddKeyword$ <cost keyword>` carries the
// keyword as informational, the same way a printed `K:` line of it is informational. The zone readers that do run a
// granted keyword (Cycling, TypeCycling, Miracle, Convoke, Affinity, Cascade, Lifelink, Unearth, Escape, Flashback)
// keep their own shape checks. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/keyword_grant.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/statics/static_checks.h>

using namespace rules;

namespace
{
QString zoneLine(const char *zone, const char *keyword)
{
    return QStringLiteral("Mode$ Continuous | Affected$ Card.YouOwn | AffectedZone$ %1 | AddKeyword$ %2")
        .arg(QString::fromLatin1(zone), QString::fromLatin1(keyword));
}

ZoneKeywordGrant grant(const char *zone, const char *keyword)
{
    return ZoneKeywordGrant::parse(ScriptAbility::parse(zoneLine(zone, keyword)));
}

QStringList vetoOf(const QString &staticLine)
{
    const QString text =
        QStringLiteral("Name:Test\nManaCost:2\nTypes:Enchantment\nS:") + staticLine + QLatin1Char('\n');
    return checkSupport(CardScript::parse(text).faces[0]).vetoReasons;
}

QStringList continuousReasons(const QString &staticLine)
{
    CardFace face;
    QStringList reasons;
    statics::checkContinuous(face, ScriptAbility::parse(staticLine), reasons);
    return reasons;
}
} // namespace

// Every cost/cast keyword the report lists is carried in each of the three zone readers, as written, with no
// `zone-keyword:` refusal and no generic AddKeyword/zone tag left behind.
TEST(T5KwZoneGrantsTest, CostKeywordsAreCarriedInEveryZone)
{
    for (const char *zone : {"Hand", "Stack", "Graveyard"}) {
        for (const char *keyword :
             {"Assist", "Beam me up", "Blitz:2 R", "Deathtouch", "Delve", "Dredge:2", "Emerge:4 U", "Evoke:2",
              "Flashback:2 R", "Freerunning:B B", "Improvise", "Miracle:2", "Ninjutsu:1 U B", "Offspring:2", "Rebound",
              "Storm", "Warp:3", "Web-slinging:G W U"}) {
            const QString line = zoneLine(zone, keyword);
            const ZoneKeywordGrant g = ZoneKeywordGrant::parse(ScriptAbility::parse(line));
            EXPECT_TRUE(g.supported()) << zone << " " << keyword << ": " << g.unsupported.join(',').toStdString();
            EXPECT_EQ(g.keywords, QStringList{QString::fromLatin1(keyword)}) << zone << " " << keyword;
            for (const QString &why : g.unsupported) {
                EXPECT_FALSE(why.startsWith(QLatin1String("zone-keyword:"))) << zone << " " << keyword;
            }
            const QStringList veto = vetoOf(line);
            EXPECT_TRUE(veto.isEmpty()) << zone << " " << keyword << ": " << veto.join(',').toStdString();
        }
    }
}

// A parameterised cost keeps its whole text: the readers that resolve it (a granted Flashback, the card's own mana
// cost substituted by the server) need the cost, not only the family name.
TEST(T5KwZoneGrantsTest, TheKeywordKeepsItsCost)
{
    const ZoneKeywordGrant g = grant("Graveyard", "Flashback:1 G");
    EXPECT_TRUE(g.supported()) << g.unsupported.join(',').toStdString();
    EXPECT_EQ(g.keywords, QStringList{QStringLiteral("Flashback:1 G")});
    EXPECT_TRUE(g.graveyard);
    EXPECT_FALSE(g.stack);
}

// The keywords a zone reader actually runs keep passing through their own readers.
TEST(T5KwZoneGrantsTest, TheZoneReadersStillRun)
{
    for (const auto &[zone, keyword] : {std::pair<const char *, const char *>{"Hand", "Cycling:R"},
                                        {"Hand", "TypeCycling:Plains:2"},
                                        {"Hand", "Miracle:2"},
                                        {"Stack", "Convoke"},
                                        {"Stack", "Affinity:Artifact"},
                                        {"Stack", "Cascade"},
                                        {"Stack", "Lifelink"},
                                        {"Graveyard", "Unearth:2 B"},
                                        {"Graveyard", "Escape:CardManaCost ExileFromGrave<3/Card.Other/other>"},
                                        {"Graveyard", "Flashback"}}) {
        const ZoneKeywordGrant g = grant(zone, keyword);
        EXPECT_TRUE(g.supported()) << zone << " " << keyword << ": " << g.unsupported.join(',').toStdString();
        const QStringList veto = vetoOf(zoneLine(zone, keyword));
        EXPECT_TRUE(veto.isEmpty()) << zone << " " << keyword << ": " << veto.join(',').toStdString();
    }
}

// A keyword a reader owns is still refused when its shape is one the reader cannot run: the informational rule is
// for keywords no reader on the line runs, not for a broken form of one it does.
TEST(T5KwZoneGrantsTest, AReaderKeywordWithABadShapeStaysManual)
{
    for (const auto &[zone, keyword] : {std::pair<const char *, const char *>{"Stack", "Convoke:extra"},
                                        {"Stack", "Affinity"},
                                        {"Graveyard", "Escape:1 R"},
                                        {"Hand", "Cycling:CardManaCost"}}) {
        const ZoneKeywordGrant g = ZoneKeywordGrant::parse(ScriptAbility::parse(zoneLine(zone, keyword)));
        EXPECT_FALSE(g.supported()) << zone << " " << keyword << ": " << g.unsupported.join(',').toStdString();
    }
}

// Families outside the informational set still keep their own reason: this slice widens the set, it does not drop it.
TEST(T5KwZoneGrantsTest, OtherKeywordsStillRefuse)
{
    for (const auto &[zone, keyword] : {std::pair<const char *, const char *>{"Hand", "Madness:ManaCost"},
                                        {"Hand", "Embalm:3 W"},
                                        {"Stack", "Flash"},
                                        {"Graveyard", "Embalm:3 W"}}) {
        const QString line = zoneLine(zone, keyword);
        const ZoneKeywordGrant g = ZoneKeywordGrant::parse(ScriptAbility::parse(line));
        EXPECT_FALSE(g.supported()) << zone << " " << keyword;
        const QString name = QString::fromLatin1(keyword).section(QLatin1Char(':'), 0, 0);
        EXPECT_TRUE(continuousReasons(line).contains(QStringLiteral("zone-keyword:") + name))
            << zone << " " << keyword << ": " << continuousReasons(line).join(',').toStdString();
    }
}

// One refused keyword still refuses the line, and the reason names only that keyword.
TEST(T5KwZoneGrantsTest, AMixedLineNamesOnlyTheRefusedKeyword)
{
    const QString line = QStringLiteral("%1 & %2").arg(zoneLine("Stack", "Improvise"), QStringLiteral("Foretell"));
    const ZoneKeywordGrant g = ZoneKeywordGrant::parse(ScriptAbility::parse(line));
    EXPECT_FALSE(g.supported());
    EXPECT_TRUE(g.unsupported.contains(QStringLiteral("zone-keyword:Foretell")))
        << g.unsupported.join(',').toStdString();
    EXPECT_FALSE(g.unsupported.contains(QStringLiteral("zone-keyword:Improvise")))
        << g.unsupported.join(',').toStdString();
}

// A gate on a hand or graveyard grant is still refused (only the stack reader measures it); the stack one is read.
TEST(T5KwZoneGrantsTest, GatesFollowTheZoneReaders)
{
    EXPECT_FALSE(grant("Hand", "Miracle:2 | Condition$ PlayerTurn").supported());
    EXPECT_FALSE(grant("Graveyard", "Flashback:2 R | Condition$ PlayerTurn").supported());
    EXPECT_TRUE(grant("Stack", "Improvise | Condition$ PlayerTurn").supported());
    EXPECT_TRUE(vetoOf(zoneLine("Stack", "Improvise | Condition$ PlayerTurn")).isEmpty());
}
