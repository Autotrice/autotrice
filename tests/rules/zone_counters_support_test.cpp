// ChangeZone `WithCountersType$` / `WithCountersAmount$` onto the battlefield: the support side.
// Ability lines below are copied from Forge scripts as test input; the cards are not copied.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/zone_move_spec.h>

using namespace rules;

static bool spellSupported(const char *spell, const char *sub = nullptr)
{
    CardFace face;
    face.abilities.append(ScriptAbility::parse(QString::fromLatin1(spell)));
    if (sub) {
        face.svars.insert("DBX", QString::fromLatin1(sub));
    }
    face.svars.insert("X", "Count$xPaid");
    return checkSupport(face).abilities[0].reasons.isEmpty();
}

TEST(ZoneCounters, SpecKeepsAnExpressionAmount)
{
    const auto s = ZoneMoveSpec::parse(ScriptAbility::parse(
        "SP$ ChangeZone | Origin$ Graveyard | Destination$ Battlefield | ValidTgts$ Creature | "
        "WithCountersType$ P1P1 | WithCountersAmount$ X"));
    EXPECT_TRUE(s.unsupported.isEmpty());
    EXPECT_EQ(s.withCountersAmountExpr, QString("X"));
    EXPECT_EQ(s.withCountersAmount, 0);
    const auto n = ZoneMoveSpec::parse(ScriptAbility::parse(
        "SP$ ChangeZone | Origin$ Graveyard | Destination$ Battlefield | ValidTgts$ Creature | WithCountersType$ P1P1"));
    EXPECT_EQ(n.withCountersAmount, 1);
    EXPECT_TRUE(n.withCountersAmountExpr.isEmpty());
}

TEST(ZoneCounters, TargetedGraveyardAmountExpression)
{
    EXPECT_TRUE(spellSupported("SP$ ChangeZone | Origin$ Graveyard | Destination$ Battlefield | ValidTgts$ "
                               "Creature.YouOwn | WithCountersType$ P1P1 | WithCountersAmount$ X"));
    EXPECT_FALSE(spellSupported("SP$ ChangeZone | Origin$ Graveyard | Destination$ Battlefield | ValidTgts$ "
                                "Creature.YouOwn | WithCountersType$ P1P1 | WithCountersAmount$ Nonsense"));
}

TEST(ZoneCounters, ACommaListOfCounterTypesIsSupported)
{
    EXPECT_TRUE(spellSupported("SP$ ChangeZone | Origin$ Graveyard | Destination$ Battlefield | ValidTgts$ "
                                "Permanent.YouOwn | WithCountersType$ P1P1,CHARGE | WithCountersAmount$ 2"));
}

TEST(ZoneCounters, CommaCountersOnSelfExileStayManual)
{
    EXPECT_FALSE(spellSupported("SP$ ChangeZone | Origin$ Stack | Destination$ Exile | Defined$ Self | "
                                "WithCountersType$ TIME,CHARGE | WithCountersAmount$ 2"));
}

TEST(ZoneCounters, PickedFromHandOrGraveyard)
{
    EXPECT_TRUE(spellSupported("SP$ ChangeZone | Origin$ Hand | Destination$ Battlefield | ChangeType$ Creature | "
                               "ChangeNum$ 1 | Hidden$ True | WithCountersType$ P1P1"));
    EXPECT_TRUE(spellSupported("SP$ ChangeZone | Origin$ Graveyard | Destination$ Battlefield | ChangeType$ "
                               "Creature.YouOwn | ChangeNum$ 1 | Hidden$ True | WithCountersType$ P1P1 | "
                               "WithCountersAmount$ 2"));
    // The counters are only granted on the way onto the battlefield.
    EXPECT_FALSE(spellSupported("SP$ ChangeZone | Origin$ Graveyard | Destination$ Hand | ChangeType$ Creature.YouOwn "
                                "| ChangeNum$ 1 | Hidden$ True | WithCountersType$ P1P1"));
}
