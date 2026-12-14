// StoreSVar: literal numbers and `Name/Plus.N` style updates are supported; other shapes stay manual.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList reasonsOf(const char *line, const QMap<QString, QString> *svars = nullptr)
{
    return checkAbilityLink(ScriptAbility::parse(QString::fromLatin1(line)), false, svars);
}
} // namespace

TEST(StoreSvar, NumberLiteralSupported)
{
    EXPECT_TRUE(reasonsOf("DB$ StoreSVar | SVar$ X | Type$ Number | Expression$ 0").isEmpty());
    EXPECT_TRUE(reasonsOf("DB$ StoreSVar | SVar$ X | Type$ Number | Expression$ -3").isEmpty());
}

TEST(StoreSvar, CountSvarArithmeticSupported)
{
    EXPECT_TRUE(reasonsOf("DB$ StoreSVar | SVar$ X | Type$ CountSVar | Expression$ X/Plus.1").isEmpty());
    EXPECT_TRUE(reasonsOf("DB$ StoreSVar | SVar$ N | Type$ CountSVar | Expression$ N/Times.2").isEmpty());
    EXPECT_TRUE(reasonsOf("DB$ StoreSVar | SVar$ N | Type$ CountSVar | Expression$ N/Minus.4").isEmpty());
}

TEST(StoreSvar, IgnoredAndCommonParamsAllowed)
{
    EXPECT_TRUE(
        reasonsOf("AB$ StoreSVar | Cost$ 1 | PrecostDesc$ Cost | CostDesc$ {1} | Planeswalker$ True | "
                  "ActivationZone$ Hand | AILogic$ Test | SpellDescription$ Set X | StackDescription$ SpellDesc | "
                  "SVar$ X | Type$ Number | Expression$ 2")
            .isEmpty());
}

TEST(StoreSvar, CountSvarChecksBaseSvarInFaceSvars)
{
    const QMap<QString, QString> validSvars{
        {QStringLiteral("Base"), QStringLiteral("Count$Valid Creature.YouCtrl")},
    };
    EXPECT_TRUE(
        reasonsOf("DB$ StoreSVar | SVar$ X | Type$ CountSVar | Expression$ Base/Plus.1", &validSvars).isEmpty());

    const QMap<QString, QString> emptySvars;
    EXPECT_FALSE(
        reasonsOf("DB$ StoreSVar | SVar$ X | Type$ CountSVar | Expression$ Missing/Plus.1", &emptySvars).isEmpty());

    const QMap<QString, QString> unsupportedSvars{
        {QStringLiteral("Bad"), QStringLiteral("Count$NoSuchCount")},
        {QStringLiteral("Tgt"), QStringLiteral("Targeted$CardPower")},
    };
    EXPECT_FALSE(
        reasonsOf("DB$ StoreSVar | SVar$ X | Type$ CountSVar | Expression$ Bad/Plus.1", &unsupportedSvars).isEmpty());
    EXPECT_FALSE(
        reasonsOf("DB$ StoreSVar | SVar$ X | Type$ CountSVar | Expression$ Tgt/Plus.1", &unsupportedSvars).isEmpty());

    const CardFace missingFace =
        CardScript::parse("Name:Missing Base\nTypes:Sorcery\n"
                          "A:SP$ StoreSVar | SVar$ X | Type$ CountSVar | Expression$ Y/Plus.1\n")
            .faces.first();
    EXPECT_FALSE(checkSupport(missingFace).abilities.first().reasons.isEmpty());

    const CardFace unsupportedFace =
        CardScript::parse("Name:Unsupported Base\nTypes:Sorcery\n"
                          "A:SP$ StoreSVar | SVar$ X | Type$ CountSVar | Expression$ Y/Plus.1\n"
                          "SVar:Y:Count$NoSuchCount\n")
            .faces.first();
    EXPECT_FALSE(checkSupport(unsupportedFace).abilities.first().reasons.isEmpty());

    const CardFace supportedFace =
        CardScript::parse("Name:Supported Base\nTypes:Sorcery\n"
                          "A:SP$ StoreSVar | SVar$ X | Type$ CountSVar | Expression$ Y/Plus.1 | SubAbility$ DBLife\n"
                          "SVar:Y:Count$Valid Creature.YouCtrl\n"
                          "SVar:X:Number$0\n"
                          "SVar:DBLife:DB$ GainLife | LifeAmount$ X\n")
            .faces.first();
    const FaceSupport supported = checkSupport(supportedFace);
    EXPECT_TRUE(supported.abilities.first().supported) << supported.abilities.first().reasons.join(',').toStdString();
}

TEST(StoreSvar, OtherShapesStayManual)
{
    EXPECT_FALSE(reasonsOf("DB$ StoreSVar | SVar$ | Type$ Number | Expression$ 0").isEmpty());
    EXPECT_FALSE(reasonsOf("DB$ StoreSVar | SVar$ 1X | Type$ Number | Expression$ 0").isEmpty());
    EXPECT_FALSE(reasonsOf("DB$ StoreSVar | SVar$ X | Type$ Calculate | Expression$ Y/Plus.1").isEmpty());
    EXPECT_FALSE(reasonsOf("DB$ StoreSVar | SVar$ X | Type$ CountSVar | Expression$ Y").isEmpty());
    EXPECT_FALSE(reasonsOf("DB$ StoreSVar | SVar$ X | Type$ Number | Expression$ Y").isEmpty());
    EXPECT_FALSE(reasonsOf("DB$ StoreSVar | SVar$ X | Type$ Number | Expression$ 0 | ConditionCheckSVar$ X").isEmpty());
    EXPECT_FALSE(reasonsOf("DB$ StoreSVar | SVar$ X | Type$ Number | Expression$ 0 | UnlessCost$ Y | UnlessPayer$ You")
                     .isEmpty());
}
