/** @file t8_960_sokrates_granted_damage_replacement_test.cpp
 *  @brief An Animate's `Replacements$` line that prevents the creature's combat damage to a player and draws half of it
 *         (Sokrates, Athenian Teacher) is read; other shapes stay manual.
 *  @ingroup Tests
 */

#include <gtest/gtest.h>
#include <libcockatrice/rules/animate_spec.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
const QString kSvars = QStringLiteral(
    "SVar:RPrevent:Event$ DamageDone | ValidTarget$ Player | Prevent$ True | IsCombat$ True | ValidSource$ Card.Self | "
    "ReplaceWith$ Draw | Description$ x\n"
    "SVar:Draw:DB$ Draw | Defined$ CardController & ReplacedTarget | NumCards$ X\n"
    "SVar:X:ReplaceCount$DamageAmount/HalfDown\n");

AnimateSpec specOf(const QString &svars)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Creature Human\nPT:0/4\n"
                                        "A:AB$ Animate | Cost$ T | ValidTgts$ Creature | Replacements$ RPrevent\n") +
                         svars;
    const CardScript script = CardScript::parse(text);
    const CardFace &face = script.faces[0];
    return AnimateSpec::parse(ScriptAbility::parse(QStringLiteral("AB$ Animate | Cost$ T | ValidTgts$ Creature | "
                                                                  "Replacements$ RPrevent")),
                              face.svars);
}
} // namespace

TEST(T8960SokratesGrant, DamageDrawLineIsRead)
{
    const AnimateSpec spec = specOf(kSvars);
    EXPECT_TRUE(spec.unsupported.isEmpty()) << spec.unsupported.join(",").toStdString();
    EXPECT_EQ(spec.damageDrawReplacements, QStringList{QStringLiteral("RPrevent")});
}

TEST(T8960SokratesGrant, CardIsSupported)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Creature Human\nPT:0/4\n"
                                        "A:AB$ Animate | Cost$ T | ValidTgts$ Creature | Replacements$ RPrevent\n") +
                         kSvars;
    const CardScript script = CardScript::parse(text);
    const FaceSupport s = checkSupport(script.faces[0]);
    ASSERT_EQ(s.abilities.size(), 1);
    EXPECT_TRUE(s.abilities[0].supported) << s.abilities[0].reasons.join(",").toStdString();
}

TEST(T8960SokratesGrant, OtherShapesStayManual)
{
    QString noncombat = kSvars;
    noncombat.replace(QStringLiteral("IsCombat$ True"), QStringLiteral("IsCombat$ False"));
    EXPECT_TRUE(specOf(noncombat).unsupported.contains(QStringLiteral("grants:Replacements")));
    QString notSelf = kSvars;
    notSelf.replace(QStringLiteral("Card.Self"), QStringLiteral("Card"));
    EXPECT_TRUE(specOf(notSelf).unsupported.contains(QStringLiteral("grants:Replacements")));
    QString notPlayer = kSvars;
    notPlayer.replace(QStringLiteral("ValidTarget$ Player"), QStringLiteral("ValidTarget$ Card"));
    EXPECT_TRUE(specOf(notPlayer).unsupported.contains(QStringLiteral("grants:Replacements")));
}

TEST(T8960SokratesGrant, PrintedLineReads)
{
    const CardScript script = CardScript::parse(
        QStringLiteral(
            "Name:Test\nManaCost:1\nTypes:Creature Human\nPT:0/4\nR:Event$ DamageDone | ValidTarget$ Player | "
            "Prevent$ True | IsCombat$ True | ValidSource$ Card.Self | ReplaceWith$ Draw\n") +
        kSvars);
    const CardFace &face = script.faces[0];
    const ReplacementSpec rs = ReplacementSpec::parse(face, face.replacements[0]);
    EXPECT_EQ(rs.kind, ReplacementSpec::DamageBodyLine) << rs.reason().toStdString();
    const bool bodyOk = rs.bodySupported(face);
    EXPECT_TRUE(bodyOk) << rs.reason().toStdString();
}
