// K:etbCounter forms with a bare reminder-text fourth part, plus pins for the conditional forms that already parse.
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/etb_counter.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QMap<QString, QString> svars()
{
    return {{"X", "Count$xPaid"}, {"K", "Count$Kicked.2.0"}};
}

EtbCounter parse(const char *keyword)
{
    return EtbCounter::parse(QString::fromUtf8(keyword), svars());
}
} // namespace

TEST(EtbCounterFormsSpecTest, ReminderTextOnlyFourthPartIsUnconditional)
{
    const EtbCounter fixed = parse("etbCounter:P1P1:2:Elite Troops \xE2\x80\x94 CARDNAME enters with two counters.");
    EXPECT_TRUE(fixed.isValid()) << fixed.unsupported.join(",").toStdString();
    EXPECT_EQ(fixed.count, 2);
    EXPECT_TRUE(fixed.checkSvar.isEmpty());

    const EtbCounter amount = parse("etbCounter:P1P1:X:Elite Troops: for each creature that died this turn.");
    EXPECT_TRUE(amount.isValid());
    EXPECT_EQ(amount.countExpr, QStringLiteral("X"));
    EXPECT_TRUE(amount.checkSvar.isEmpty());
}

TEST(EtbCounterFormsSpecTest, ExistingNoConditionFormsStillWork)
{
    EXPECT_TRUE(parse("etbCounter:OIL:3:no Condition:It enters with oil.").isValid());
    const EtbCounter noSvar = parse("etbCounter:P1P1:Y:no condition:text"); // Y has no SVar here
    ASSERT_EQ(noSvar.unsupported.size(), 1);
    EXPECT_EQ(noSvar.unsupported[0], QStringLiteral("keyword:etbCounter.count"));
    EXPECT_TRUE(parse("etbCounter:P1P1:X::Rapid Regeneration").isValid());
}

TEST(EtbCounterFormsSpecTest, ConditionsStillParsed)
{
    const EtbCounter kicked = parse("etbCounter:P1P1:2:CheckSVar$ K:If kicked.");
    EXPECT_TRUE(kicked.isValid());
    EXPECT_EQ(kicked.checkSvar, QStringLiteral("K"));
    EXPECT_TRUE(parse("etbCounter:P1P1:1:Revolt$ True:Revolt text").isValid());
    EXPECT_TRUE(parse("etbCounter:P1P1:1:ValidCard$ Card.Self+escaped:text").isValid());
}

TEST(EtbCounterFormsSpecTest, UnsupportedStaysRefused)
{
    const EtbCounter bad = parse("etbCounter:P1P1:2:Bogus$ Thing:text");
    EXPECT_FALSE(bad.isValid());
    EXPECT_EQ(bad.unsupported, QStringList{QStringLiteral("keyword:etbCounter.condition")});
    EXPECT_FALSE(parse("etbCounter:EACH P1P1,Flying:1:no Condition:t").isValid());
    EXPECT_FALSE(parse("etbCounter:P1P1:2:CheckSVar$ Count$Presence_Dragon.1.0:t").isValid());
}

TEST(EtbCounterFormsSpecTest, FaceSupportAcceptsReminderTextLine)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:2\nTypes:Creature Bear\nPT:0/0\n"
                                        "K:etbCounter:P1P1:3:Elite Troops \xE2\x80\x94 enters with three counters.\n");
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    ASSERT_EQ(s.keywordLines.size(), 1);
    EXPECT_TRUE(s.keywordLines[0].parsed);
}

TEST(EtbCounterFormsSpecTest, BareUnknownConditionTokenIsRefused)
{
    const EtbCounter bare = parse("etbCounter:P1P1:2:Kicked");
    EXPECT_FALSE(bare.isValid());
    EXPECT_EQ(bare.unsupported, QStringList{QStringLiteral("keyword:etbCounter.condition")});
}

TEST(EtbCounterFormsSpecTest, DollarInReminderTextFailsClosed)
{
    // A `$` makes the part a condition candidate; "Elite" is no known key, so it is refused, not made unconditional.
    const EtbCounter c = parse("etbCounter:P1P1:2:Costs $ 2 more to cast.");
    EXPECT_FALSE(c.isValid());
    EXPECT_EQ(c.unsupported, QStringList{QStringLiteral("keyword:etbCounter.condition")});
}

TEST(EtbCounterFormsSpecTest, CountFormsPinned)
{
    // Pins: SVar/X count and a chosen/revealed value read through CheckSVar already parse.
    const EtbCounter x = parse("etbCounter:P1P1:X:no Condition:text");
    EXPECT_TRUE(x.isValid());
    EXPECT_EQ(x.countExpr, QStringLiteral("X"));
    const EtbCounter chosen = parse("etbCounter:P1P1:2:CheckSVar$ X:If a number was chosen.");
    EXPECT_TRUE(chosen.isValid());
    EXPECT_EQ(chosen.checkSvar, QStringLiteral("X"));
    // A counter-type given as a selector alias is not a plain type word and stays refused.
    EXPECT_FALSE(parse("etbCounter:EACH Creature.Other:1:no Condition:t").isValid());
}
