// PUMP-COST-KW / PUMP-KW-MANUAL: a Pump/PumpAll `KW$` that carries a cost or a cast permission is granted as its
// shape parser reads it. The forms whose rules the server actually runs from the granted copy are supported (a
// battlefield Equip, and the PumpZone$ Graveyard cast permissions the FlashbackGrantHandler records); every other
// cost-bearing family reports a `pump-kw-manual:<family>` reason so the support badge tells the player to apply the
// permission, extra cost or trigger by hand. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList linkReasons(const std::string &ability)
{
    return checkAbilityLink(ScriptAbility::parse(QStringLiteral("SP$ ") + QString::fromStdString(ability)));
}

bool supported(const char *ability)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ") + QString::fromLatin1(ability) +
                         QLatin1Char('\n');
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return s.abilities.size() == 1 && s.abilities[0].supported;
}

bool pumpKeyword(const char *kw)
{
    QStringList unsupported;
    pumpKeywords(QString::fromLatin1(kw), &unsupported);
    return unsupported.isEmpty();
}

QString familyOf(const char *kw)
{
    return QString::fromLatin1(kw).section(QLatin1Char(':'), 0, 0).trimmed();
}
} // namespace

TEST(PumpKwCostBearing, UnrunCostFamiliesReportTheirManualReason)
{
    for (const char *kw : {"Suspend",
                           "Rebound",
                           "Decayed",
                           "Afterlife:1",
                           "Blitz:CardManaCost:Spell.Creature",
                           "Casualty:2",
                           "Cumulative upkeep:1",
                           "Cumulative upkeep:2",
                           "Embalm:CardManaCost",
                           "Encore:CardManaCost",
                           "Escape:3 B ExileFromGrave<4/Card.Other/other>",
                           "Escape:CardManaCost ExileFromGrave<2/Card.Other/other>",
                           "Escape:CardManaCost ExileFromGrave<3/Card.Other/other>",
                           "Flashback:2 R G",
                           "Harmonize",
                           "Jump-start",
                           "Offspring:1",
                           "Storm",
                           "Unearth:1 R",
                           "Unearth:3",
                           "Unearth:5",
                           "Unearth:CardManaCost",
                           "Vanishing",
                           "Warp:0"}) {
        EXPECT_TRUE(pumpKeyword(kw)) << kw;
        const std::string pump = std::string("Pump | ValidTgts$ Creature | KW$ ") + kw;
        const QStringList reasons = linkReasons(pump);
        const QString manual = QStringLiteral("pump-kw-manual:") + familyOf(kw);
        EXPECT_TRUE(reasons.contains(manual)) << kw << ": " << reasons.join(',').toStdString();
        EXPECT_FALSE(supported(pump.c_str())) << kw;
    }
}

TEST(PumpKwCostBearing, FlashEquipAndGraveyardPermissionsAreAutomated)
{
    // Granted Flash is read by the cast-timing check; GRANTED-EQUIP reads a battlefield Pump's Equip from the
    // until-end-of-turn buff.
    EXPECT_TRUE(linkReasons("Pump | ValidTgts$ Creature | KW$ Flash").isEmpty());
    EXPECT_TRUE(linkReasons("Pump | ValidTgts$ Creature | KW$ Equip:1").isEmpty());
    // GRAVEYARD-KEYWORDS: the FlashbackGrantHandler records these cast permissions in the play book, and the
    // existing simulation tests (t8_470, t8_553, t8_555, t8_556) cast with them.
    const std::string base = "Pump | ValidTgts$ Card.YouOwn | TgtZone$ Graveyard | PumpZone$ Graveyard | KW$ ";
    for (const char *kw :
         {"Flashback", "Flashback:2 R G", "Escape:3 B ExileFromGrave<4/Card.Other/other>",
          "Escape:CardManaCost ExileFromGrave<2/Card.Other/other>", "Unearth:3", "Unearth:CardManaCost", "Harmonize",
          "Jump-start", "Embalm:CardManaCost", "Encore:CardManaCost"}) {
        const QStringList reasons = linkReasons(base + kw);
        EXPECT_TRUE(reasons.isEmpty()) << kw << ": " << reasons.join(',').toStdString();
        EXPECT_TRUE(supported((base + kw).c_str())) << kw;
    }
    // The permission needs the graveyard pump shape: on a battlefield pump it is a manual reason.
    const QStringList onBattlefield = linkReasons("Pump | ValidTgts$ Creature | KW$ Flashback:2 R G");
    EXPECT_TRUE(onBattlefield.contains(QStringLiteral("pump-kw-manual:Flashback")))
        << onBattlefield.join(',').toStdString();
    // A non-mana Flashback cost is not a form the permission reader prices.
    const QStringList badCost = linkReasons(base + "Flashback:Sac<1/Creature>");
    EXPECT_TRUE(badCost.contains(QStringLiteral("pump-kw-manual:Flashback"))) << badCost.join(',').toStdString();
}

TEST(PumpKwCostBearing, PumpAllAndKeywordChoiceReportManualFamilies)
{
    const QStringList all = linkReasons("PumpAll | ValidCards$ Creature.YouCtrl | KW$ Decayed");
    EXPECT_TRUE(all.contains(QStringLiteral("pump-kw-manual:Decayed"))) << all.join(',').toStdString();
    EXPECT_FALSE(supported("PumpAll | ValidCards$ Creature.YouCtrl | KW$ Decayed"));

    const QStringList choice = linkReasons("Pump | ValidTgts$ Creature | KWChoice$ Flying,Unearth:3,Flashback:2 R G");
    EXPECT_TRUE(choice.contains(QStringLiteral("pump-kw-manual:Unearth"))) << choice.join(',').toStdString();
    EXPECT_TRUE(choice.contains(QStringLiteral("pump-kw-manual:Flashback"))) << choice.join(',').toStdString();
    EXPECT_FALSE(choice.contains(QStringLiteral("pump-kw-manual:Flying"))) << choice.join(',').toStdString();
}

TEST(PumpKwCostBearing, MixedKeywordListKeepsEveryReadPart)
{
    QStringList unsupported;
    EXPECT_EQ(pumpKeywords(QStringLiteral("Flying & Flashback:2 R G"), &unsupported),
              (QStringList{QStringLiteral("Flying"), QStringLiteral("Flashback:2 R G")}));
    EXPECT_TRUE(unsupported.isEmpty());
    const QStringList reasons = linkReasons("Pump | ValidTgts$ Creature | KW$ Flying & Flashback:2 R G");
    EXPECT_TRUE(reasons.contains(QStringLiteral("pump-kw-manual:Flashback"))) << reasons.join(',').toStdString();
}

TEST(PumpKwCostBearing, MalformedShapesStayManual)
{
    for (const char *kw :
         {"Rebound:1", "Flash:2", "Storm:1", "Decayed:1", "Afterlife:x", "Afterlife:0", "Casualty:two",
          "Flashback:", "Flashback:notacost", "Suspend:0:1 U", "Unearth:", "Warp:", "Vanishing:0", "Blitz:1"}) {
        EXPECT_FALSE(pumpKeyword(kw)) << kw;
    }
}

TEST(PumpKwCostBearing, StaticGrantedUnrunFamiliesReportTheirManualReason)
{
    for (const char *kw : {"Afterlife:1", "Decayed", "Vanishing", "Storm", "Rebound", "Casualty:2", "Offspring:2"}) {
        const QString text = QStringLiteral("Name:Test\nManaCost:2\nTypes:Enchantment\n"
                                            "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddKeyword$ ") +
                             QString::fromLatin1(kw) + QLatin1Char('\n');
        const FaceSupport support = checkSupport(CardScript::parse(text).faces[0]);
        const QString manual = QStringLiteral("granted-kw-manual:") + familyOf(kw);
        EXPECT_TRUE(support.vetoReasons.contains(manual)) << kw << ": " << support.vetoReasons.join(',').toStdString();
    }
    // A static-granted Cumulative upkeep is turned into a trigger grant by CardScript::parse and stays automated.
    const QString upkeep = QStringLiteral("Name:Test\nManaCost:2\nTypes:Enchantment\n"
                                          "S:Mode$ Continuous | Affected$ Creature.YouCtrl | "
                                          "AddKeyword$ Cumulative upkeep:1\n");
    const CardFace face = CardScript::parse(upkeep).faces[0];
    EXPECT_TRUE(checkSupport(face).vetoReasons.isEmpty()) << checkSupport(face).vetoReasons.join(',').toStdString();
}

TEST(PumpKwCostBearing, OtherKeywordFamiliesAreUnchanged)
{
    EXPECT_TRUE(pumpKeyword("Flying"));
    EXPECT_FALSE(pumpKeyword("Bogus Keyword"));
}
