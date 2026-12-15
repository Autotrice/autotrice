// Ability lines below are shaped like Forge scripts as test input; the cards are not copied.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

static QStringList reasonsFor(const QString &ability)
{
    const CardScript script = CardScript::parse(QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:") + ability +
                                                QStringLiteral("\nOracle:x\n"));
    const FaceSupport s = checkSupport(script.faces[0]);
    return s.abilities.isEmpty() ? QStringList{QStringLiteral("none")} : s.abilities[0].reasons;
}

TEST(ZoneExilePick, RememberedLandToBattlefield)
{
    EXPECT_TRUE(reasonsFor("SP$ ChangeZone | Hidden$ True | ChangeType$ Land.IsRemembered | Origin$ Exile | "
                           "Destination$ Battlefield | ForgetChanged$ True")
                    .isEmpty());
    EXPECT_TRUE(reasonsFor("SP$ ChangeZone | Hidden$ True | ChangeType$ Card.IsRemembered | Origin$ Exile | "
                           "Destination$ Hand | RememberChanged$ True")
                    .isEmpty());
}

TEST(ZoneExilePick, OtherShapesStayManual)
{
    // not limited to the remembered cards
    EXPECT_FALSE(reasonsFor("SP$ ChangeZone | Hidden$ True | ChangeType$ Land.YouOwn | Origin$ Exile | "
                            "Destination$ Battlefield")
                     .isEmpty());
    // another chooser
    EXPECT_FALSE(reasonsFor("SP$ ChangeZone | Hidden$ True | ChangeType$ Land.IsRemembered | Origin$ Exile | "
                            "Destination$ Battlefield | Chooser$ Opponent")
                     .isEmpty());
    // an unread entering state
    EXPECT_FALSE(reasonsFor("SP$ ChangeZone | Hidden$ True | ChangeType$ Land.IsRemembered | Origin$ Exile | "
                            "Destination$ Battlefield | GainControl$ True")
                     .isEmpty());
    // a destination the pick doesn't read
    EXPECT_FALSE(reasonsFor("SP$ ChangeZone | Hidden$ True | ChangeType$ Land.IsRemembered | Origin$ Exile | "
                            "Destination$ Graveyard")
                     .isEmpty());
}
