// Clone GainThisAbility$: the activated form is read; every other form stays manual. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/copy_spec.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
CopySpec parseLine(const char *line)
{
    CopySpec spec;
    EXPECT_TRUE(CopySpec::parse(ScriptAbility::parse(QString::fromLatin1(line)), {}, spec));
    return spec;
}

/// True when the land's one activated ability is automated.
bool landSupported(const char *ability)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:\nTypes:Land\nA:") + QString::fromLatin1(ability) + '\n';
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return s.abilities.size() == 1 && s.abilities[0].supported;
}
} // namespace

TEST(CloneGainAbilitySpecTest, ActivatedFormIsReadAndKeepsItsOwnLine)
{
    const CopySpec spec = parseLine("AB$ Clone | Cost$ 2 T | ValidTgts$ Land | GainThisAbility$ True");
    EXPECT_TRUE(spec.isSupported()) << spec.unsupported.join(",").toStdString();
    EXPECT_TRUE(spec.gainThisAbility);
    EXPECT_EQ(spec.grantedAbility, QString("AB$ Clone | Cost$ 2 T | ValidTgts$ Land | GainThisAbility$ True"));
}

TEST(CloneGainAbilitySpecTest, ActivatedFormPassesTheSupportCheck)
{
    EXPECT_TRUE(landSupported("AB$ Clone | Cost$ 2 T | ValidTgts$ Land | GainThisAbility$ True"));
    EXPECT_TRUE(
        landSupported("AB$ Clone | Cost$ 2 T | ValidTgts$ Land | TgtPrompt$ Pick a land | GainThisAbility$ True"));
}

TEST(CloneGainAbilitySpecTest, OtherFormsStayManual)
{
    const QStringList reason{"param:Clone.GainThisAbility"};
    // Sub-ability, spell, and a false value are not the activated form.
    EXPECT_EQ(parseLine("DB$ Clone | ValidTgts$ Land | GainThisAbility$ True").unsupported, reason);
    EXPECT_EQ(parseLine("SP$ Clone | ValidTgts$ Land | GainThisAbility$ True").unsupported, reason);
    EXPECT_EQ(parseLine("AB$ Clone | Cost$ T | ValidTgts$ Land | GainThisAbility$ False").unsupported, reason);
    EXPECT_FALSE(CopySpec().gainThisAbility);
    // AddSVars$ would need the SVar copied over as well.
    EXPECT_FALSE(
        parseLine("AB$ Clone | Cost$ T | ValidTgts$ Land | GainThisAbility$ True | AddSVars$ X").isSupported());
    // #2637: a temporary activated clone is read (activating it again while it is a copy is #2643). The forms above
    // stay refused with a duration too.
    EXPECT_TRUE(
        landSupported("AB$ Clone | Cost$ T | ValidTgts$ Land | GainThisAbility$ True | Duration$ UntilEndOfTurn"));
    EXPECT_EQ(parseLine("DB$ Clone | ValidTgts$ Land | GainThisAbility$ True | Duration$ UntilEndOfTurn").unsupported,
              reason);
    EXPECT_EQ(parseLine("AB$ Clone | Cost$ T | ValidTgts$ Land | GainThisAbility$ False | Duration$ UntilEndOfTurn")
                  .unsupported,
              reason);
    CopySpec withSvar; // the SVar exists, so the refusal is for AddSVars$ on an activated line
    ASSERT_TRUE(CopySpec::parse(ScriptAbility::parse("AB$ Clone | Cost$ T | ValidTgts$ Land | GainThisAbility$ True | "
                                                     "AddSVars$ X | Duration$ UntilEndOfTurn"),
                                {{"X", "Count$CardCounters.P1P1"}}, withSvar));
    EXPECT_EQ(withSvar.unsupported, (QStringList{"param:Clone.GainThisAbility", "param:Clone.AddSVars"}));
    // Without the parameter the activated Clone is unchanged.
    EXPECT_TRUE(landSupported("AB$ Clone | Cost$ T | ValidTgts$ Land"));
    EXPECT_FALSE(landSupported("DB$ Clone | ValidTgts$ Land | GainThisAbility$ True"));
}
