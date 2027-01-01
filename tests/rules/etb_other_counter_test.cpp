// ETBReplacement:Other counter lines and the keyword check that recognises them.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/etb_counter.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

TEST(EtbOtherCounter, ParsesOtherCounterLineAndSupportsCard)
{
    QMap<QString, QString> svars;
    svars["AddExtraCounter"] = "DB$ PutCounter | ETB$ True | Defined$ ReplacedCard | CounterType$ P1P1 | CounterNum$ 1";
    const EtbOtherCounter c = EtbOtherCounter::parse(
        "ETBReplacement:Other:AddExtraCounter:Mandatory:Battlefield:Creature.ChosenType+Other+YouCtrl", svars);
    EXPECT_TRUE(c.isValid());
    EXPECT_EQ(c.type, QStringLiteral("P1P1"));
    EXPECT_EQ(c.count, 1);
    EXPECT_EQ(c.selector, QStringLiteral("Creature.ChosenType+Other+YouCtrl"));

    const CardScript script =
        CardScript::parse("Name:Test Banner Bear\nManaCost:2\nTypes:Artifact Creature Shapeshifter\nPT:2/1\n"
                          "K:ETBReplacement:Other:AddExtraCounter:Mandatory:Battlefield:Creature.Other+YouCtrl\n"
                          "SVar:AddExtraCounter:DB$ PutCounter | ETB$ True | Defined$ ReplacedCard | "
                          "CounterType$ P1P1 | CounterNum$ 1\n");
    ASSERT_EQ(script.faces.size(), 1);
    const FaceSupport support = checkSupport(script.faces.first());
    ASSERT_EQ(support.keywordLines.size(), 1);
    EXPECT_TRUE(support.keywordLines.first().parsed);
    EXPECT_TRUE(support.keywordLines.first().reasons.isEmpty());
}

TEST(EtbOtherCounter, ChooseLineIsNotCounterLine)
{
    QMap<QString, QString> svars;
    svars["ChooseCT"] = "DB$ ChooseType | Type$ Creature";
    EXPECT_FALSE(EtbOtherCounter::parse("ETBReplacement:Other:ChooseCT", svars).present);
}

TEST(EtbOtherCounter, OptionalAndExtraPutCounterParamsStayManual)
{
    QMap<QString, QString> svars;
    svars["A"] = "DB$ PutCounter | ETB$ True | Defined$ ReplacedCard | CounterType$ P1P1 | CounterNum$ 1";
    EXPECT_FALSE(
        EtbOtherCounter::parse("ETBReplacement:Other:A:Optional:Battlefield:Creature.YouCtrl", svars).isValid());

    for (const char *extra : {"SubAbility$ DBGain", "Condition$ Blessing", "CheckSVar$ X",
                              "IsPresent$ Creature.YouCtrl", "ValidCard$ Creature.YouCtrl", "Optional$ True"}) {
        QMap<QString, QString> badSvars;
        badSvars["AddExtraCounter"] =
            QStringLiteral(
                "DB$ PutCounter | ETB$ True | Defined$ ReplacedCard | CounterType$ P1P1 | CounterNum$ 1 | %1")
                .arg(QLatin1String(extra));
        const EtbOtherCounter parsed = EtbOtherCounter::parse(
            "ETBReplacement:Other:AddExtraCounter:Mandatory:Battlefield:Creature.Other+YouCtrl", badSvars);
        EXPECT_FALSE(parsed.isValid()) << extra;
        EXPECT_TRUE(parsed.unsupported.contains(QStringLiteral("keyword:ETBReplacement.variant"))) << extra;
    }

    const CardScript badScript = CardScript::parse(
        "Name:Test Extra Param Aura\nManaCost:2\nTypes:Enchantment\n"
        "K:ETBReplacement:Other:AddExtraCounter:Mandatory:Battlefield:Creature.YouCtrl\n"
        "SVar:AddExtraCounter:DB$ PutCounter | ETB$ True | Defined$ ReplacedCard | CounterType$ P1P1 | "
        "CounterNum$ 1 | SubAbility$ DBDraw\nSVar:DBDraw:DB$ Draw | NumCards$ 1\n");
    ASSERT_EQ(badScript.faces.size(), 1);
    const FaceSupport badSupport = checkSupport(badScript.faces.first());
    ASSERT_EQ(badSupport.keywordLines.size(), 1);
    EXPECT_FALSE(badSupport.keywordLines.first().parsed);
    EXPECT_TRUE(badSupport.keywordLines.first().reasons.contains(QStringLiteral("keyword:ETBReplacement.variant")));
}

// #4901: the lines as the real cards have them.
TEST(EtbOtherCounter, DescriptionTextAndCountedAmountsAreRead)
{
    const auto parsed = [](const QString &number, const QString &amount = {}, const QString &extra = {}) {
        QMap<QString, QString> svars;
        svars["AddExtraCounter"] = QStringLiteral("DB$ PutCounter | ETB$ True | Defined$ ReplacedCard | CounterType$ "
                                                  "P1P1 | CounterNum$ %1%2 | SpellDescription$ Each other creature.")
                                       .arg(number, extra);
        svars["X"] = amount;
        return EtbOtherCounter::parse(
            "ETBReplacement:Other:AddExtraCounter:Mandatory:Battlefield:Creature.Other+YouCtrl", svars);
    };
    const EtbOtherCounter one = parsed("1"); // Renata, Called to the Hunt
    EXPECT_TRUE(one.isValid());
    EXPECT_EQ(one.count, 1);
    EXPECT_TRUE(one.countExpr.isEmpty());
    const EtbOtherCounter angels = parsed("X", "Count$Valid Angel.YouCtrl"); // Giada, Font of Hope
    EXPECT_TRUE(angels.isValid());
    EXPECT_EQ(angels.count, 0);
    EXPECT_EQ(angels.countExpr, QStringLiteral("X"));
    EXPECT_TRUE(parsed("X", "Count$CardToughness").isValid()); // Arwen, Weaver of Hope

    // About the entering card: Thunderous Velocipede, Coin of Mastery.
    EXPECT_FALSE(parsed("X", "Count$Compare ReplacedCard$CardManaCost LE4.1.3").isValid());
    EXPECT_FALSE(parsed("X", "ReplacedCard$CastTotalManaSpent Artifact").isValid());
    // The entering land creature would count itself: Bioengineered Future.
    EXPECT_FALSE(parsed("X", "Count$ThisTurnEntered_Battlefield_Land.YouCtrl").isValid());
    EXPECT_TRUE(parsed("X", "Count$ThisTurnEntered_Graveyard_from_Battlefield_Creature.YouCtrl").isValid()); // Gorma
    EXPECT_FALSE(parsed("X", "Count$NoSuchAmount").isValid());
    EXPECT_FALSE(parsed("0").isValid());
    EXPECT_FALSE(parsed("1", {}, " | ConditionCheckSVar$ X").isValid()); // Vampire Socialite
}

TEST(EtbOtherCounter, SelectorsTheServerCannotJudgeAsACreatureEntersStayManual)
{
    QMap<QString, QString> svars;
    svars["A"] = "DB$ PutCounter | ETB$ True | Defined$ ReplacedCard | CounterType$ P1P1 | CounterNum$ 1";
    for (const char *selector : {"Creature.faceDown+YouCtrl",                       // Veiled Ascension
                                 "Creature.!token+YouCtrl+!wasCastFromYourHand"}) { // Venser, Visionary Traveler
        const EtbOtherCounter parsed = EtbOtherCounter::parse(
            QStringLiteral("ETBReplacement:Other:A:Mandatory:Battlefield:") + QLatin1String(selector), svars);
        EXPECT_TRUE(parsed.unsupported.contains(QStringLiteral("keyword:ETBReplacement.selector"))) << selector;
    }
}
