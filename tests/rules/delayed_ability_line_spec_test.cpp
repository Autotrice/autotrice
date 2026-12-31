// DELAYED-ABILITY-LINE: an `AB$` / `SP$ DelayedTrigger` line is read like the `DB$` form. CardScript::parse stores the
// trigger part of the line as a synthetic SVar; DelayedTriggerSpec finds it. Made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/effects/effect_static.h>

using namespace rules;

namespace
{
const char *kTrig = "SVar:TrigCopy:DB$ CopySpellAbility | Defined$ TriggeredSpellAbility | MayChooseTarget$ True\n";

CardFace faceOf(const QString &abilityLine, const QString &extra = QString())
{
    const CardScript script = CardScript::parse(QStringLiteral("Name:Test Card\nManaCost:1 R\nTypes:Instant\n") +
                                                abilityLine + QLatin1Char('\n') + extra + QLatin1String(kTrig));
    return script.faces.first();
}

DelayedTriggerSpec specOf(const CardFace &face, int index = 0)
{
    return DelayedTriggerSpec::parse(face.abilities[index], face.svars);
}
} // namespace

TEST(DelayedAbilityLineSpec, SpellFormIsSupportedAndGetsASyntheticSvar)
{
    const CardFace face = faceOf("A:SP$ DelayedTrigger | Cost$ 1 R | Mode$ SpellCast | ValidCard$ Instant,Sorcery | "
                                 "ValidActivatingPlayer$ You | ThisTurn$ True | Execute$ TrigCopy");
    const DelayedTriggerSpec spec = specOf(face);
    EXPECT_TRUE(spec.supported()) << spec.reasons.join(",").toStdString();
    EXPECT_FALSE(spec.svar.isEmpty());
    EXPECT_TRUE(spec.thisTurn);
    const ScriptAbility line = ScriptAbility::parse(face.svars.value(spec.svar));
    EXPECT_EQ(line.kind, QString("DB"));
    EXPECT_FALSE(line.has("Cost")) << "the ability's cost is not the trigger's";
}

TEST(DelayedAbilityLineSpec, ActivatedFormWithCostTargetAndSubAbilityIsSupported)
{
    const CardFace face =
        faceOf("A:AB$ DelayedTrigger | Cost$ T | ValidTgts$ Creature | TgtPrompt$ Choose | Mode$ SpellCast | "
               "ValidCard$ Instant | ValidActivatingPlayer$ You | ThisTurn$ True | Execute$ TrigCopy | "
               "SubAbility$ Gain",
               "SVar:Gain:DB$ GainLife | LifeAmount$ 1\n");
    const DelayedTriggerSpec spec = specOf(face);
    EXPECT_TRUE(spec.supported()) << spec.reasons.join(",").toStdString();
    const ScriptAbility line = ScriptAbility::parse(face.svars.value(spec.svar));
    EXPECT_FALSE(line.has("ValidTgts"));
    EXPECT_FALSE(line.has("SubAbility"));
    EXPECT_FALSE(line.has("TgtPrompt"));
}

TEST(DelayedAbilityLineSpec, UnreadFormsStayManualWithAReason)
{
    const CardFace badFilter = faceOf("A:SP$ DelayedTrigger | Mode$ SpellCast | ValidCard$ Instant.Bogus | "
                                      "ValidActivatingPlayer$ You | Execute$ TrigCopy");
    EXPECT_FALSE(specOf(badFilter).supported());
    const CardFace unknown = faceOf("A:SP$ DelayedTrigger | Mode$ SpellCast | Bogus$ X | Execute$ TrigCopy");
    EXPECT_TRUE(specOf(unknown).reasons.contains("param:DelayedTrigger.Bogus"));
    const CardFace noExec = faceOf("A:SP$ DelayedTrigger | Mode$ SpellCast | Execute$ Nope");
    EXPECT_FALSE(specOf(noExec).supported());
}

TEST(DelayedAbilityLineSpec, OtherLinesAddNoSvar)
{
    const CardFace plain = faceOf("A:SP$ GainLife | LifeAmount$ 2");
    EXPECT_EQ(plain.svars.size(), 1) << "only TrigCopy";
    const CardFace db = faceOf("A:SP$ GainLife | LifeAmount$ 1 | SubAbility$ D",
                               "SVar:D:DB$ DelayedTrigger | Mode$ SpellCast | Execute$ TrigCopy\n");
    // #2346: a DelayedTrigger in an SVar chain link gets the synthetic trigger SVar too (D, TrigCopy and it).
    EXPECT_EQ(db.svars.size(), 3);
    EXPECT_TRUE(db.svars.contains(rules::keywordSVar(u"DelayedAbilityLine")));
}

TEST(DelayedAbilityLineSpec, TwoIdenticalLinesShareOneSvarAndDifferentOnesDoNot)
{
    const CardFace face =
        faceOf("A:SP$ DelayedTrigger | Mode$ SpellCast | Execute$ TrigCopy",
               "A:AB$ DelayedTrigger | Cost$ 1 | Mode$ SpellCast | Execute$ TrigCopy\n"
               "A:AB$ DelayedTrigger | Cost$ 2 | Mode$ SpellCast | ThisTurn$ True | Execute$ TrigCopy\n");
    ASSERT_EQ(face.abilities.size(), 3);
    EXPECT_EQ(specOf(face, 0).svar, specOf(face, 1).svar);
    EXPECT_NE(specOf(face, 0).svar, specOf(face, 2).svar);
    EXPECT_EQ(face.svars.size(), 3);
}
