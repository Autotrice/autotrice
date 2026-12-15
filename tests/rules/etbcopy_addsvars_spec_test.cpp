// ETBReplacement Copy: Clone AddSVars$ names SVars of the cloner's own face. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/copy_spec.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
EtbCopySpec parseCopy(const char *cloneLine, const char *extra = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Creature Shapeshifter\nPT:0/0\n"
                                        "K:ETBReplacement:Copy:DBCopy:Optional\nSVar:DBCopy:") +
                         QString::fromLatin1(cloneLine) + QLatin1Char('\n') + QString::fromLatin1(extra);
    static CardScript script;
    script = CardScript::parse(text);
    return EtbCopySpec::parse(script.faces[0]);
}
} // namespace

TEST(EtbcopyAddsvarsSpecTest, AddSVarsReadable)
{
    const EtbCopySpec s =
        parseCopy("DB$ Clone | Choices$ Creature.Other | AddSVars$ Trig | AddKeywords$ Haste", "SVar:Trig:DB$ Draw\n");
    EXPECT_TRUE(s.isReadable()) << s.unsupported.join(",").toStdString();
    EXPECT_EQ(s.clone.addSVars, QStringList{QStringLiteral("Trig")});
    EXPECT_EQ(s.clone.addKeywords, QStringList{QStringLiteral("Haste")});
}

TEST(EtbcopyAddsvarsSpecTest, SeveralNamesKeepOrderAndDedupe)
{
    const EtbCopySpec s =
        parseCopy("DB$ Clone | Choices$ Creature.Other | AddSVars$ A, B,A", "SVar:A:DB$ Draw\nSVar:B:DB$ Draw\n");
    EXPECT_TRUE(s.isReadable()) << s.unsupported.join(",").toStdString();
    EXPECT_EQ(s.clone.addSVars, (QStringList{QStringLiteral("A"), QStringLiteral("B")}));
}

TEST(EtbcopyAddsvarsSpecTest, AddSVarsStopsReportingOldReasons)
{
    const EtbCopySpec s = parseCopy("DB$ Clone | Choices$ Creature.Other | AddSVars$ Trig", "SVar:Trig:DB$ Draw\n");
    EXPECT_FALSE(s.unsupported.contains(QStringLiteral("etbcopy:param:AddSVars")));
    EXPECT_FALSE(s.unsupported.contains(QStringLiteral("etbcopy:param:Clone.AddSVars")));
}

TEST(EtbcopyAddsvarsSpecTest, UndefinedOrMalformedSVarStaysManual)
{
    EXPECT_FALSE(parseCopy("DB$ Clone | Choices$ Creature.Other | AddSVars$ Missing").isReadable());
    EXPECT_FALSE(parseCopy("DB$ Clone | Choices$ Creature.Other | AddSVars$ ", "").isReadable());
    EXPECT_FALSE(
        parseCopy("DB$ Clone | Choices$ Creature.Other | AddSVars$ Trig$X", "SVar:Trig$X:DB$ Draw\n").isReadable());
}

TEST(EtbcopyAddsvarsSpecTest, OtherUnreadableParamsStillRefuse)
{
    const EtbCopySpec s =
        parseCopy("DB$ Clone | Choices$ Creature.Other | AddSVars$ Trig | AddTriggers$ Trig", "SVar:Trig:DB$ Draw\n");
    EXPECT_FALSE(s.isReadable());
    EXPECT_TRUE(s.unsupported.contains(QStringLiteral("etbcopy:param:AddTriggers")));
}

TEST(EtbcopyAddsvarsSpecTest, PlainCloneUnchanged)
{
    const EtbCopySpec s = parseCopy("DB$ Clone | Choices$ Creature.Other");
    EXPECT_TRUE(s.isReadable());
    EXPECT_TRUE(s.clone.addSVars.isEmpty());
}

TEST(EtbcopyAddsvarsSpecTest, GenericCloneStillRefusesAddSVars)
{
    // Only the ETBReplacement form keeps the SVars; an ability line's Clone has nowhere to put them.
    CopySpec spec;
    QMap<QString, QString> svars;
    svars.insert(QStringLiteral("X"), QStringLiteral("DB$ Draw"));
    ASSERT_TRUE(
        CopySpec::parse(ScriptAbility::parse("DB$ Clone | Choices$ Creature.Other | AddSVars$ X"), svars, spec));
    EXPECT_FALSE(spec.isSupported());
}

TEST(EtbcopyAddsvarsSpecTest, CheckSupportAgrees)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Creature Shapeshifter\nPT:0/0\n"
                                        "K:ETBReplacement:Copy:DBCopy:Optional\n"
                                        "SVar:DBCopy:DB$ Clone | Choices$ Creature.Other | AddSVars$ Trig\n"
                                        "SVar:Trig:DB$ Draw\n");
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    ASSERT_EQ(s.keywordLines.size(), 1);
    EXPECT_TRUE(s.keywordLines[0].parsed) << s.keywordLines[0].reasons.join(",").toStdString();
}
