// t8-633: X binding in value comparisons. A Seek `Type$ Card.cmcEQY` where Y is the greatest mana value in the
// library at or under X (Runecarved Obelisk, Cerise, Slayer of Fear). Scripts are made-up copies of the Forge shapes.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/count_expr.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList reasonsFor(const QString &script)
{
    const FaceSupport support = checkSupport(CardScript::parse(script).faces[0]);
    QStringList out;
    for (const AbilitySupport &ability : support.abilities) {
        out.append(ability.reasons);
    }
    out.removeDuplicates();
    return out;
}

const QMap<QString, QString> kSvars = {{"Y", "Count$ValidLibrary Card.YouOwn+cmcLEX$GreatestCardManaCost"},
                                       {"X", "Count$CardCounters.CHARGE"}};

CardFacts libraryCard(int cmc)
{
    CardFacts f;
    f.typesKnown = true;
    f.types = {"Creature"};
    f.cmcKnown = true;
    f.cmc = cmc;
    f.ownerKnown = true;
    f.youOwn = true;
    return f;
}
} // namespace

TEST(T8633XBinding, ActivatedSeekHighestManaValueUnderXIsRead)
{
    const QString script = QStringLiteral("Name:Test Obelisk\nManaCost:4\nTypes:Artifact\n"
                                          "A:AB$ Seek | Cost$ T Sac<1/CARDNAME> | Type$ Card.cmcEQY\n"
                                          "SVar:Y:Count$ValidLibrary Card.YouOwn+cmcLEX$GreatestCardManaCost\n"
                                          "SVar:X:Count$CardCounters.CHARGE\n");
    const QStringList reasons = reasonsFor(script);
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(",").toStdString();
}

TEST(T8633XBinding, TriggeredSeekWithLifeGainedXIsRead)
{
    const QString script = QStringLiteral("Name:Test Cerise\nManaCost:3 W W\nTypes:Creature Human\nPT:5/5\n"
                                          "T:Mode$ Phase | Phase$ Main | PhaseCount$ 2 | ValidPlayer$ You | "
                                          "CheckSVar$ X | TriggerZones$ Battlefield | Execute$ TrigSeek\n"
                                          "SVar:TrigSeek:DB$ Seek | Type$ Card.cmcEQY\n"
                                          "SVar:X:Count$LifeYouGainedThisTurn\n"
                                          "SVar:Y:Count$ValidLibrary Card.YouOwn+cmcLEX$GreatestCardManaCost\n");
    const QStringList reasons = reasonsFor(script);
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(",").toStdString();
}

TEST(T8633XBinding, SeekWithoutTheCountStaysManual)
{
    const QString script = QStringLiteral("Name:Test Obelisk\nManaCost:4\nTypes:Artifact\n"
                                          "A:AB$ Seek | Cost$ T Sac<1/CARDNAME> | Type$ Card.cmcEQY\n"
                                          "SVar:X:Count$CardCounters.CHARGE\n");
    EXPECT_FALSE(reasonsFor(script).isEmpty());
}

TEST(T8633XBinding, GreatestOfAnotherStatOrZoneStaysManual)
{
    QMap<QString, QString> svars = kSvars;
    svars["Y"] = "Count$ValidLibrary Card.YouOwn+cmcLEX$GreatestCardColor";
    EXPECT_FALSE(CountExpr::parseAmount("Y", svars).isSupported());
    svars["Y"] = "Count$ValidLibrary Card.OppOwn+cmcLEX$GreatestCardManaCost";
    EXPECT_FALSE(CountExpr::parseAmount("Y", svars).isSupported());
}

TEST(T8633XBinding, GreatestUnderXIsEvaluated)
{
    const CountExpr y = CountExpr::parseAmount("Y", kSvars);
    ASSERT_TRUE(y.isSupported());
    BoardView board;
    board.yourLibrary = QList<CardFacts>{libraryCard(1), libraryCard(3), libraryCard(5), libraryCard(2)};
    board.sourceCounters = QMap<QString, int>{{"CHARGE", 4}};
    EXPECT_EQ(y.evaluate(board), 3);
    board.sourceCounters = QMap<QString, int>{{"CHARGE", 0}};
    EXPECT_EQ(y.evaluate(board), 0);
    board.sourceCounters = QMap<QString, int>{{"CHARGE", 9}};
    EXPECT_EQ(y.evaluate(board), 5);
    // The library is not listed: unknown, never 0.
    board.yourLibrary.reset();
    EXPECT_FALSE(y.evaluate(board).has_value());
}
