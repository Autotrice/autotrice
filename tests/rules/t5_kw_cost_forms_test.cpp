// KW-COST-FORMS: the cost-bearing keyword lines read by checkKeywords - Equip (selector, flavour, non-mana cost,
// ReduceCost, XAlternative), Crew X, Saddle X, Outlast, Cumulative upkeep non-mana, Ward non-mana, Morph/Disguise/
// Megamorph non-mana and Mobilize X. A `K:` line is reported only (KCOV): reading its shape does not automate the
// mechanic behind it. Scripts are made-up cards shaped like the Forge corpus.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
CardScript parse(const char *keywords, const char *extra = "")
{
    return CardScript::parse(QStringLiteral("Name:Test Relic\nManaCost:2 U\nTypes:Artifact Equipment\n") +
                             QString::fromLatin1(keywords) + QLatin1Char('\n') + QString::fromLatin1(extra));
}

KeywordSupport keyword(const char *keywords, const char *extra = "")
{
    const FaceSupport support = checkSupport(parse(keywords, extra).faces[0]);
    return support.keywordLines.value(0);
}
} // namespace

TEST(KwCostForms, EquipReadsEveryCostAndSelector)
{
    for (const char *kw :
         {"K:Equip:0", "K:Equip:1", "K:Equip:2", "K:Equip:3", "K:Equip:1 R", "K:Equip:0:Creature.YouCtrl+Knight:Knight",
          "K:Equip:1:Creature.Pirate+YouCtrl:Pirate", "K:Equip:W:Creature.Soldier+YouCtrl:Soldier"}) {
        const KeywordSupport k = keyword(kw);
        EXPECT_TRUE(k.recognised) << kw;
        EXPECT_TRUE(k.parsed) << kw << ": " << k.reasons.join(",").toStdString();
    }
}

TEST(KwCostForms, EquipFlavourNameIsNotASelector)
{
    for (const char *kw : {"K:Equip:1:Flavor Murasame", "K:Equip:4:Flavor Lightbringer and Hero's Shield",
                           "K:Equip:5:Flavor Gae Bolg"}) {
        const KeywordSupport k = keyword(kw);
        EXPECT_TRUE(k.parsed) << kw << ": " << k.reasons.join(",").toStdString();
    }
}

TEST(KwCostForms, EquipReadsNonManaCosts)
{
    // The equip ability is offered and the cost is paid by hand; the line itself is understood.
    for (const char *kw :
         {"K:Equip:PayLife<3>", "K:Equip:Sac<1/Creature>", "K:Equip:Discard<1/Card>", "K:Equip:SubCounter<1/CHARGE>",
          "K:Equip:PayEnergy<2>",
          "K:Equip:Sac<1/Permanent.Other+nonLand/another nonland permanent>::ActivationLimit$ 1:Activate "
          "only once each turn"}) {
        const KeywordSupport k = keyword(kw);
        EXPECT_TRUE(k.recognised) << kw;
        EXPECT_TRUE(k.parsed) << kw << ": " << k.reasons.join(",").toStdString();
    }
}

TEST(KwCostForms, EquipReduceCostNeedsAReadableAmount)
{
    const KeywordSupport read =
        keyword("K:Equip:3:::ReduceCost$ Y:This ability costs {1} less", "SVar:Y:Count$Valid Equipment.YouCtrl+Other");
    EXPECT_TRUE(read.parsed) << read.reasons.join(",").toStdString();

    const KeywordSupport unread = keyword("K:Equip:3:::ReduceCost$ Y:This ability costs {1} less");
    EXPECT_TRUE(unread.reasons.contains(QStringLiteral("keyword:Equip.reducecost")))
        << unread.reasons.join(",").toStdString();
}

TEST(KwCostForms, EquipXIsReadWhenTheLineSaysWhatXIs)
{
    const KeywordSupport alternative = keyword("K:Equip:X:::XAlternative$ Number$ConvertedManaCost");
    EXPECT_TRUE(alternative.parsed) << alternative.reasons.join(",").toStdString();

    const KeywordSupport defined = keyword("K:Equip:X", "SVar:X:Count$Valid Equipment.YouCtrl");
    EXPECT_TRUE(defined.parsed) << defined.reasons.join(",").toStdString();

    const KeywordSupport unread = keyword("K:Equip:X");
    EXPECT_TRUE(unread.reasons.contains(QStringLiteral("keyword:Equip.cost")))
        << unread.reasons.join(",").toStdString();
}

TEST(KwCostForms, CrewAndSaddleReadTheirPower)
{
    for (const char *kw : {"K:Crew:1", "K:Crew:2", "K:Crew:5", "K:Crew:1:ActivationLimit$ 1", "K:Saddle:2"}) {
        const KeywordSupport k = keyword(kw);
        EXPECT_TRUE(k.recognised) << kw;
        EXPECT_TRUE(k.parsed) << kw << ": " << k.reasons.join(",").toStdString();
    }
}

TEST(KwCostForms, CrewAndSaddleXNeedADefinedX)
{
    const KeywordSupport crew = keyword("K:Crew:X", "SVar:X:Count$Valid Creature.YouCtrl");
    EXPECT_TRUE(crew.parsed) << crew.reasons.join(",").toStdString();

    const KeywordSupport saddle = keyword("K:Saddle:X", "SVar:X:Count$Valid Creature.YouCtrl");
    EXPECT_TRUE(saddle.parsed) << saddle.reasons.join(",").toStdString();

    EXPECT_TRUE(keyword("K:Crew:X").reasons.contains(QStringLiteral("keyword:Crew.power")));
    EXPECT_TRUE(keyword("K:Saddle:X").reasons.contains(QStringLiteral("keyword:Saddle.power")));
}

TEST(KwCostForms, OutlastReadsItsCost)
{
    for (const char *kw : {"K:Outlast:2", "K:Outlast:GW", "K:Outlast:1 W", "K:Outlast:PayLife<2>"}) {
        const KeywordSupport k = keyword(kw);
        EXPECT_TRUE(k.recognised) << kw;
        EXPECT_TRUE(k.parsed) << kw << ": " << k.reasons.join(",").toStdString();
    }
    EXPECT_TRUE(keyword("K:Outlast:").reasons.contains(QStringLiteral("keyword:Outlast.cost")));
}

TEST(KwCostForms, CumulativeUpkeepNonManaIsStillRead)
{
    for (const char *kw : {"K:Cumulative upkeep:1", "K:Cumulative upkeep:PayLife<1>:Pay 1 life.",
                           "K:Cumulative upkeep:PayLife<2>:Pay 2 life."}) {
        const KeywordSupport k = keyword(kw);
        EXPECT_TRUE(k.recognised) << kw;
        EXPECT_TRUE(k.parsed) << kw << ": " << k.reasons.join(",").toStdString();
    }
}

TEST(KwCostForms, WardReadsNonManaCosts)
{
    for (const char *kw :
         {"K:Ward:2", "K:Ward:PayLife<2>", "K:Ward:Sac<1/Permanent>", "K:Ward:Discard<1/Card>", "K:Ward:2 PayLife<2>",
          "K:Ward:Sac<1/Artifact.Legendary;Creature.Legendary/legendary artifact or "
          "legendary creature>",
          "K:Ward:Waterbend<4>", "K:Ward:Discard<1/Card>:2"}) {
        const KeywordSupport k = keyword(kw);
        EXPECT_TRUE(k.recognised) << kw;
        EXPECT_TRUE(k.parsed) << kw << ": " << k.reasons.join(",").toStdString();
    }
    EXPECT_TRUE(keyword("K:Ward:").reasons.contains(QStringLiteral("keyword:Ward.cost")));
}

TEST(KwCostForms, MorphAndDisguiseReadNonManaCosts)
{
    for (const char *kw :
         {"K:Morph:2 U", "K:Megamorph:4 W", "K:Morph:Reveal<1/Card.Red/red>", "K:Morph:Discard<1/Card>",
          "K:Morph:Return<2/Island>", "K:Morph:Sac<1/Creature.Other/another creature>", "K:Morph:PayLife<5>",
          "K:Disguise:5 R:X:This cost is reduced by {1}."}) {
        const KeywordSupport k = keyword(kw);
        EXPECT_TRUE(k.recognised) << kw;
        EXPECT_TRUE(k.parsed) << kw << ": " << k.reasons.join(",").toStdString();
    }
    EXPECT_TRUE(keyword("K:Morph:").reasons.contains(QStringLiteral("keyword:Morph.cost")));
}

TEST(KwCostForms, MorphCardManaCostReadsTheFaceCost)
{
    const KeywordSupport k = keyword("K:Disguise:CardManaCost");
    EXPECT_TRUE(k.parsed) << k.reasons.join(",").toStdString();
}

TEST(KwCostForms, MobilizeXIsReadWhenXIsDefined)
{
    const KeywordSupport k = keyword("K:Mobilize:X", "SVar:X:Count$ValidGraveyard Creature.YouOwn");
    EXPECT_TRUE(k.parsed) << k.reasons.join(",").toStdString();

    EXPECT_TRUE(keyword("K:Mobilize:X").reasons.contains(QStringLiteral("keyword:Mobilize.amount")));
    EXPECT_TRUE(keyword("K:Mobilize:2:Extra").reasons.contains(QStringLiteral("keyword:Mobilize.amount")));
}

TEST(KwCostForms, OtherKeywordFamiliesAreUnchanged)
{
    EXPECT_TRUE(keyword("K:Flying").reasons.isEmpty());
    EXPECT_FALSE(keyword("K:Flying").recognised);
}
