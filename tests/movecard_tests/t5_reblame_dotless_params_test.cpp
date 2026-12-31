// T5-REBLAME-DOTLESS-PARAMS: a parser that refuses a parameter names its API in the tag
// (`param:<Api>.<key>`, `token-param:Token.<key>`), so the coverage dump can blame the parser and later
// slices can size their work. Scripts are made-up cards.

#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/ability_grant.h>
#include <libcockatrice/rules/attack_restrict.h>
#include <libcockatrice/rules/block_count_grant.h>
#include <libcockatrice/rules/block_restrict.h>
#include <libcockatrice/rules/cant_attach.h>
#include <libcockatrice/rules/cant_prevent_static.h>
#include <libcockatrice/rules/cant_target.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/cast_restriction.h>
#include <libcockatrice/rules/combat_restriction.h>
#include <libcockatrice/rules/hand_size_static.h>
#include <libcockatrice/rules/keyword_grant.h>
#include <libcockatrice/rules/life_static.h>
#include <libcockatrice/rules/mana_ability.h>
#include <libcockatrice/rules/panharmonicon_static.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/static_condition.h>
#include <libcockatrice/rules/token_effect.h>
#include <libcockatrice/rules/untap_other_static.h>

using namespace rules;

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

namespace
{
ScriptAbility line(const char *text)
{
    return ScriptAbility::parse(QString::fromUtf8(text));
}

QStringList tokenReasons(const char *text)
{
    return TokenEffect::parse(line(text)).unsupported;
}
} // namespace

TEST(ReblameDotlessParams, TheAttributionKeepsTheFamilyPrefix)
{
    EXPECT_EQ(attributedParamReason(QStringLiteral("Draw"), QStringLiteral("param:NumCards")),
              QStringLiteral("param:Draw.NumCards"));
    EXPECT_EQ(attributedParamReason(QStringLiteral("Token"), QStringLiteral("token-param:XMin")),
              QStringLiteral("token-param:Token.XMin"));
    // Already named, not a parameter reason, or no API to name: unchanged.
    EXPECT_EQ(attributedParamReason(QStringLiteral("Draw"), QStringLiteral("param:Draw.NumCards")),
              QStringLiteral("param:Draw.NumCards"));
    EXPECT_EQ(attributedParamReason(QStringLiteral("Draw"), QStringLiteral("valid:Foo")), QStringLiteral("valid:Foo"));
    EXPECT_EQ(attributedParamReason(QString(), QStringLiteral("param:NumCards")), QStringLiteral("param:NumCards"));
}

TEST(ReblameDotlessParams, TokenParamsNameToken)
{
    EXPECT_EQ(tokenReasons("SP$ Token | TokenScript$ a | AtEOT$ Library"),
              QStringList{QStringLiteral("token-param:Token.AtEOT")});
    // One side alone is read since #3032: the token script prints the other (Urabrask's Forge, `*/1`).
    EXPECT_EQ(tokenReasons("SP$ Token | TokenScript$ a | TokenPower$ 3"), QStringList{});
    EXPECT_EQ(tokenReasons("SP$ Token | TokenScript$ a | TokenBlocking$ Targeted"),
              QStringList{QStringLiteral("token-param:Token.TokenBlocking")});
    // XMin$/XMax$ became generic link keys in #1865 (checkParams judges them for every API), so the Token reader no
    // longer names them; two keys it still refuses show that each reason names the API.
    EXPECT_EQ(tokenReasons("SP$ Token | TokenScript$ a | XMin$ 1 | XMax$ 3"), QStringList{});
    EXPECT_EQ(tokenReasons("SP$ Token | TokenScript$ a | LockTokenScript$ Maybe | TokenAttacking$ Bogus"),
              (QStringList{QStringLiteral("token-param:Token.LockTokenScript"),
                           QStringLiteral("token-param:Token.TokenAttacking")}));
}

TEST(ReblameDotlessParams, StaticParamsNameTheirApi)
{
    struct Case
    {
        const char *script;
        const char *reason;
        QStringList reasons;
    };
    const QList<Case> cases = {
        {"Mode$ CantAttack | ValidCard$ Creature | Bogus$ True", "param:CantAttack.Bogus",
         CombatRestriction::parse(line("Mode$ CantAttack | ValidCard$ Creature | Bogus$ True")).reasons},
        {"Mode$ CantTarget | ValidTarget$ Creature | Bogus$ True", "param:CantTarget.Bogus",
         CantTargetStatic::parse(line("Mode$ CantTarget | ValidTarget$ Creature | Bogus$ True")).reasons},
        {"Mode$ CantAttach | ValidCard$ Aura | Bogus$ True", "param:CantAttach.Bogus",
         CantAttachStatic::parse(line("Mode$ CantAttach | ValidCard$ Aura | Bogus$ True")).reasons},
        {"Mode$ CantPreventDamage | Bogus$ True", "param:CantPreventDamage.Bogus",
         CantPreventStatic::parse(line("Mode$ CantPreventDamage | Bogus$ True")).reasons},
        {"Mode$ AttackRestrict | MaxAttackers$ 1 | Bogus$ True", "param:AttackRestrict.Bogus",
         AttackRestrict::parse(line("Mode$ AttackRestrict | MaxAttackers$ 1 | Bogus$ True")).reasons},
        {"Mode$ BlockRestrict | MaxBlockers$ 1 | Bogus$ True", "param:BlockRestrict.Bogus",
         BlockRestrict::parse(line("Mode$ BlockRestrict | MaxBlockers$ 1 | Bogus$ True")).reasons},
        {"Mode$ CantBeCast | ValidCard$ Card | Bogus$ True", "param:CantBeCast.Bogus",
         CastRestrictionStatic::parse(line("Mode$ CantBeCast | ValidCard$ Card | Bogus$ True")).reasons},
        {"Mode$ Continuous | Affected$ Creature | AddKeyword$ Flying | Bogus$ True", "param:Continuous.Bogus",
         KeywordGrant::parse(line("Mode$ Continuous | Affected$ Creature | AddKeyword$ Flying | Bogus$ True"), {})
             .unsupported},
        {"Mode$ Continuous | Affected$ Creature | CanBlockAmount$ 1 | Bogus$ True", "param:Continuous.Bogus",
         BlockCountGrant::parse(line("Mode$ Continuous | Affected$ Creature | CanBlockAmount$ 1 | Bogus$ True"))
             .unsupported},
        {"Mode$ Continuous | Affected$ You | SetMaxHandSize$ 5 | Bogus$ True", "param:Continuous.Bogus",
         HandSizeStatic::parse(line("Mode$ Continuous | Affected$ You | SetMaxHandSize$ 5 | Bogus$ True")).reasons},
        {"Mode$ Continuous | Affected$ Card.Self | AddType$ Creature | Bogus$ True", "param:Continuous.Bogus",
         TypeGrant::parse(line("Mode$ Continuous | Affected$ Card.Self | AddType$ Creature | Bogus$ True"), {})
             .unsupported},
        {"Mode$ CantGainLife | ValidPlayer$ You | Bogus$ True", "param:CantGainLife.Bogus",
         LifeStatic::parse(line("Mode$ CantGainLife | ValidPlayer$ You | Bogus$ True")).reasons},
        {"Mode$ UntapOtherPlayer | ValidCard$ Land.YouCtrl | Bogus$ True", "param:UntapOtherPlayer.Bogus",
         UntapOtherStatic::parse(line("Mode$ UntapOtherPlayer | ValidCard$ Land.YouCtrl | Bogus$ True")).reasons},
        {"Mode$ Panharmonicon | ValidMode$ ChangesZone | ValidCard$ Creature | Bogus$ True",
         "param:Panharmonicon.Bogus",
         PanharmoniconStatic::parse(
             line("Mode$ Panharmonicon | ValidMode$ ChangesZone | ValidCard$ Creature | Bogus$ True"))
             .reasons},
        {"Mode$ Continuous | Affected$ Creature | AddAbility$ X | Bogus$ True", "param:Continuous.Bogus",
         AbilityGrant::parse(line("Mode$ Continuous | Affected$ Creature | AddAbility$ X | Bogus$ True"), CardFace{})
             .unsupported},
    };
    for (const Case &c : cases) {
        EXPECT_TRUE(c.reasons.contains(QString::fromLatin1(c.reason)))
            << c.script << ": " << c.reasons.join(',').toStdString();
        // No bare parameter tag is left for the parser's own API.
        EXPECT_FALSE(c.reasons.contains(QStringLiteral("param:Bogus"))) << c.script;
    }
}

TEST(ReblameDotlessParams, ConditionParamsNameTheAbilityThatCarriesThem)
{
    const QStringList reasons =
        StaticCondition::parseParams(line("Mode$ CantAttack | ValidCard$ Creature | Condition$ Bogus")).reasons;
    EXPECT_TRUE(reasons.contains(QStringLiteral("param:CantAttack.Condition"))) << reasons.join(',').toStdString();
    EXPECT_FALSE(reasons.contains(QStringLiteral("param:Condition")));
}

TEST(ReblameDotlessParams, ManaParamsNameMana)
{
    CardFace face;
    face.abilities.append(line("AB$ Mana | Cost$ T | Produced$ C | SubAbility$ NoSuchSVar"));
    const QList<ManaAbility> abilities = manaAbilities(face);
    ASSERT_EQ(abilities.size(), 1);
    EXPECT_TRUE(abilities[0].unsupported.contains(QStringLiteral("param:Mana.SubAbility")))
        << abilities[0].unsupported.join(',').toStdString();
}
