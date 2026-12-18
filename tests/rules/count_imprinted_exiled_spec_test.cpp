// P2b-rest: Imprinted$ and Exiled$ list counts (the imprinted cards of the source, the cards an ExileFromGrave cost
// exiled), and TriggerCount$Result on a RolledDieOnce trigger.
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/count_expr.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
bool supported(const char *ability, const char *extra = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ") +
                         QString::fromLatin1(ability) + QLatin1Char('\n') + QString::fromLatin1(extra);
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return s.abilities.size() == 1 && s.abilities[0].supported;
}

/// The support entry of the T: line of a made-up permanent.
AbilitySupport triggerSupport(const char *lines)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Artifact\n") + QString::fromLatin1(lines);
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    for (const AbilitySupport &entry : s.abilities) {
        if (entry.source == QLatin1String("T:0")) {
            return entry;
        }
    }
    return {};
}

CountExpr parse(const char *text)
{
    return CountExpr::parseAmount(QString::fromLatin1(text), {});
}

CardFacts permanent(int cmc, int power, bool mine)
{
    CardFacts card;
    card.typesKnown = true;
    card.types = {"Creature"};
    card.cmcKnown = true;
    card.cmc = cmc;
    card.powerKnown = true;
    card.power = power;
    card.ownerKnown = true;
    card.youOwn = mine;
    card.youControl = mine;
    card.tokenKnown = true;
    card.isToken = false;
    return card;
}
} // namespace

// The imprinted cards of the source feed Imprinted$Amount / CardManaCost / Valid, beside Count$ImprintedSize.
TEST(CountImprintedExiledSpecTest, ImprintedListCountsReadTheSource)
{
    const CountExpr size = parse("Count$ImprintedSize");
    const CountExpr amount = parse("Imprinted$Amount");
    const CountExpr cmc = parse("Imprinted$CardManaCost");
    const CountExpr power = parse("Imprinted$CardPower");
    const CountExpr greatest = parse("Imprinted$GreatestCardManaCost");
    const CountExpr valid = parse("Imprinted$Valid Creature.YouOwn");
    for (const CountExpr *expr : {&size, &amount, &cmc, &power, &greatest, &valid}) {
        ASSERT_TRUE(expr->isSupported());
    }

    BoardView board;
    EXPECT_EQ(size.evaluate(board), std::nullopt); // the server didn't say what is imprinted: manual
    EXPECT_EQ(cmc.evaluate(board), std::nullopt);
    board.imprinted = QList<CardFacts>{};
    EXPECT_EQ(size.evaluate(board), 0); // an empty imprint list is a real zero
    EXPECT_EQ(cmc.evaluate(board), 0);
    EXPECT_EQ(greatest.evaluate(board), 0);

    board.imprinted = QList<CardFacts>{permanent(2, 3, true), permanent(5, 1, false)};
    EXPECT_EQ(size.evaluate(board), 2);
    EXPECT_EQ(amount.evaluate(board), 2);
    EXPECT_EQ(cmc.evaluate(board), 7);
    EXPECT_EQ(power.evaluate(board), 4);
    EXPECT_EQ(greatest.evaluate(board), 5);
    EXPECT_EQ(valid.evaluate(board), 1) << "only the card this player owns matches Creature.YouOwn";

    // A card whose mana value is unknown keeps the sum manual instead of guessing.
    CardFacts hidden;
    hidden.typesKnown = false;
    board.imprinted->append(hidden);
    EXPECT_EQ(amount.evaluate(board), 3);
    EXPECT_EQ(cmc.evaluate(board), std::nullopt);
}

// The cards an ExileFromGrave cost exiled feed Exiled$Amount / CardPower / CardManaCost, including the Count$ form.
TEST(CountImprintedExiledSpecTest, ExiledListCountsReadThePaidCards)
{
    const CountExpr amount = parse("Exiled$Amount");
    const CountExpr power = parse("Exiled$CardPower");
    const CountExpr cmc = parse("Count$Exiled$CardManaCost");
    const CountExpr valid = parse("Exiled$Valid Creature");
    for (const CountExpr *expr : {&amount, &power, &cmc, &valid}) {
        ASSERT_TRUE(expr->isSupported());
    }

    BoardView board;
    EXPECT_EQ(amount.evaluate(board), std::nullopt); // the server did not pay that cost: manual
    board.paidExiled = QList<CardFacts>{permanent(4, 2, true), permanent(1, 5, true)};
    EXPECT_EQ(amount.evaluate(board), 2);
    EXPECT_EQ(power.evaluate(board), 7);
    EXPECT_EQ(cmc.evaluate(board), 5);
    EXPECT_EQ(valid.evaluate(board), 2);
}

// The chain of an ability whose amount reads what its ExileFromGrave cost exiled is supported.
TEST(CountImprintedExiledSpecTest, ExileFromGraveCostFeedsTheChain)
{
    EXPECT_TRUE(supported("Draw | NumCards$ X | Cost$ ExileFromGrave<1/Card>",
                          "SVar:X:Exiled$CardManaCost\n"));
    EXPECT_TRUE(supported("Draw | NumCards$ X | Cost$ ExileFromGrave<1/Card>",
                          "SVar:X:Count$Exiled$CardPower\n"));
    // The same memory read without a cost that records it stays manual at resolve, not at parse time.
    EXPECT_TRUE(supported("Draw | NumCards$ X", "SVar:X:Exiled$CardManaCost\n"));
}

// A trigger that reads TriggerCount$Result is supported when the event carries a roll result: RolledDie and
// RolledDieOnce (the event's number is the die, or the total of the whole roll).
TEST(CountImprintedExiledSpecTest, RolledDieOnceCarriesTheTriggerResult)
{
    const AbilitySupport once = triggerSupport("T:Mode$ RolledDieOnce | ValidPlayer$ You | Execute$ TrigToken\n"
                                               "SVar:TrigToken:DB$ Token | TokenAmount$ X | TokenScript$ w_1_1_herd\n"
                                               "SVar:X:TriggerCount$Result\n");
    EXPECT_TRUE(once.supported) << once.reasons.join(", ").toStdString();

    const AbilitySupport die = triggerSupport("T:Mode$ RolledDie | ValidPlayer$ You | Execute$ TrigToken\n"
                                              "SVar:TrigToken:DB$ Token | TokenAmount$ X | TokenScript$ w_1_1_herd\n"
                                              "SVar:X:TriggerCount$Result\n");
    EXPECT_TRUE(die.supported) << die.reasons.join(", ").toStdString();

    // A trigger that carries no result keeps it manual.
    const AbilitySupport scry = triggerSupport("T:Mode$ Scry | ValidPlayer$ You | Execute$ TrigToken\n"
                                               "SVar:TrigToken:DB$ Token | TokenAmount$ X | TokenScript$ w_1_1_herd\n"
                                               "SVar:X:TriggerCount$Result\n");
    EXPECT_FALSE(scry.supported);
}

// TriggerObjectsAttackers$Valid filters the declaration's attackers; outside an attack trigger it stays manual.
TEST(CountImprintedExiledSpecTest, AttackersValidFiltersTheDeclaration)
{
    const CountExpr valid = parse("TriggerObjectsAttackers$Valid Creature.!token");
    const CountExpr twice = CountExpr::parseAmount(QStringLiteral("TriggerObjectsAttackers$Valid Creature.!token/Twice"), {});
    ASSERT_TRUE(valid.isSupported());
    ASSERT_TRUE(twice.isSupported());
    EXPECT_TRUE(valid.usesTriggerAttackerCount());

    BoardView board;
    EXPECT_EQ(valid.evaluate(board), std::nullopt); // no attack event in scope: manual
    board.triggeredAttackers = QList<CardFacts>{};
    EXPECT_EQ(valid.evaluate(board), 0); // a known empty declaration is a real zero
    CardFacts creature = permanent(0, 1, true);
    CardFacts token = creature;
    token.tokenKnown = true;
    token.isToken = true;
    board.triggeredAttackers = QList<CardFacts>{creature, creature, token};
    EXPECT_EQ(valid.evaluate(board), 2) << "the token is filtered out";
    EXPECT_EQ(twice.evaluate(board), 4) << "Twice doubles the two matching creatures";
}

// The P2b heads that need state the server does not track stay refused with their own reason.
TEST(CountImprintedExiledSpecTest, RemainingP2bHeadsStayManual)
{
    EXPECT_FALSE(parse("Count$Emerged.T.1").isSupported()); // needs emerge state (the sacrificed creature)
}
