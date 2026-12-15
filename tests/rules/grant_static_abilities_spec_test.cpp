// Animate staticAbilities$: a Continuous static that gives the animated permanent itself keywords is taken as
// Keywords$; every other granted static stays manual as grants:staticAbilities. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/animate_spec.h>
#include <libcockatrice/rules/card_script.h>

using namespace rules;

namespace
{
AnimateSpec parse(const char *line, const QMap<QString, QString> &svars = {})
{
    return AnimateSpec::parse(ScriptAbility::parse(QString::fromUtf8(line)), svars);
}

const char *kAnimate = "AB$ Animate | Defined$ Self | Types$ Creature | staticAbilities$ St";
} // namespace

TEST(GrantStaticAbilitiesSpecTest, KeywordStaticOnSelfIsGranted)
{
    const AnimateSpec s = parse(kAnimate, {{"St", "Mode$ Continuous | Affected$ Card.Self | AddKeyword$ Flying"}});
    EXPECT_TRUE(s.isSupported()) << s.unsupported.join(",").toStdString();
    EXPECT_EQ(s.keywords, QStringList{"Flying"});
    const AnimateSpec d = parse(kAnimate, {{"St", "Mode$ Continuous | AffectedDefined$ Self | AddKeyword$ Haste | "
                                                  "Description$ It has haste."}});
    EXPECT_TRUE(d.isSupported()) << d.unsupported.join(",").toStdString();
    EXPECT_EQ(d.keywords, QStringList{"Haste"});
}

TEST(GrantStaticAbilitiesSpecTest, SeveralStaticsAndKeywordsMerge)
{
    const AnimateSpec s = parse("AB$ Animate | Defined$ Self | staticAbilities$ A, B | Keywords$ Flying",
                                {{"A", "Mode$ Continuous | Affected$ Card.Self | AddKeyword$ Haste"},
                                 {"B", "Mode$ Continuous | Affected$ Card.Self | AddKeyword$ Flying & Trample"}});
    EXPECT_TRUE(s.isSupported()) << s.unsupported.join(",").toStdString();
    EXPECT_TRUE(s.keywords.contains("Haste"));
    EXPECT_TRUE(s.keywords.contains("Trample"));
    EXPECT_EQ(s.keywords.count("Flying"), 1);
}

TEST(GrantStaticAbilitiesSpecTest, OtherStaticsStayManual)
{
    // Not just keywords for itself.
    for (const char *line : {"Mode$ Continuous | Affected$ Card.Self | AddPower$ 2",
                             "Mode$ Continuous | Affected$ Creature.YouCtrl | AddKeyword$ Flying",
                             "Mode$ Continuous | Affected$ Card.Self | AddKeyword$ Flying | Condition$ PlayerTurn",
                             "Mode$ Continuous | AddKeyword$ Flying", "Mode$ CantBlockBy | ValidAttacker$ Creature"}) {
        const AnimateSpec s = parse(kAnimate, {{"St", QString::fromUtf8(line)}});
        EXPECT_TRUE(s.unsupported.contains("grants:staticAbilities")) << line;
    }
    EXPECT_TRUE(parse(kAnimate).unsupported.contains("svar-missing:St"));
    // An unsupported keyword is refused with the keyword's own reason.
    EXPECT_FALSE(parse(kAnimate, {{"St", "Mode$ Continuous | Affected$ Card.Self | AddKeyword$ Ward:PayLife<2>"}})
                     .isSupported());
}
