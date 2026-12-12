// Made-up Forge-syntax cards: a granted trigger beside keyword, P/T and type grants, with its AddSVar$ hints.

#include <gtest/gtest.h>
#include <libcockatrice/rules/ability_grant.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/keyword_grant.h>
#include <libcockatrice/rules/mana_ability.h>
#include <libcockatrice/rules/pt_static.h>

using namespace rules;

namespace
{
CardFace blade(const char *grant)
{
    const QByteArray text = QByteArray("Name:Test Blade\nManaCost:2\nTypes:Artifact Equipment\n"
                                       "S:Mode$ Continuous | AffectedDefined$ Equipped | Affected$ Creature | ") +
                            grant +
                            " | AddTrigger$ AttackTrig | AddSVar$ AE\n"
                            "SVar:AttackTrig:Mode$ Attacks | ValidCard$ Card.Self | Execute$ TrigGain\n"
                            "SVar:TrigGain:DB$ GainLife | LifeAmount$ 1\n"
                            "SVar:AE:SVar:HasAttackEffect:TRUE\n";
    return CardScript::parse(QString::fromUtf8(text)).faces.value(0);
}

void expectFullyRead(const CardFace &f)
{
    const ScriptAbility line = f.statics.value(0);
    EXPECT_TRUE(AbilityGrant::parse(line, f).runs);
    const QStringList reasons = checkStaticLine(f, line);
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(",").toStdString();
}
} // namespace

TEST(GrantAddTrigger, BesideKeywordAndPower)
{
    const CardFace f = blade("AddPower$ 2 | AddKeyword$ Vigilance");
    expectFullyRead(f);
    EXPECT_TRUE(KeywordGrant::parse(f.statics.value(0), f.svars).unsupported.isEmpty());
    EXPECT_EQ(PtStatic::parse(f.statics.value(0), f.svars).kind, PtStatic::Additive);
}

TEST(GrantAddTrigger, BesideSetPowerAndToughness)
{
    const CardFace f = blade("SetPower$ 8 | SetToughness$ 8");
    expectFullyRead(f);
    EXPECT_EQ(PtStatic::parse(f.statics.value(0), f.svars).kind, PtStatic::Set);
}

TEST(GrantAddTrigger, BesideAddedType)
{
    const CardFace f = blade("AddType$ Cleric");
    expectFullyRead(f);
    EXPECT_TRUE(TypeGrant::parse(f.statics.value(0), f.svars).supported());
}
