/** @file t8_350_condition_gates_smaller_keys_p4_test.cpp
 *  @brief T8-350 condition gates, smaller keys (part 4): `ConditionActivationLimit$` on an EndOfTurn link (Dragon
 *         Whelp, Nalathni Dragon). Made-up scripts only.
 *  @ingroup Tests
 */

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
const char *kWhelp = "Name:Test Whelp\nManaCost:2 R R\nTypes:Creature Dragon\nPT:2/3\n"
                     "A:AB$ Pump | Cost$ R | Defined$ Self | NumAtt$ +1 | SubAbility$ DBDelay\n"
                     "SVar:DBDelay:DB$ EndOfTurn | Defined$ Self | AtEOT$ Sacrifice | ConditionActivationLimit$ GE4\n";

CardFace face(const char *text)
{
    return CardScript::parse(QString::fromLatin1(text)).faces[0];
}
} // namespace

TEST(T8350ConditionGatesP4, DragonWhelpFourthActivationIsRead)
{
    const FaceSupport support = checkSupport(face(kWhelp));
    ASSERT_FALSE(support.abilities.isEmpty());
    EXPECT_TRUE(support.abilities[0].reasons.isEmpty()) << support.abilities[0].reasons.join(",").toStdString();
}

TEST(T8350ConditionGatesP4, UnreadableCompareStaysManual)
{
    QString text = QString::fromLatin1(kWhelp);
    text.replace(QStringLiteral("GE4"), QStringLiteral("X"));
    const FaceSupport support = checkSupport(CardScript::parse(text).faces[0]);
    ASSERT_FALSE(support.abilities.isEmpty());
    EXPECT_TRUE(support.abilities[0].reasons.contains(QStringLiteral("param:EndOfTurn.ConditionActivationLimit")));
}

TEST(T8350ConditionGatesP4, ChainReadsActivationCount)
{
    const CardFace whelp = face(kWhelp);
    EXPECT_TRUE(chainReadsActivationCount(whelp.abilities[0], whelp.svars));
    const CardFace plain = face("Name:Test Imp\nManaCost:1 R\nTypes:Creature Imp\nPT:1/1\n"
                                "A:AB$ Pump | Cost$ R | Defined$ Self | NumAtt$ +1\n");
    EXPECT_FALSE(chainReadsActivationCount(plain.abilities[0], plain.svars));
}
