// PUMP-COST-KW: a Pump/PumpAll `KW$` that carries a cost or a cast permission is granted like any other
// keyword; the permission, extra cost or trigger it stands for stays with the player. The shapes are the
// ones the Forge corpus uses (the coverage report's pump-param:KW.* reasons). Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
bool supported(const char *ability, const char *extra = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ") + QString::fromLatin1(ability) +
                         QLatin1Char('\n') + QString::fromLatin1(extra);
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return s.abilities.size() == 1 && s.abilities[0].supported;
}

bool pumpKeyword(const char *kw)
{
    QStringList unsupported;
    pumpKeywords(QString::fromLatin1(kw), &unsupported);
    return unsupported.isEmpty();
}
} // namespace

TEST(PumpKwCostBearing, GrantedCostsAndPermissionsAreSupported)
{
    // One keyword per family the coverage report refused, with the shape it saw.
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
                           "Equip:1",
                           "Escape:3 B ExileFromGrave<4/Card.Other/other>",
                           "Escape:CardManaCost ExileFromGrave<2/Card.Other/other>",
                           "Escape:CardManaCost ExileFromGrave<3/Card.Other/other>",
                           "Flash",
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
        EXPECT_TRUE(supported(pump.c_str())) << kw;
    }
}

TEST(PumpKwCostBearing, PumpAllAndKeywordChoiceReadTheSameForms)
{
    EXPECT_TRUE(supported("PumpAll | ValidCards$ Creature.YouCtrl | KW$ Decayed"));
    EXPECT_TRUE(supported("Pump | ValidTgts$ Creature | KWChoice$ Unearth:3,Flashback:2 R G"));
}

TEST(PumpKwCostBearing, MixedKeywordListKeepsEveryReadPart)
{
    QStringList unsupported;
    EXPECT_EQ(pumpKeywords(QStringLiteral("Flying & Flashback:2 R G"), &unsupported),
              (QStringList{QStringLiteral("Flying"), QStringLiteral("Flashback:2 R G")}));
    EXPECT_TRUE(unsupported.isEmpty());
}

TEST(PumpKwCostBearing, MalformedShapesStayManual)
{
    for (const char *kw :
         {"Rebound:1", "Flash:2", "Storm:1", "Decayed:1", "Afterlife:x", "Afterlife:0", "Casualty:two",
          "Flashback:", "Flashback:notacost", "Suspend:0:1 U", "Unearth:", "Warp:", "Vanishing:0", "Blitz:1"}) {
        EXPECT_FALSE(pumpKeyword(kw)) << kw;
    }
}

TEST(PumpKwCostBearing, OtherKeywordFamiliesAreUnchanged)
{
    EXPECT_TRUE(pumpKeyword("Flying"));
    EXPECT_FALSE(pumpKeyword("Bogus Keyword"));
}
