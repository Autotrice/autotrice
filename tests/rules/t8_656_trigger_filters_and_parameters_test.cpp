// t8-656: trigger filters and parameters. LandPlayed NotFirstLand$ (Fastbond) and a SpellCast ValidCard$ naming a
// keyword with an apostrophe (Rose Noble). Scripts are made-up copies of the Forge shapes.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/valid_selector.h>

using namespace rules;

namespace
{
QStringList reasonsFor(const QString &script)
{
    const FaceSupport support = checkSupport(CardScript::parse(script).faces[0]);
    QStringList out = support.vetoReasons;
    for (const AbilitySupport &ability : support.abilities) {
        out.append(ability.reasons);
    }
    out.removeDuplicates();
    return out;
}
} // namespace

TEST(T8656TriggerFilters, NotFirstLandIsRead)
{
    const QString script =
        QStringLiteral("Name:Test Bond\nManaCost:G\nTypes:Enchantment\n"
                       "T:Mode$ LandPlayed | ValidCard$ Land.YouCtrl | NotFirstLand$ True | Execute$ DBPain | "
                       "TriggerZones$ Battlefield\n"
                       "SVar:DBPain:DB$ DealDamage | NumDmg$ 1 | Defined$ You\n");
    const QStringList reasons = reasonsFor(script);
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(",").toStdString();
}

TEST(T8656TriggerFilters, NotFirstLandOtherValueStaysManual)
{
    const QString script =
        QStringLiteral("Name:Test Bond\nManaCost:G\nTypes:Enchantment\n"
                       "T:Mode$ LandPlayed | ValidCard$ Land.YouCtrl | NotFirstLand$ Maybe | Execute$ DBPain | "
                       "TriggerZones$ Battlefield\n"
                       "SVar:DBPain:DB$ DealDamage | NumDmg$ 1 | Defined$ You\n");
    EXPECT_FALSE(reasonsFor(script).isEmpty());
}

TEST(T8656TriggerFilters, KeywordWithApostropheIsRead)
{
    EXPECT_TRUE(ValidSelector::parse("Creature.withDoctor's companion").isSupported());
    const QString script = QStringLiteral(
        "Name:Test Noble\nManaCost:3 U\nTypes:Legendary Creature Human\nPT:2/3\n"
        "T:Mode$ SpellCast | ValidCard$ Doctor,Creature.withDoctor's companion | ValidActivatingPlayer$ You | "
        "TriggerZones$ Battlefield | Execute$ TrigDraw\n"
        "SVar:TrigDraw:DB$ Draw | Defined$ You | NumCards$ 1\n");
    const QStringList reasons = reasonsFor(script);
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(",").toStdString();
}

TEST(T8656TriggerFilters, KeywordWithApostropheMatchesFacts)
{
    const ValidSelector s = ValidSelector::parse("Creature.withDoctor's companion");
    CardFacts f;
    f.typesKnown = true;
    f.types = {"Creature"};
    f.keywordsKnown = true;
    f.keywords = {"Doctor's companion"};
    EXPECT_EQ(s.matches(f), Match::Yes);
    f.keywords = {"Flying"};
    EXPECT_EQ(s.matches(f), Match::No);
}
