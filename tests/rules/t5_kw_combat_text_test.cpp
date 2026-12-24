// KW-COMBAT-TEXT: sentence keywords with combat meaning (`MustBeBlockedBy <ValidCard>`, the
// `Prevent all ... damage ... CARDNAME.` forms, `Living Weapon`, `Umbra armor`) and the numbered combat
// families (`Annihilator`, `Bloodthirst`, `Bushido`, `Firebending`, `Soulshift`, `Toxic`).
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/keyword_grant.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/statics/static_checks.h>

using namespace rules;

namespace
{
KeywordSupport keywordOf(const char *line, const char *extra = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Creature Bear\nPT:2/2\nK:") +
                         QString::fromLatin1(line) + QLatin1Char('\n') + QString::fromLatin1(extra);
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return s.keywordLines.value(0);
}

bool parsed(const char *line, const char *extra = "")
{
    const KeywordSupport k = keywordOf(line, extra);
    return k.recognised && k.parsed && k.reasons.isEmpty();
}

QStringList continuousReasons(const char *line, const QMap<QString, QString> &svars = {})
{
    CardFace face;
    face.svars = svars;
    QStringList reasons;
    statics::checkContinuous(face, ScriptAbility::parse(QString::fromLatin1(line)), reasons);
    return reasons;
}

QStringList grantReasons(const char *keyword, const QMap<QString, QString> &svars = {})
{
    const QByteArray line = QByteArray("Mode$ Continuous | Affected$ Creature.YouCtrl | AddKeyword$ ") + keyword;
    return continuousReasons(line.constData(), svars);
}
} // namespace

// The `K:` forms: a shape the parser knows is reported as recognised and parsed, whatever the server does with the
// keyword's trigger afterwards.
TEST(KwCombatText, NumberedFamiliesAreRecognised)
{
    for (const char *line :
         {"Annihilator:2", "Bloodthirst:2", "Bloodthirst:3", "Bushido:1", "Firebending:2", "Soulshift:3", "Toxic:9"}) {
        EXPECT_TRUE(parsed(line)) << line;
    }
}

TEST(KwCombatText, BloodthirstXIsReadWithOrWithoutAnSvar)
{
    EXPECT_TRUE(parsed("Bloodthirst:X", "SVar:X:Count$CardCounters.P1P1\n"));
    // Bloodthirst X is the damage dealt to opponents this turn, so it needs no SVar (#3096).
    EXPECT_TRUE(parsed("Bloodthirst:X"));
}

TEST(KwCombatText, XOnAKeywordThatBecomesATriggerIsRefused)
{
    // Bushido (#2797) and Annihilator (#2808) with a number are turned into their triggers. X is left out, so nothing
    // would run it. No card prints either: Fumiko the Lowblood and Ulamog, the Defiler get theirs from a static.
    for (const char *family : {"Bushido", "Annihilator"}) {
        const QByteArray line = QByteArray(family) + ":X";
        const KeywordSupport k = keywordOf(line.constData(), "SVar:X:Count$CardCounters.P1P1\n");
        EXPECT_TRUE(k.recognised) << family;
        EXPECT_FALSE(k.parsed) << family;
        EXPECT_TRUE(k.reasons.contains(QStringLiteral("keyword:%1.amount").arg(QLatin1String(family))))
            << family << ": " << k.reasons.join(',').toStdString();
    }
}

TEST(KwCombatText, MalformedAmountsStayManualWithAReason)
{
    for (const char *line : {"Annihilator", "Annihilator:0", "Bloodthirst:two", "Toxic:0"}) {
        const KeywordSupport k = keywordOf(line);
        EXPECT_TRUE(k.recognised) << line;
        EXPECT_FALSE(k.parsed) << line;
        EXPECT_FALSE(k.reasons.isEmpty()) << line;
    }
}

TEST(KwCombatText, MustBeBlockedByReadsItsSelector)
{
    EXPECT_TRUE(parsed("MustBeBlockedBy Creature"));
    EXPECT_TRUE(parsed("MustBeBlockedBy Creature.Eldrazi"));
    // Dalek is not in this tree's subtype table yet, so the selector stays unknown (the card stays manual).
    const KeywordSupport dalek = keywordOf("MustBeBlockedBy Creature.Dalek");
    EXPECT_TRUE(dalek.recognised);
    EXPECT_TRUE(dalek.reasons.contains(QStringLiteral("keyword:MustBeBlockedBy.selector")))
        << dalek.reasons.join(',').toStdString();
    const KeywordSupport k = keywordOf("MustBeBlockedBy Creature.");
    EXPECT_TRUE(k.recognised);
    EXPECT_FALSE(k.parsed);
    EXPECT_TRUE(k.reasons.contains(QStringLiteral("keyword:MustBeBlockedBy.selector")))
        << k.reasons.join(',').toStdString();
}

TEST(KwCombatText, PreventAllDamageSentenceFormsAreRecognised)
{
    for (const char *line :
         {"Prevent all damage that would be dealt to CARDNAME.", "Prevent all damage that would be dealt by CARDNAME.",
          "Prevent all damage that would be dealt to and dealt by CARDNAME.",
          "Prevent all combat damage that would be dealt to CARDNAME.",
          "Prevent all combat damage that would be dealt by CARDNAME.",
          "Prevent all combat damage that would be dealt to and dealt by CARDNAME."}) {
        EXPECT_TRUE(parsed(line)) << line;
    }
    // A player-facing prevention is not a keyword a permanent carries.
    EXPECT_FALSE(keywordOf("Prevent all damage that would be dealt to you.").recognised);
}

TEST(KwCombatText, MarkerKeywordsAreRecognised)
{
    EXPECT_TRUE(parsed("Living Weapon"));
    EXPECT_TRUE(parsed("Umbra armor"));
}

// Forms the pack lists as already cleared by earlier merges: the parser keeps reading them.
TEST(KwCombatText, PreviouslyClearedFormsStayParsed)
{
    for (const char *line : {"Devoid", "Exploit", "Fabricate:1", "Landwalk:Island",
                             "Landwalk:Land.Artifact:artifact land", "Landwalk:Land.nonBasic:Nonbasic land"}) {
        EXPECT_TRUE(parsed(line)) << line;
    }
}

// A permanent's `AddKeyword$` may carry a keyword the server either reads (landwalk, toxic, ...) or only shows,
// exactly like the printed keyword; the trigger or static it stands for stays with the players.
TEST(KwCombatText, ContinuousGrantsCarryReadableCombatKeywords)
{
    for (const char *kw : {"Devoid", "Exploit", "Living Weapon", "Umbra armor", "Bushido:1", "Bloodthirst:2",
                           "Firebending:2", "Fabricate:1", "MustBeBlockedBy Creature.Eldrazi",
                           "Landwalk:Land.nonBasic:Nonbasic land", "Landwalk:Land.Artifact:artifact land"}) {
        const QStringList reasons = grantReasons(kw);
        EXPECT_TRUE(reasons.isEmpty()) << kw << ": " << reasons.join(',').toStdString();
    }
}

TEST(KwCombatText, ContinuousGrantReadsXFromTheFaceSVars)
{
    const QMap<QString, QString> svars{{QStringLiteral("X"), QStringLiteral("Count$CardCounters.P1P1")}};
    for (const char *kw : {"Annihilator:X", "Bushido:X"}) {
        const QStringList reasons = grantReasons(kw, svars);
        EXPECT_TRUE(reasons.isEmpty()) << kw << ": " << reasons.join(',').toStdString();
    }
    // Without the SVar the amount is unreadable and the grant stays manual.
    EXPECT_FALSE(grantReasons("Annihilator:X").isEmpty());
    EXPECT_FALSE(grantReasons("Bushido:X").isEmpty());
}

TEST(KwCombatText, ContinuousGrantStillRefusesAnUnreadableSelector)
{
    EXPECT_FALSE(grantReasons("MustBeBlockedBy Creature.").isEmpty());
}

// The static gate and the keyword walk that the server runs must agree: KeywordGrant::parse is what
// grantedKeywordsOf uses, so a form the gate accepts has to be supported there too.
TEST(KwCombatText, KeywordGrantCarriesTheSameFormsTheStaticDoes)
{
    const QMap<QString, QString> svars{{QStringLiteral("X"), QStringLiteral("Count$CardCounters.P1P1")}};
    for (const char *kw :
         {"Bushido:1", "Bloodthirst:2", "Firebending:2", "Fabricate:1", "MustBeBlockedBy Creature.Eldrazi",
          "Landwalk:Land.nonBasic:Nonbasic land", "Annihilator:X"}) {
        const QString line =
            QStringLiteral("Mode$ Continuous | Affected$ Creature.YouCtrl | AddKeyword$ ") + QString::fromLatin1(kw);
        const KeywordGrant g = KeywordGrant::parse(ScriptAbility::parse(line), svars, true);
        EXPECT_TRUE(g.supported()) << kw << ": " << g.unsupported.join(',').toStdString();
    }
    // Without the SVar, X is not an amount the game could read.
    EXPECT_FALSE(KeywordGrant::parse(ScriptAbility::parse(QStringLiteral(
                                         "Mode$ Continuous | Affected$ Creature.YouCtrl | AddKeyword$ Bushido:X")),
                                     {}, true)
                     .supported());
}

// server_combat.cpp skips a whole RemoveKeyword$ line when KeywordRemoval is unsupported.
TEST(KwCombatText, KeywordRemovalCarriesReadableParameterisedKeywords)
{
    const KeywordRemoval removal = KeywordRemoval::parse(ScriptAbility::parse(
        QStringLiteral("Mode$ Continuous | Affected$ Creature | RemoveKeyword$ Flying & Landwalk:Island")));
    EXPECT_TRUE(removal.supported()) << removal.unsupported.join(',').toStdString();
    EXPECT_EQ(removal.keywords, QStringList({"Flying", "Landwalk:Island"}));
    EXPECT_FALSE(KeywordRemoval::parse(ScriptAbility::parse(QStringLiteral("Mode$ Continuous | Affected$ Creature | "
                                                                           "RemoveKeyword$ Mobilize:X")))
                     .supported());
}

TEST(KwCombatText, ContinuousRemovalTakesAReadableParameterisedKeyword)
{
    // Mystic Decree: all creatures lose flying and islandwalk.
    const QStringList reasons =
        continuousReasons("Mode$ Continuous | Affected$ Creature | RemoveKeyword$ Flying & Landwalk:Island");
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(',').toStdString();
    // A keyword the keyword walk cannot carry still names itself.
    const QStringList refused = continuousReasons("Mode$ Continuous | Affected$ Creature | RemoveKeyword$ Mobilize:X");
    EXPECT_FALSE(refused.isEmpty());
}

// ISSUE-3154: "You may choose not to untap CARDNAME during your untap step." is recognised but flagged manual,
// while the six "Prevent all damage..." sentences remain fully accepted (no reasons).
TEST(KwCombatText, OptionalUntapSentenceIsManualButPreventAllDamageSentencesAreAccepted)
{
    // The optional-untap sentence is recognised but carries a manual reason.
    const KeywordSupport untap = keywordOf("You may choose not to untap CARDNAME during your untap step.");
    EXPECT_TRUE(untap.recognised);
    EXPECT_FALSE(untap.parsed);
    EXPECT_TRUE(untap.reasons.contains(
        QStringLiteral("keyword:You may choose not to untap CARDNAME during your untap step..manual")))
        << untap.reasons.join(',').toStdString();

    // All six "Prevent all damage..." sentences stay fully accepted (no reasons).
    for (const char *line :
         {"Prevent all damage that would be dealt to CARDNAME.", "Prevent all damage that would be dealt by CARDNAME.",
          "Prevent all damage that would be dealt to and dealt by CARDNAME.",
          "Prevent all combat damage that would be dealt to CARDNAME.",
          "Prevent all combat damage that would be dealt by CARDNAME.",
          "Prevent all combat damage that would be dealt to and dealt by CARDNAME."}) {
        const KeywordSupport k = keywordOf(line);
        EXPECT_TRUE(k.recognised) << line;
        EXPECT_TRUE(k.parsed) << line;
        EXPECT_TRUE(k.reasons.isEmpty()) << line << ": " << k.reasons.join(',').toStdString();
    }
}
