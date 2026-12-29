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
    for (const char *keyword : {"Foretell", "Embalm:3 W"}) {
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
    // A stack keyword the server does not read is refused by name (it used to pass as informational).
    const QStringList replicate = vetoOf(stackLine("Lifelink & Replicate:1"));
    EXPECT_TRUE(replicate.contains(QStringLiteral("zone-keyword:Replicate"))) << replicate.join(',').toStdString();
    EXPECT_FALSE(vetoOf(stackLine("Lifelink & Foretell")).isEmpty());
}

TEST(ContinuousKeywordZonesSpecTest, StormOnTheStackIsReadAndCarriesTheCastTrigger)
{
    const QString line = stackLine("Storm");
    const ZoneKeywordGrant g = ZoneKeywordGrant::parse(ScriptAbility::parse(line));
    EXPECT_TRUE(g.supported()) << g.unsupported.join(',').toStdString();
    EXPECT_TRUE(g.stack);
    EXPECT_TRUE(vetoOf(line).isEmpty()) << vetoOf(line).join(',').toStdString();
    const QString text = QStringLiteral("Name:Test\nManaCost:2\nTypes:Enchantment\nS:") + line + QLatin1Char('\n');
    const CardFace face = CardScript::parse(text).faces[0];
    EXPECT_TRUE(face.svars.contains(QString::fromLatin1(kStackStormTrigger)));
    EXPECT_TRUE(face.svars.contains(QString::fromLatin1(kStackStormRun)));
    EXPECT_TRUE(
        checkTriggerLine(face, effectTriggerLine(face.svars.value(QString::fromLatin1(kStackStormTrigger)))).isEmpty());
    const QString plainText =
        QStringLiteral("Name:Test\nManaCost:2\nTypes:Enchantment\nS:") + stackLine("Convoke") + QLatin1Char('\n');
    EXPECT_FALSE(CardScript::parse(plainText).faces[0].svars.contains(QString::fromLatin1(kStackStormTrigger)));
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
    const QStringList veto = vetoOf(stackLine("Cascade & Foretell"));
    EXPECT_TRUE(veto.contains(QStringLiteral("zone-keyword:Foretell"))) << veto.join(',').toStdString();
}

TEST(ContinuousKeywordZonesSpecTest, AffinityMixedWithAnUnreadKeywordStaysManual)
{
    EXPECT_FALSE(vetoOf(stackLine("Affinity:Artifact & Foretell")).isEmpty());
}

TEST(ContinuousKeywordZonesSpecTest, GraveyardKeywordRefusalIsAttributedToTheKeyword)
{
    CardFace face;
    QStringList reasons;
    statics::checkContinuous(face,
                             ScriptAbility::parse(QStringLiteral("Mode$ Continuous | Affected$ Card.YouOwn | "
                                                                 "AffectedZone$ Graveyard | AddKeyword$ Embalm:3 W")),
                             reasons);
    // The graveyard keyword reader owns the zone: its unread keyword is the reason, not a second zone tag.
    EXPECT_TRUE(reasons.contains(QStringLiteral("zone-keyword:Embalm"))) << reasons.join(',').toStdString();
    EXPECT_FALSE(reasons.contains(QStringLiteral("zone:Continuous.AffectedZone.Graveyard")))
        << reasons.join(',').toStdString();
}

// R2a2: Continuous AddKeyword on AffectedDefined$ Self / Enchanted / Equipped. A keyword the server reads is granted
// with no reason; one it cannot run is refused by its own `keyword:` reason, not by the generic AffectedDefined /
// AddKeyword tags.
namespace
{
QString definedLine(const char *defined, const char *keyword, const char *extra = "")
{
    return QStringLiteral("Mode$ Continuous | AffectedDefined$ ") + QString::fromLatin1(defined) +
           QStringLiteral(" | Affected$ Creature | ") + QString::fromLatin1(extra) + QStringLiteral("AddKeyword$ ") +
           QString::fromLatin1(keyword);
}
} // namespace

TEST(ContinuousKeywordZonesSpecTest, DefinedFormsGrantReadableKeywords)
{
    for (const char *defined : {"Self", "Enchanted", "Equipped"}) {
        for (const char *keyword :
             {"Flying", "First Strike & Menace", "Protection from red", "Landwalk:Swamp",
              "Landwalk:Land.nonBasic:Nonbasic land", "MustBeBlockedBy Creature", "Cumulative upkeep:1",
              "Prevent all combat damage that would be dealt to CARDNAME."}) {
            const QStringList veto = vetoOf(definedLine(defined, keyword));
            EXPECT_TRUE(veto.isEmpty()) << defined << " " << keyword << ": " << veto.join(',').toStdString();
        }
        const QStringList withPt = vetoOf(definedLine(defined, "Flying", "AddPower$ 2 | AddToughness$ 2 | "));
        EXPECT_TRUE(withPt.isEmpty()) << defined << ": " << withPt.join(',').toStdString();
    }
}

TEST(ContinuousKeywordZonesSpecTest, DefinedFormsRefuseUnreadableKeywordsByName)
{
    for (const char *defined : {"Self", "Enchanted", "Equipped"}) {
        for (const char *keyword : {"Bushido:X", "Mobilize:X", "Cumulative upkeep:Bogus$ 1"}) {
            const QStringList veto = vetoOf(definedLine(defined, keyword));
            EXPECT_TRUE(veto.contains(QStringLiteral("keyword:") + QString::fromLatin1(keyword)))
                << defined << " " << keyword << ": " << veto.join(',').toStdString();
            EXPECT_FALSE(veto.contains(QStringLiteral("static-param:Continuous.AffectedDefined")))
                << defined << " " << keyword << ": " << veto.join(',').toStdString();
            EXPECT_FALSE(veto.contains(QStringLiteral("static-param:Continuous.AddKeyword")))
                << defined << " " << keyword << ": " << veto.join(',').toStdString();
        }
    }
}

TEST(ContinuousKeywordZonesSpecTest, DefinedFormOnAnUnreadableSelectorStillRefuses)
{
    const QStringList veto =
        vetoOf(QStringLiteral("Mode$ Continuous | AffectedDefined$ Remembered | AddKeyword$ Flying"));
    EXPECT_FALSE(veto.isEmpty());
    EXPECT_TRUE(vetoOf(definedLine("Self", "Flying", "Condition$ SomeGate | ")).size() > 0);
}
