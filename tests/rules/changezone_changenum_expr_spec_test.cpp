// ChangeZone ChangeNum$ with a count expression (X / Count$ SVar), including a value that evaluates to 0.
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
FaceSupport check(const char *ability, const char *extra = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ") + QString::fromLatin1(ability) +
                         QLatin1Char('\n') + QString::fromLatin1(extra);
    return checkSupport(CardScript::parse(text).faces[0]);
}

bool supported(const char *ability, const char *extra = "")
{
    const FaceSupport s = check(ability, extra);
    return s.abilities.size() == 1 && s.abilities[0].supported;
}

QStringList reasons(const char *ability, const char *extra = "")
{
    const FaceSupport s = check(ability, extra);
    return s.abilities.isEmpty() ? QStringList() : s.abilities[0].reasons;
}

const char *kX = "SVar:X:Count$Valid Land.YouCtrl\n";
} // namespace

TEST(ChangezoneChangenumExprSpecTest, HandPickWithCountExpression)
{
    EXPECT_TRUE(supported("ChangeZone | Hidden$ True | Origin$ Hand | Destination$ Battlefield | "
                          "ChangeType$ Creature | ChangeNum$ X",
                          kX));
    EXPECT_TRUE(supported("ChangeZone | Hidden$ True | Origin$ Hand | Destination$ Exile | ChangeType$ Card | "
                          "ChangeNum$ X",
                          kX));
}

TEST(ChangezoneChangenumExprSpecTest, GraveyardPickWithCountExpression)
{
    EXPECT_TRUE(supported("ChangeZone | Hidden$ True | Origin$ Graveyard | Destination$ Hand | "
                          "ChangeType$ Creature.YouOwn | ChangeNum$ X",
                          kX));
}

TEST(ChangezoneChangenumExprSpecTest, BattlefieldPickWithCountExpression)
{
    EXPECT_TRUE(supported("ChangeZone | Hidden$ True | Origin$ Battlefield | Destination$ Hand | "
                          "ChangeType$ Creature.YouCtrl | ChangeNum$ X",
                          kX));
}

TEST(ChangezoneChangenumExprSpecTest, LibrarySearchWithCountExpression)
{
    EXPECT_TRUE(
        supported("ChangeZone | Origin$ Library | Destination$ Hand | ChangeType$ Land.Basic | ChangeNum$ X", kX));
}

TEST(ChangezoneChangenumExprSpecTest, UnsupportedExpressionStaysManual)
{
    EXPECT_FALSE(supported("ChangeZone | Hidden$ True | Origin$ Hand | Destination$ Battlefield | "
                           "ChangeType$ Creature | ChangeNum$ X",
                           "SVar:X:Count$NoSuchExpression\n"));
    EXPECT_FALSE(supported("ChangeZone | Hidden$ True | Origin$ Hand | Destination$ Battlefield | "
                           "ChangeType$ Creature | ChangeNum$ Missing"));
}

TEST(ChangezoneChangenumExprSpecTest, LiteralZeroStaysManual)
{
    EXPECT_FALSE(supported("ChangeZone | Hidden$ True | Origin$ Hand | Destination$ Battlefield | "
                           "ChangeType$ Creature | ChangeNum$ 0"));
}

TEST(ChangezoneChangenumExprSpecTest, OutOfScopeShapesStayManual)
{
    // A targeted card move and an exile origin do not read a count expression.
    EXPECT_FALSE(
        supported("ChangeZone | ValidTgts$ Creature | Origin$ Battlefield | Destination$ Hand | ChangeNum$ X", kX));
    EXPECT_FALSE(supported("ChangeZone | Hidden$ True | Origin$ Exile | Destination$ Hand | ChangeType$ Card.YouOwn | "
                           "ChangeNum$ X",
                           kX));
}
