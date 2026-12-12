// param:ChangeZone.Shuffle on an untargeted hand or graveyard pick into a library: the support check. Made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
bool supported(const char *ability)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:B\nTypes:Sorcery\nA:SP$ ChangeZone | ") +
                         QString::fromLatin1(ability) + QLatin1Char('\n');
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return s.abilities.size() == 1 && s.abilities[0].supported;
}
} // namespace

TEST(ZonePickShuffle, HandAndGraveyardPicksIntoALibraryAreSupported)
{
    EXPECT_TRUE(supported("Origin$ Hand | Destination$ Library | Shuffle$ True | ChangeType$ Card | ChangeNum$ 1"));
    EXPECT_TRUE(supported("Origin$ Graveyard | Destination$ Library | DefinedPlayer$ You | Hidden$ True | "
                          "ChangeNum$ 4 | ChangeType$ Card.YouOwn | Shuffle$ True"));
}

TEST(ZonePickShuffle, OtherShapesStayManual)
{
    EXPECT_FALSE(supported("Origin$ Hand | Destination$ Library | Shuffle$ True | ChangeType$ Card | Reorder$ True"));
    EXPECT_FALSE(supported("Origin$ Hand | Destination$ Exile | Shuffle$ True | ChangeType$ Card"));
    EXPECT_FALSE(supported("Origin$ Hand | Destination$ Library | Shuffle$ Maybe | ChangeType$ Card"));
}
