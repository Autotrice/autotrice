// D3: Continuous AddKeyword on AffectedZone$ Stack: Affinity:<Valid> is read; Cascade, Replicate, Lifelink and the
// Graveyard zone stay manual with a coverage reason. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/keyword_grant.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/statics/static_checks.h>

using namespace rules;

namespace
{
QStringList vetoOf(const QString &staticLine)
{
    const QString text =
        QStringLiteral("Name:Test\nManaCost:2\nTypes:Enchantment\nS:") + staticLine + QLatin1Char('\n');
    return checkSupport(CardScript::parse(text).faces[0]).vetoReasons;
}

QString stackLine(const char *keyword)
{
    return QStringLiteral("Mode$ Continuous | Affected$ Card.YouCtrl | AffectedZone$ Stack | AddKeyword$ ") +
           QString::fromLatin1(keyword);
}
} // namespace

TEST(ContinuousKeywordZonesSpecTest, AffinityOnYourSpellsIsRead)
{
    const QString line = stackLine("Affinity:Artifact");
    const ZoneKeywordGrant g = ZoneKeywordGrant::parse(ScriptAbility::parse(line));
    EXPECT_TRUE(g.supported()) << g.unsupported.join(',').toStdString();
    EXPECT_TRUE(g.stack);
    EXPECT_EQ(g.keywords, QStringList({"Affinity:Artifact"}));
    EXPECT_TRUE(vetoOf(line).isEmpty()) << vetoOf(line).join(',').toStdString();
}

TEST(ContinuousKeywordZonesSpecTest, AffinityWithADescriptionIsRead)
{
    EXPECT_TRUE(vetoOf(stackLine("Affinity:Creature:creatures")).isEmpty());
}

TEST(ContinuousKeywordZonesSpecTest, AffinityBesideConvokeIsRead)
{
    EXPECT_TRUE(vetoOf(stackLine("Affinity:Artifact & Convoke")).isEmpty());
}

TEST(ContinuousKeywordZonesSpecTest, AffinityOnAnUnreadableSelectorStaysManual)
{
    const QStringList veto = vetoOf(stackLine("Affinity:Artifact | Condition$ SomeGate"));
    EXPECT_FALSE(veto.isEmpty());
}

TEST(ContinuousKeywordZonesSpecTest, OtherStackKeywordsStayManual)
{
    for (const char *keyword : {"Cascade", "Replicate:1 R"}) {
        const QStringList veto = vetoOf(stackLine(keyword));
        const QString name = QString::fromLatin1(keyword).section(QLatin1Char(':'), 0, 0);
        EXPECT_TRUE(veto.contains(QStringLiteral("zone-keyword:") + name))
            << keyword << ": " << veto.join(',').toStdString();
    }
}

TEST(ContinuousKeywordZonesSpecTest, LifelinkOnTheStackIsRead)
{
    const ZoneKeywordGrant g = ZoneKeywordGrant::parse(ScriptAbility::parse(stackLine("Lifelink")));
    EXPECT_TRUE(g.supported()) << g.unsupported.join(',').toStdString();
    EXPECT_TRUE(vetoOf(stackLine("Lifelink")).isEmpty());
    EXPECT_FALSE(vetoOf(stackLine("Lifelink & Cascade")).isEmpty());
}

TEST(ContinuousKeywordZonesSpecTest, AffinityMixedWithAnUnreadKeywordStaysManual)
{
    EXPECT_FALSE(vetoOf(stackLine("Affinity:Artifact & Cascade")).isEmpty());
}

TEST(ContinuousKeywordZonesSpecTest, GraveyardStaysManual)
{
    CardFace face;
    QStringList reasons;
    statics::checkContinuous(face,
                             ScriptAbility::parse(QStringLiteral("Mode$ Continuous | Affected$ Card.YouOwn | "
                                                                 "AffectedZone$ Graveyard | AddKeyword$ Flashback")),
                             reasons);
    EXPECT_TRUE(reasons.contains(QStringLiteral("zone:Continuous.AffectedZone.Graveyard")))
        << reasons.join(',').toStdString();
}
