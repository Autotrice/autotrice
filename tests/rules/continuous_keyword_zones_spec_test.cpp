// D3: Continuous AddKeyword on AffectedZone$ Stack: Affinity:<Valid>, Cascade and Lifelink are read; Replicate and the
// Graveyard zone stay manual with a coverage reason. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/effects/effect_static.h>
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
    for (const char *keyword : {"Flashback", "Ninjutsu:1 U", "Deathtouch"}) {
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
    EXPECT_TRUE(vetoOf(stackLine("Lifelink & Replicate:1")).isEmpty());
    EXPECT_FALSE(vetoOf(stackLine("Lifelink & Flashback")).isEmpty());
}

TEST(ContinuousKeywordZonesSpecTest, CascadeOnTheStackIsRead)
{
    const ZoneKeywordGrant g = ZoneKeywordGrant::parse(ScriptAbility::parse(stackLine("Cascade")));
    EXPECT_TRUE(g.supported()) << g.unsupported.join(',').toStdString();
    EXPECT_TRUE(g.stack);
    EXPECT_TRUE(vetoOf(stackLine("Cascade")).isEmpty()) << vetoOf(stackLine("Cascade")).join(',').toStdString();
    EXPECT_TRUE(vetoOf(stackLine("Cascade & Affinity:Artifact")).isEmpty());
}

TEST(ContinuousKeywordZonesSpecTest, CascadeGrantorFaceCarriesTheTrigger)
{
    const QString text =
        QStringLiteral("Name:Test\nManaCost:2\nTypes:Enchantment\nS:") + stackLine("Cascade") + QLatin1Char('\n');
    const CardScript script = CardScript::parse(text);
    const CardFace &face = script.faces[0];
    EXPECT_TRUE(face.svars.contains(QString::fromLatin1(kStackCascadeTrigger)));
    EXPECT_EQ(face.svars.value(QString::fromLatin1(kStackCascadeRun)), QStringLiteral("DB$ Cascade"));
    EXPECT_TRUE(checkTriggerLine(face, effectTriggerLine(face.svars.value(QString::fromLatin1(kStackCascadeTrigger))))
                    .isEmpty());
    // A face with no Cascade grant gets nothing.
    const CardScript plainScript = CardScript::parse(QStringLiteral("Name:T\nManaCost:2\nTypes:Enchantment\nS:") +
                                                     stackLine("Convoke") + QLatin1Char('\n'));
    const CardFace &plain = plainScript.faces[0];
    EXPECT_FALSE(plain.svars.contains(QString::fromLatin1(kStackCascadeTrigger)));
}

TEST(ContinuousKeywordZonesSpecTest, CascadeBesideAnUnreadKeywordStaysManual)
{
    const QStringList veto = vetoOf(stackLine("Cascade & Ninjutsu:1 U"));
    EXPECT_TRUE(veto.contains(QStringLiteral("zone-keyword:Ninjutsu"))) << veto.join(',').toStdString();
}

TEST(ContinuousKeywordZonesSpecTest, AffinityMixedWithAnUnreadKeywordStaysManual)
{
    EXPECT_FALSE(vetoOf(stackLine("Affinity:Artifact & Ninjutsu:1")).isEmpty());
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
