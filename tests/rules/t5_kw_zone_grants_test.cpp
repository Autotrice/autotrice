// ZONE-GRANT-INFO: a Continuous `AffectedZone$ Hand|Stack|Graveyard | AddKeyword$ <keyword>` is supported only for
// the keywords the server actually reads from the granted copy in that zone (Cycling / TypeCycling / Miracle /
// Foretell in hand, Convoke / Improvise / Delve / Affinity / Undaunted / Cascade / Storm / Lifelink / Deathtouch /
// Blitz on the stack, Flashback / Escape / Unearth / Harmonize / Jump-start / Retrace / Beam me up in a graveyard).
// Every other cost or cast keyword used to be carried as informational and silently did nothing; it is now refused
// with `zone-keyword:<family>` so the support badge tells the player to apply it by hand. Scripts are made-up cards.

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

TEST(T5KwZoneGrantsTest, UnreadCostKeywordsAreRefusedInEveryZone)
{
    for (const char *zone : {"Hand", "Stack", "Graveyard"}) {
        for (const char *keyword : {"Assist", "Dredge:2", "Emerge:4 U", "Evoke:2", "Freerunning:B B", "Ninjutsu:1 U B",
                                    "Offspring:2", "Rebound", "Warp:3", "Web-slinging:G W U", "Embalm:3 W"}) {
            const QString line = zoneLine(zone, keyword);
            const ZoneKeywordGrant g = ZoneKeywordGrant::parse(ScriptAbility::parse(line));
            const QString family = QString::fromLatin1(keyword).section(QLatin1Char(':'), 0, 0);
            EXPECT_FALSE(g.supported()) << zone << " " << keyword;
            EXPECT_TRUE(g.unsupported.contains(QStringLiteral("zone-keyword:") + family))
                << zone << " " << keyword << ": " << g.unsupported.join(',').toStdString();
            const QStringList veto = vetoOf(line);
            EXPECT_TRUE(veto.contains(QStringLiteral("zone-keyword:") + family))
                << zone << " " << keyword << ": " << veto.join(',').toStdString();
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

// The keywords a zone reader actually runs keep passing through their own readers, and only in the zones that read
// them.
TEST(T5KwZoneGrantsTest, TheZoneReadersStillRun)
{
    for (const auto &[zone, keyword] : {std::pair<const char *, const char *>{"Hand", "Cycling:R"},
                                        {"Hand", "TypeCycling:Plains:2"},
                                        {"Hand", "Miracle:2"},
                                        {"Hand", "Foretell"},
                                        {"Stack", "Convoke"},
                                        {"Stack", "Affinity:Artifact"},
                                        {"Stack", "Cascade"},
                                        {"Stack", "Storm"},
                                        {"Stack", "Lifelink"},
                                        {"Stack", "Deathtouch"},
                                        {"Stack", "Improvise"},
                                        {"Stack", "Delve"},
                                        {"Stack", "Undaunted"},
                                        {"Stack", "Blitz:2 R"},
                                        {"Graveyard", "Unearth:2 B"},
                                        {"Graveyard", "Escape:CardManaCost ExileFromGrave<3/Card.Other/other>"},
                                        {"Graveyard", "Flashback"},
                                        {"Graveyard", "Flashback:1 G"},
                                        {"Graveyard", "Harmonize"},
                                        {"Graveyard", "Jump-start"},
                                        {"Graveyard", "Retrace"},
                                        {"Graveyard", "Beam me up"}}) {
        const ZoneKeywordGrant g = grant(zone, keyword);
        EXPECT_TRUE(g.supported()) << zone << " " << keyword << ": " << g.unsupported.join(',').toStdString();
        const QStringList veto = vetoOf(zoneLine(zone, keyword));
        EXPECT_TRUE(veto.isEmpty()) << zone << " " << keyword << ": " << veto.join(',').toStdString();
    }
    // And a keyword read in one zone is refused in the other two.
    for (const auto &[zone, keyword] : {std::pair<const char *, const char *>{"Hand", "Cycling:R"},
                                        {"Stack", "Storm"},
                                        {"Stack", "Improvise"},
                                        {"Graveyard", "Flashback"},
                                        {"Graveyard", "Jump-start"}}) {
        const QString family = QString::fromLatin1(keyword).section(QLatin1Char(':'), 0, 0);
        for (const char *other : {"Hand", "Stack", "Graveyard"}) {
            if (QLatin1String(other) == QLatin1String(zone)) {
                continue;
            }
            const ZoneKeywordGrant g = grant(other, keyword);
            EXPECT_FALSE(g.supported()) << other << " " << keyword;
            EXPECT_TRUE(g.unsupported.contains(QStringLiteral("zone-keyword:") + family))
                << other << " " << keyword << ": " << g.unsupported.join(',').toStdString();
        }
    }
}

// A keyword a reader owns is still refused when its shape is one the reader cannot run.
TEST(T5KwZoneGrantsTest, AReaderKeywordWithABadShapeStaysManual)
{
    for (const auto &[zone, keyword] : {std::pair<const char *, const char *>{"Stack", "Convoke:extra"},
                                        {"Stack", "Affinity"},
                                        {"Graveyard", "Escape:1 R"},
                                        {"Graveyard", "Flashback:Sac<1/Creature>"},
                                        {"Graveyard", "Flashback:X R"},
                                        {"Hand", "Cycling:CardManaCost"}}) {
        const ZoneKeywordGrant g = ZoneKeywordGrant::parse(ScriptAbility::parse(zoneLine(zone, keyword)));
        EXPECT_FALSE(g.supported()) << zone << " " << keyword << ": " << g.unsupported.join(',').toStdString();
    }
}

// Families outside the read sets keep their own reason.
TEST(T5KwZoneGrantsTest, OtherKeywordsStillRefuse)
{
    for (const auto &[zone, keyword] : {std::pair<const char *, const char *>{"Hand", "Madness:ManaCost"},
                                        {"Hand", "Embalm:3 W"},
                                        {"Stack", "Flash"},
                                        {"Stack", "Rebound"},
                                        {"Stack", "Offspring:2"},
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

// A gate on a hand grant is still refused; the graveyard (#3756) and stack readers measure theirs.
TEST(T5KwZoneGrantsTest, GatesFollowTheZoneReaders)
{
    EXPECT_FALSE(grant("Hand", "Miracle:2 | Condition$ PlayerTurn").supported());
    EXPECT_TRUE(grant("Graveyard", "Flashback:2 R | Condition$ PlayerTurn").supported());
    EXPECT_TRUE(grant("Stack", "Improvise | Condition$ PlayerTurn").supported());
    EXPECT_TRUE(vetoOf(zoneLine("Stack", "Improvise | Condition$ PlayerTurn")).isEmpty());
}
