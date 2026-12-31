// `K:` values below are made up in Forge syntax; no real card text is copied. With FORGE_CARDSFOLDER set,
// the last test counts how many real `K:` lines of each keyword parse (printed, not asserted).

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QMap>
#include <gtest/gtest.h>
#include <iostream>
#include <libcockatrice/rules/alt_cast_spec.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
AltCastSpec parse(const char *line)
{
    return AltCastSpec::parse(QString::fromUtf8(line));
}
} // namespace

TEST(AltCastSpec, OtherKeywordsAreNone)
{
    EXPECT_EQ(parse("Flying").kind, AltCastSpec::None);
    EXPECT_EQ(parse("Equip:3").kind, AltCastSpec::None);
    EXPECT_FALSE(parse("Flying").isSupported());
}

TEST(AltCastSpec, Cycling)
{
    const AltCastSpec s = parse("Cycling:2 G");
    EXPECT_EQ(s.kind, AltCastSpec::Cycling);
    EXPECT_TRUE(s.isSupported());
    EXPECT_EQ(s.cost.mana.manaValue(), 3);
}

TEST(AltCastSpec, CyclingWithPayLife)
{
    const AltCastSpec s = parse("Cycling:PayLife<2>");
    EXPECT_TRUE(s.isSupported());
    ASSERT_NE(s.cost.part("PayLife"), nullptr);
    EXPECT_EQ(s.cost.part("PayLife")->amount, 2);
}

TEST(AltCastSpec, TypeCycling)
{
    const AltCastSpec s = parse("TypeCycling:Basic:1 B");
    EXPECT_EQ(s.kind, AltCastSpec::TypeCycling);
    EXPECT_TRUE(s.isSupported());
    EXPECT_EQ(s.cardType, "Basic");
    EXPECT_EQ(s.cost.mana.manaValue(), 2);
}

TEST(AltCastSpec, TypeCyclingWithDescription)
{
    const AltCastSpec s = parse("TypeCycling:Land.Artifact:2:artifact land");
    EXPECT_TRUE(s.isSupported());
    EXPECT_EQ(s.cardType, "Land.Artifact");
    EXPECT_EQ(s.description, "artifact land");
}

TEST(AltCastSpec, TypeCyclingMissingCostIsUnsupported)
{
    const AltCastSpec s = parse("TypeCycling:Plains");
    EXPECT_EQ(s.kind, AltCastSpec::TypeCycling);
    EXPECT_FALSE(s.isSupported());
    EXPECT_TRUE(s.reasons.contains("field:cost"));
}

TEST(AltCastSpec, FlashbackManaAndExtraCost)
{
    EXPECT_TRUE(parse("Flashback:3 R").isSupported());
    const AltCastSpec s = parse("Flashback:1 G PayLife<3>");
    EXPECT_TRUE(s.isSupported());
    EXPECT_EQ(s.cost.mana.manaValue(), 2);
    EXPECT_NE(s.cost.part("PayLife"), nullptr);
}

TEST(AltCastSpec, FlashbackWithReduceCostIsUnsupported)
{
    const AltCastSpec s = parse("Flashback:8 R R:ReduceCost$ X:This costs less.");
    EXPECT_EQ(s.kind, AltCastSpec::Flashback);
    EXPECT_FALSE(s.isSupported());
    EXPECT_TRUE(s.reasons.contains("field:extra"));
}

TEST(AltCastSpec, FlashbackWithXMin1IsUnsupported)
{
    const AltCastSpec s = parse("Flashback:XMin1 2 U");
    EXPECT_FALSE(s.isSupported());
    EXPECT_TRUE(s.reasons.contains("cost:unknown:XMin1"));
}

TEST(AltCastSpec, BeamMeUpCostAndReturnPick)
{
    const AltCastSpec s = parse("Beam me up:3 U");
    EXPECT_EQ(s.kind, AltCastSpec::BeamMeUp);
    EXPECT_TRUE(s.isSupported());
    EXPECT_EQ(s.cost.mana.manaValue(), 4);
    AltCostPick pick;
    ASSERT_TRUE(graveyardKeywordPick(s, pick));
    EXPECT_EQ(pick.kind, AltCostPick::ReturnToHand);
    EXPECT_FALSE(parse("Beam me up").isSupported());
}

TEST(AltCastSpec, Unearth)
{
    EXPECT_TRUE(parse("Unearth:1 B").isSupported());
    EXPECT_EQ(parse("Unearth:PayEnergy<8>").kind, AltCastSpec::Unearth);
    EXPECT_TRUE(parse("Unearth:PayEnergy<8>").isSupported());
}

TEST(AltCastSpec, EscapeSplitsExilePart)
{
    const AltCastSpec s = parse("Escape:2 R ExileFromGrave<3/Card.Other/other>");
    EXPECT_EQ(s.kind, AltCastSpec::Escape);
    EXPECT_TRUE(s.isSupported());
    EXPECT_EQ(s.exileCount, 3);
    EXPECT_EQ(s.exileSelector, "Card.Other");
    EXPECT_EQ(s.cost.mana.manaValue(), 3);
    EXPECT_TRUE(s.cost.parts.isEmpty());
}

TEST(AltCastSpec, EscapeWithoutExileIsUnsupported)
{
    const AltCastSpec s = parse("Escape:2 R");
    EXPECT_FALSE(s.isSupported());
    EXPECT_TRUE(s.reasons.contains("escape:noexile"));
}

TEST(AltCastSpec, EscapeWithXExileIsUnsupported)
{
    const AltCastSpec s = parse("Escape:2 B ExileFromGrave<X/Card.Other/other cards>");
    EXPECT_FALSE(s.isSupported());
    EXPECT_TRUE(s.reasons.contains("escape:exileAmount"));
}

TEST(AltCastSpec, KickerOneAndTwoCosts)
{
    const AltCastSpec one = parse("Kicker:2");
    EXPECT_EQ(one.kind, AltCastSpec::Kicker);
    EXPECT_TRUE(one.isSupported());
    EXPECT_FALSE(one.hasSecondCost);

    const AltCastSpec two = parse("Kicker:1 W:U");
    EXPECT_TRUE(two.isSupported());
    EXPECT_TRUE(two.hasSecondCost);
    EXPECT_EQ(two.cost.mana.manaValue(), 2);
    EXPECT_EQ(two.secondCost.mana.manaValue(), 1);
}

TEST(AltCastSpec, KickerNonManaCost)
{
    const AltCastSpec s = parse("Kicker:Sac<1/Land>");
    EXPECT_TRUE(s.isSupported());
    EXPECT_NE(s.cost.part("Sac"), nullptr);
    EXPECT_FALSE(parse("Kicker:Forage").isSupported());
}

TEST(AltCastSpec, KickerTooManyFieldsIsUnsupported)
{
    EXPECT_TRUE(parse("Kicker:1:2:3").reasons.contains("field:extra"));
}

TEST(AltCastSpec, MadnessIsAnAltCastKeyword)
{
    const AltCastSpec s = parse("Madness:1 R");
    EXPECT_EQ(s.kind, AltCastSpec::Madness);
    EXPECT_TRUE(s.isSupported());
    EXPECT_FALSE(parse("Madness").isSupported());
}

TEST(AltCastSpec, MayhemIsAnAltCastKeyword)
{
    const AltCastSpec s = parse("Mayhem:1 R");
    EXPECT_EQ(s.kind, AltCastSpec::Mayhem);
    EXPECT_TRUE(s.isSupported());
    EXPECT_EQ(s.cost.mana.manaValue(), 2);
    EXPECT_FALSE(parse("Mayhem").isSupported()) << "no cost";
    const AltCastSpec nonMana = parse("Mayhem:Sac<1/Creature>");
    EXPECT_EQ(nonMana.kind, AltCastSpec::Mayhem);
    EXPECT_FALSE(nonMana.isSupported()) << "a non-mana cost stays manual";
    EXPECT_TRUE(nonMana.reasons.contains("mayhem:cost:Sac"));
    EXPECT_TRUE(parse("Mayhem:1 B:ReduceCost$ X").reasons.contains("field:extra"));
    EXPECT_FALSE(parse("Mayhem:CardManaCost").isSupported()) << "the card's own cost is not a mana cost";
}

TEST(AltCastSpec, HarmonizeIsAnAltCastKeyword)
{
    const AltCastSpec s = parse("Harmonize:5 R R");
    EXPECT_EQ(s.kind, AltCastSpec::Harmonize);
    EXPECT_TRUE(s.isSupported());
    EXPECT_EQ(s.cost.mana.manaValue(), 7);
    EXPECT_FALSE(parse("Harmonize").isSupported()) << "no cost";
    EXPECT_TRUE(parse("Harmonize").reasons.contains("field:cost"));
    const AltCastSpec nonMana = parse("Harmonize:Sac<1/Creature>");
    EXPECT_EQ(nonMana.kind, AltCastSpec::Harmonize);
    EXPECT_FALSE(nonMana.isSupported()) << "a non-mana cost stays manual";
    EXPECT_TRUE(nonMana.reasons.contains("harmonize:cost:Sac"));
    EXPECT_TRUE(parse("Harmonize:1 G:ReduceCost$ X").reasons.contains("field:extra"));
    EXPECT_TRUE(parse("Harmonize:X G G").isSupported()) << "X is a mana cost";
}

TEST(AltCastSpec, SneakIsAnAltCastKeyword)
{
    const AltCastSpec s = parse("Sneak:2 G");
    EXPECT_EQ(s.kind, AltCastSpec::Sneak);
    EXPECT_TRUE(s.isSupported());
    EXPECT_EQ(s.cost.mana.manaValue(), 3);
    EXPECT_FALSE(parse("Sneak").isSupported()) << "no cost";
    EXPECT_TRUE(parse("Sneak").reasons.contains("field:cost"));
    const AltCastSpec nonMana = parse("Sneak:Sac<1/Creature>");
    EXPECT_EQ(nonMana.kind, AltCastSpec::Sneak);
    EXPECT_FALSE(nonMana.isSupported()) << "a non-mana cost stays manual";
    EXPECT_TRUE(nonMana.reasons.contains("sneak:cost:Sac"));
    EXPECT_TRUE(parse("Sneak:1 U:ReduceCost$ X").reasons.contains("field:extra"));
    EXPECT_TRUE(parse("Sneak:WB").isSupported()) << "hybrid is mana";
}

TEST(AltCastSpec, SneakForSpellAddsTheAttackerReturn)
{
    const CardFace face =
        CardScript::parse(QStringLiteral("Name:Test\nManaCost:3 U\nTypes:Creature Ninja\nPT:2/2\nK:Sneak:1 U\n"))
            .faces[0];
    const QList<AlternativeCostStatic> alts = AlternativeCostStatic::forSpell(face);
    ASSERT_EQ(alts.size(), 1);
    EXPECT_TRUE(alts[0].sneak);
    EXPECT_TRUE(alts[0].isSupported()) << alts[0].reasons.join(", ").toStdString();
    EXPECT_EQ(alts[0].effectZone, QStringLiteral("All")) << "an alternative cost applies from any zone";
    ASSERT_EQ(alts[0].picks.size(), 1);
    EXPECT_EQ(alts[0].picks[0].kind, AltCostPick::ReturnToHand);
    EXPECT_TRUE(alts[0].cost.parts.isEmpty()) << "the pick leaves the cost the pool pays";
    EXPECT_EQ(alts[0].cost.mana.manaValue(), 2);
}

TEST(AltCastSpec, SneakKeywordIsRecognised)
{
    const CardFace face =
        CardScript::parse(QStringLiteral("Name:Test\nManaCost:3 U\nTypes:Creature Ninja\nPT:2/2\nK:Sneak:1 U\n"))
            .faces[0];
    const FaceSupport s = checkSupport(face);
    ASSERT_EQ(s.keywordLines.size(), 1);
    EXPECT_TRUE(s.keywordLines[0].recognised);
    EXPECT_TRUE(s.keywordLines[0].reasons.isEmpty()) << s.keywordLines[0].reasons.join(", ").toStdString();
    const FaceSupport bad =
        checkSupport(CardScript::parse(QStringLiteral("Name:Test\nManaCost:3 U\nTypes:Creature Ninja\nPT:2/2\n"
                                                      "K:Sneak:Sac<1/Creature>\n"))
                         .faces[0]);
    ASSERT_EQ(bad.keywordLines.size(), 1);
    EXPECT_FALSE(bad.keywordLines[0].reasons.isEmpty()) << "a non-mana Sneak cost stays manual";
}

TEST(AltCastSpec, MultikickerAndBuyback)
{
    EXPECT_EQ(parse("Multikicker:1 W").kind, AltCastSpec::Multikicker);
    EXPECT_TRUE(parse("Multikicker:1 W").isSupported());
    EXPECT_EQ(parse("Buyback:3").kind, AltCastSpec::Buyback);
    EXPECT_TRUE(parse("Buyback:Discard<2/Card>").isSupported());
}

TEST(AltCastSpec, BadManaIsUnsupported)
{
    const AltCastSpec s = parse("Cycling:Q9");
    EXPECT_FALSE(s.isSupported());
}

TEST(AltCastSpec, EmptyCostIsUnsupported)
{
    EXPECT_FALSE(parse("Cycling:").isSupported());
    EXPECT_FALSE(parse("Cycling").isSupported());
}

TEST(AltCastSpec, MegamorphIsMorphWithTheFlag)
{
    const AltCastSpec s = parse("Megamorph:2 G");
    EXPECT_EQ(s.kind, AltCastSpec::Morph);
    EXPECT_TRUE(s.megamorph);
    EXPECT_TRUE(s.isSupported());
    EXPECT_EQ(s.cost.mana.manaValue(), 3);
    EXPECT_FALSE(parse("Morph:2 G").megamorph);
    EXPECT_FALSE(parse("Megamorph").isSupported());
}

TEST(AltCastSpec, MorphPayLifeIsSupportedOtherPartsAreNot)
{
    const AltCastSpec life = parse("Morph:PayLife<5>");
    EXPECT_TRUE(life.isSupported());
    EXPECT_NE(life.cost.part("PayLife"), nullptr);
    EXPECT_TRUE(parse("Megamorph:PayLife<2>").isSupported());
    for (const char *line : {"Morph:Discard<1/Card|Zombie>", "Morph:Return<1/Bird|2/Island>",
                             "Morph:Sac<1/Creature.Other>", "Morph:Reveal<1/Card.Red>", "Disguise:Sac<1/Land>"}) {
        const AltCastSpec s = parse(line);
        EXPECT_FALSE(s.isSupported()) << line;
        ASSERT_FALSE(s.reasons.isEmpty()) << line;
        EXPECT_TRUE(s.reasons.first().startsWith("morph:cost:")) << line;
    }
}

// Real-script census. Skipped unless FORGE_CARDSFOLDER is set.
TEST(AltCastSpec, RealScriptCensus)
{
    const QString folder = qEnvironmentVariable("FORGE_CARDSFOLDER");
    if (folder.isEmpty()) {
        GTEST_SKIP() << "set FORGE_CARDSFOLDER to count real scripts";
    }
    QMap<QString, int> lines, supported;
    QMap<QString, QSet<QString>> files, filesAllOk;
    QMap<QString, QMap<QString, int>> why;
    QDirIterator it(folder, {"*.txt"}, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QString path = it.next();
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly)) {
            continue;
        }
        QMap<QString, bool> fileOk;
        for (const QByteArray &raw : file.readAll().split('\n')) {
            const QString line = QString::fromUtf8(raw).trimmed();
            if (!line.startsWith(QLatin1String("K:"))) {
                continue;
            }
            const AltCastSpec s = AltCastSpec::parse(line.mid(2));
            if (s.kind == AltCastSpec::None) {
                continue;
            }
            const QString key = line.mid(2).section(QLatin1Char(':'), 0, 0);
            ++lines[key];
            files[key].insert(path);
            if (s.isSupported()) {
                ++supported[key];
                fileOk.insert(key, fileOk.value(key, true));
            } else {
                fileOk.insert(key, false);
                for (const QString &r : s.reasons) {
                    ++why[key][r];
                }
            }
        }
        for (auto f = fileOk.cbegin(); f != fileOk.cend(); ++f) {
            if (f.value()) {
                filesAllOk[f.key()].insert(path);
            }
        }
    }
    for (auto k = lines.cbegin(); k != lines.cend(); ++k) {
        std::cout << k.key().toStdString() << ": files " << files[k.key()].size() << ", files all parse "
                  << filesAllOk[k.key()].size() << ", lines " << k.value() << ", lines parse "
                  << supported[k.key()] << "\n";
        for (auto r = why[k.key()].cbegin(); r != why[k.key()].cend(); ++r) {
            std::cout << "    " << r.key().toStdString() << " x" << r.value() << "\n";
        }
    }
    EXPECT_FALSE(lines.isEmpty());
}
