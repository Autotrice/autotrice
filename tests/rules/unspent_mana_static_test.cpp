/** @file unspent_mana_static_test.cpp
 *  @brief Mode$ UnspentMana statics (Omnath, Ashling, Electro): supported because pools never empty on their own.
 *  @ingroup Tests
 */
#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
FaceSupport supportOf(const QString &staticLine)
{
    const QString text = QStringLiteral("Name:Test Keeper\nManaCost:2 R\nTypes:Artifact\n") + staticLine + "\n";
    return checkSupport(CardScript::parse(text).faces[0]);
}
} // namespace

TEST(UnspentManaStatic, ColourShapeIsSupported)
{
    const FaceSupport s = supportOf(QStringLiteral("S:Mode$ UnspentMana | ValidPlayer$ You | ManaType$ Red | "
                                                   "Description$ You don't lose unspent red mana as steps and phases end."));
    EXPECT_TRUE(!s.vetoed) << s.vetoReasons.join(';').toStdString();
}

TEST(UnspentManaStatic, AllManaShapeIsSupported)
{
    const FaceSupport s = supportOf(QStringLiteral("S:Mode$ UnspentMana | Description$ Players don't lose unspent mana."));
    EXPECT_TRUE(!s.vetoed) << s.vetoReasons.join(';').toStdString();
}

TEST(UnspentManaStatic, UnknownColourOrParamStaysManual)
{
    EXPECT_TRUE(supportOf(QStringLiteral("S:Mode$ UnspentMana | ManaType$ Purple")).vetoed);
    EXPECT_TRUE(supportOf(QStringLiteral("S:Mode$ UnspentMana | ManaType$ Red | IsPresent$ Card")).vetoed);
    EXPECT_TRUE(supportOf(QStringLiteral("S:Mode$ UnspentMana | ValidPlayer$ Opponent")).vetoed);
}

TEST(UnspentManaStatic, ManaBurnBareShapeIsSupported)
{
    const FaceSupport s =
        supportOf(QStringLiteral("S:Mode$ ManaBurn | Description$ Losing unspent mana causes life loss."));
    EXPECT_TRUE(!s.vetoed) << s.vetoReasons.join(';').toStdString();
    EXPECT_TRUE(supportOf(QStringLiteral("S:Mode$ ManaBurn | IsPresent$ Card")).vetoed);
    EXPECT_TRUE(supportOf(QStringLiteral("S:Mode$ ManaBurn | ValidPlayer$ You")).vetoed);
    EXPECT_TRUE(
        !supportOf(QStringLiteral("S:Mode$ ManaBurn | Secondary$ True | AILogic$ Never | SpellDescription$ x")).vetoed);
}
