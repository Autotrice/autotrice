/** @file t8_756_copyspell_flags_test.cpp
 *  @brief CopySpellAbility CantCopy$ True (Gogo, Master of Mimicry: "This ability can't be copied") is read.
 *         UseOriginalHost$ stays manual. Made-up scripts only.
 *  @ingroup Tests
 */

#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

using namespace rules;

namespace
{
FaceSupport judge(const char *line)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:U\nTypes:Creature Wizard\nPT:2/2\nA:") +
                         QString::fromLatin1(line) + QLatin1Char('\n') + QStringLiteral("SVar:X:Count$xPaid\n");
    return checkSupport(CardScript::parse(text).faces[0]);
}

const char *kGogo = "AB$ CopySpellAbility | CantCopy$ True | Cost$ XMin1 X X T | ValidTgts$ Card,Emblem | TgtPrompt$ "
                    "Select | TargetType$ Activated.YouCtrl,Triggered.YouCtrl | Amount$ X | MayChooseTarget$ True";
} // namespace

TEST(CopySpellFlags, CantCopyIsRead)
{
    const FaceSupport s = judge(kGogo);
    ASSERT_EQ(s.abilities.size(), 1);
    EXPECT_TRUE(s.abilities[0].supported) << s.abilities[0].reasons.join(",").toStdString();
}

TEST(CopySpellFlags, CantCopyWithABadValueStaysManual)
{
    const FaceSupport s = judge("AB$ CopySpellAbility | CantCopy$ Maybe | Cost$ T | ValidTgts$ Card,Emblem | "
                                "TargetType$ Activated.YouCtrl | MayChooseTarget$ True");
    ASSERT_EQ(s.abilities.size(), 1);
    EXPECT_FALSE(s.abilities[0].supported);
}

TEST(CopySpellFlags, UseOriginalHostStaysManual)
{
    const FaceSupport s = judge("AB$ CopySpellAbility | UseOriginalHost$ True | Cost$ T | ValidTgts$ Card,Emblem | "
                                "TargetType$ Activated.YouCtrl | MayChooseTarget$ True");
    ASSERT_EQ(s.abilities.size(), 1);
    EXPECT_FALSE(s.abilities[0].supported);
}
