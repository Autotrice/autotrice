// KW-COST-FORMS / GRANTED-KW-MANUAL: a cost-bearing keyword a static grants - Equip, Crew, Saddle, Outlast, Morph,
// Disguise, Mobilize - is read by the shape parser its printed `K:` line uses, but the server does not run the
// mechanic from a battlefield static's granted copy. The line now reports `granted-kw-manual:<family>` so the support
// badge tells the player to apply it by hand. Ward and a Cumulative upkeep that CardScript::parse turns into an
// AddTrigger$ grant stay automated. Scripts are made-up cards shaped like the Forge corpus.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
CardFace faceOf(const QString &body)
{
    return CardScript::parse(QStringLiteral("Name:Test Lord\nManaCost:2\nTypes:Artifact\n") + body).faces.value(0);
}

QStringList staticReasons(const QString &body)
{
    const CardFace face = faceOf(body);
    QStringList reasons = checkStaticLine(face, face.statics.value(0));
    for (const QString &why : checkSupport(face).manualReasons) {
        if (!reasons.contains(why)) {
            reasons.append(why);
        }
    }
    return reasons;
}

QStringList keywordReasons(const QString &keyword, const QString &extra = {})
{
    return staticReasons(
        QStringLiteral("S:Mode$ Continuous | Affected$ Creature | AddKeyword$ %1 | Description$ Test\n").arg(keyword) +
        extra);
}

bool grantRead(const QString &keyword, const QString &extra = {})
{
    return keywordReasons(keyword, extra).isEmpty();
}

bool manualFamily(const QString &keyword, const QString &family, const QString &extra = {})
{
    const QStringList reasons = keywordReasons(keyword, extra);
    return reasons.contains(QStringLiteral("granted-kw-manual:") + family) &&
           !reasons.contains(QStringLiteral("keyword:") + keyword);
}
} // namespace

TEST(T6KwCostForms, AGrantedEquipShapeIsReadAndReportedManual)
{
    for (const char *kw :
         {"Equip:0", "Equip:1", "Equip:2", "Equip:3", "Equip:1 R", "Equip:0:Creature.YouCtrl+Knight:Knight",
          "Equip:1:Creature.Pirate+YouCtrl:Pirate", "Equip:X:::XAlternative$ Number$ConvertedManaCost",
          // The named (flavour) third field is not a selector, and the non-mana costs are paid by hand.
          "Equip:1:Flavor Murasame", "Equip:4:Flavor Lightbringer and Hero's Shield", "Equip:PayLife<3>",
          "Equip:Sac<1/Creature>", "Equip:Discard<1/Card>", "Equip:PayEnergy<2>"}) {
        EXPECT_TRUE(manualFamily(QString::fromUtf8(kw), QStringLiteral("Equip"))) << kw;
    }
}

TEST(T6KwCostForms, AGrantedEquipXIsReadWhenTheFaceDefinesX)
{
    EXPECT_TRUE(manualFamily(QStringLiteral("Equip:X"), QStringLiteral("Equip"),
                             QStringLiteral("SVar:X:Count$Valid Equipment.YouCtrl\n")));
    const QStringList unreadable = keywordReasons(QStringLiteral("Equip:X"));
    EXPECT_TRUE(unreadable.contains(QStringLiteral("keyword:Equip:X"))) << unreadable.join(',').toStdString();
}

TEST(T6KwCostForms, AGrantedEquipReduceCostNeedsAReadableAmount)
{
    EXPECT_TRUE(manualFamily(QStringLiteral("Equip:3:::ReduceCost$ Y"), QStringLiteral("Equip"),
                             QStringLiteral("SVar:Y:Count$Valid Equipment.YouCtrl+Other\n")));
    const QStringList unreadable = keywordReasons(QStringLiteral("Equip:3:::ReduceCost$ Y"));
    EXPECT_TRUE(unreadable.contains(QStringLiteral("keyword:Equip:3:::ReduceCost$ Y")))
        << unreadable.join(',').toStdString();
}

TEST(T6KwCostForms, AGrantedCrewSaddleAndOutlastShapeIsReadAndReportedManual)
{
    for (const char *kw : {"Crew:1", "Crew:2", "Crew:5", "Crew:1:ActivationLimit$ 1", "Saddle:2", "Outlast:2",
                           "Outlast:GW", "Outlast:1 W", "Outlast:PayLife<2>"}) {
        const QString family = QString::fromUtf8(kw).section(QLatin1Char(':'), 0, 0);
        EXPECT_TRUE(manualFamily(QString::fromUtf8(kw), family)) << kw;
    }
}

TEST(T6KwCostForms, AGrantedCrewAndSaddleXNeedADefinedX)
{
    EXPECT_TRUE(manualFamily(QStringLiteral("Crew:X"), QStringLiteral("Crew"),
                             QStringLiteral("SVar:X:Count$Valid Creature.YouCtrl\n")));
    EXPECT_TRUE(manualFamily(QStringLiteral("Saddle:X"), QStringLiteral("Saddle"),
                             QStringLiteral("SVar:X:Count$Valid Creature.YouCtrl\n")));
    EXPECT_FALSE(grantRead(QStringLiteral("Crew:X")));
    EXPECT_FALSE(grantRead(QStringLiteral("Saddle:X")));
}

TEST(T6KwCostForms, AGrantedCumulativeUpkeepIsRead)
{
    // The script parser turns the grant into a grant of the upkeep trigger, as it does for a printed `K:` line.
    for (const char *kw : {"Cumulative upkeep:1", "Cumulative upkeep:U", "Cumulative upkeep:PayLife<1>:Pay 1 life.",
                           "Cumulative upkeep:PayLife<2>:Pay 2 life."}) {
        EXPECT_TRUE(grantRead(QString::fromUtf8(kw))) << kw;
    }
    // A cost it can't turn into the trigger, or an X nothing defines, stays manual.
    for (const char *kw : {"Cumulative upkeep:Bogus$ 1", "Cumulative upkeep:X"}) {
        EXPECT_FALSE(grantRead(QString::fromUtf8(kw))) << kw;
    }
}

TEST(T6KwCostForms, AGrantedWardReadsNonManaCosts)
{
    for (const char *kw : {"Ward:2", "Ward:PayLife<2>", "Ward:Sac<1/Permanent>", "Ward:Discard<1/Card>"}) {
        EXPECT_TRUE(grantRead(QString::fromUtf8(kw))) << kw;
    }
}

TEST(T6KwCostForms, AGrantedMobilizeXIsReadWhenXIsDefined)
{
    EXPECT_TRUE(manualFamily(QStringLiteral("Mobilize:X"), QStringLiteral("Mobilize"),
                             QStringLiteral("SVar:X:Count$CardPower\n")));
    EXPECT_FALSE(grantRead(QStringLiteral("Mobilize:X")));
}

TEST(T6KwCostForms, AGrantedMorphOrDisguiseCardManaCostIsReportedManual)
{
    // Disguise Agent: the granted card's own mana cost is known when the keyword is applied, so the shape reads like
    // a printed `K:Disguise:CardManaCost`; turning the card face up stays with the players (the old reason).
    for (const char *kw : {"Morph:CardManaCost", "Megamorph:CardManaCost", "Disguise:CardManaCost"}) {
        const QString family = QString::fromUtf8(kw).section(QLatin1Char(':'), 0, 0);
        EXPECT_TRUE(manualFamily(QString::fromUtf8(kw), family)) << kw;
    }
    const QStringList reasons =
        staticReasons(QStringLiteral("S:Mode$ Continuous | Affected$ Card.YouOwn+IsCommander | AffectedZone$ All | "
                                     "AddKeyword$ Disguise:CardManaCost | Description$ Test\n"));
    EXPECT_TRUE(reasons.contains(QStringLiteral("granted-kw-manual:Disguise"))) << reasons.join(',').toStdString();
}

TEST(T6KwCostForms, AGrantedKeywordOnAnEnchantedCreatureIsRead)
{
    // The grant names the enchanted creature (an Aura shaped like Mana Chains).
    const QStringList reasons =
        staticReasons(QStringLiteral("S:Mode$ Continuous | AffectedDefined$ Enchanted | Affected$ Creature | "
                                     "AddKeyword$ Outlast:2 | Description$ Test\n"));
    EXPECT_TRUE(reasons.contains(QStringLiteral("granted-kw-manual:Outlast"))) << reasons.join(',').toStdString();
    // Mana Chains itself grants Cumulative upkeep.
    const QStringList manaChains =
        staticReasons(QStringLiteral("S:Mode$ Continuous | AffectedDefined$ Enchanted | Affected$ Creature | "
                                     "AddKeyword$ Cumulative upkeep:1 | Description$ Test\n"));
    EXPECT_TRUE(manaChains.isEmpty()) << manaChains.join(',').toStdString();
    // A keyword whose amount can't be read stays manual there too.
    const QStringList unreadable =
        staticReasons(QStringLiteral("S:Mode$ Continuous | AffectedDefined$ Enchanted | Affected$ Creature | "
                                     "AddKeyword$ Mobilize:X | Description$ Test\n"));
    EXPECT_FALSE(unreadable.isEmpty());
}

TEST(T6KwCostForms, MalformedGrantedCostKeywordsStayManual)
{
    for (const char *kw :
         {"Equip:X", "Crew:X", "Saddle:X", "Mobilize:X", "Ward:", "Outlast:", "Cumulative upkeep:", "Equip:notacost"}) {
        EXPECT_FALSE(grantRead(QString::fromUtf8(kw))) << kw;
    }
}
