// StoreSVar: Type$ Count / Calculate / Targeted support checks.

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

TEST(StoreSvarForms, CountSupported)
{
    const QMap<QString, QString> svars{{QStringLiteral("Y"), QStringLiteral("Count$Valid Creature.YouCtrl")}};
    EXPECT_TRUE(reasonsOf("DB$ StoreSVar | SVar$ X | Type$ Count | Expression$ Y", &svars).isEmpty());
    EXPECT_TRUE(reasonsOf("DB$ StoreSVar | SVar$ X | Type$ Count | Expression$ 3").isEmpty());
    EXPECT_FALSE(reasonsOf("DB$ StoreSVar | SVar$ X | Type$ Count | Expression$ Missing", &svars).isEmpty());
    EXPECT_FALSE(reasonsOf("DB$ StoreSVar | SVar$ X | Type$ Count | Expression$ ").isEmpty());
}

TEST(StoreSvarForms, CalculateSupported)
{
    const QMap<QString, QString> svars{{QStringLiteral("Y"), QStringLiteral("Count$Valid Creature.YouCtrl")}};
    EXPECT_TRUE(reasonsOf("DB$ StoreSVar | SVar$ X | Type$ Calculate | Expression$ Y/Plus.1", &svars).isEmpty());
    EXPECT_TRUE(reasonsOf("DB$ StoreSVar | SVar$ X | Type$ Calculate | Expression$ Y/Times.Y", &svars).isEmpty());
    EXPECT_FALSE(reasonsOf("DB$ StoreSVar | SVar$ X | Type$ Calculate | Expression$ Y/Div.2", &svars).isEmpty());
    EXPECT_FALSE(reasonsOf("DB$ StoreSVar | SVar$ X | Type$ Calculate | Expression$ Z/Plus.1", &svars).isEmpty());
}

TEST(StoreSvarForms, TargetedSupported)
{
    const QMap<QString, QString> svars{{QStringLiteral("T"), QStringLiteral("Targeted$CardPower")}};
    EXPECT_TRUE(reasonsOf("DB$ StoreSVar | SVar$ X | Type$ Targeted | Expression$ T", &svars).isEmpty());
    EXPECT_FALSE(reasonsOf("DB$ StoreSVar | SVar$ X | Type$ Count | Expression$ T", &svars).isEmpty());
}
