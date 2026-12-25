// t8-698-loop-replan: Repeat stop checks that read a planned set against itself (Grindstone, Sphinx's Tutelage).
// Scripts are made-up cards in the shape of the real ones.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/count_expr.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList reasonsOf(const QString &check)
{
    const QString text =
        QStringLiteral("Name:Test\nManaCost:1\nTypes:Artifact\n"
                       "A:AB$ Repeat | Cost$ T | ValidTgts$ Player | RepeatSubAbility$ DBClean | "
                       "MaxRepeat$ MaxRepeats | RepeatCheckSVar$ Shares | RepeatSVarCompare$ GE2 | "
                       "SubAbility$ DBCleanup\n"
                       "SVar:DBClean:DB$ Cleanup | ClearRemembered$ True | SubAbility$ DBGrind\n"
                       "SVar:DBGrind:DB$ Mill | NumCards$ 2 | Defined$ Targeted | RememberMilled$ True\n"
                       "SVar:MaxRepeats:TargetedPlayer$CardsInLibrary\n"
                       "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
                       "SVar:Shares:") +
        check + QLatin1Char('\n');
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return s.abilities.isEmpty() ? QStringList{QStringLiteral("none")} : s.abilities[0].reasons;
}
} // namespace

TEST(T8698LoopReplan, MilledCardsThatShareAColorWithEachOtherAreASetCheck)
{
    EXPECT_TRUE(reasonsOf(QStringLiteral("Remembered$Valid Card.SharesColorWithOther Remembered")).isEmpty())
        << reasonsOf(QStringLiteral("Remembered$Valid Card.SharesColorWithOther Remembered")).join(',').toStdString();
}

TEST(T8698LoopReplan, NonlandFilterIsKept)
{
    const QString body = QStringLiteral("Remembered$Valid Card.nonLand+SharesColorWithOther Remembered");
    EXPECT_TRUE(reasonsOf(body).isEmpty()) << reasonsOf(body).join(',').toStdString();
}

TEST(T8698LoopReplan, OtherSetComparisonsStayRefused)
{
    EXPECT_FALSE(reasonsOf(QStringLiteral("Remembered$Valid Card.SharesColorWithOther Imprinted")).isEmpty());
    EXPECT_FALSE(reasonsOf(QStringLiteral("Remembered$Valid Card.sharesNameWith Remembered")).isEmpty());
}

namespace
{
rules::CardFacts milled(const QStringList &colors, bool land = false)
{
    rules::CardFacts c;
    c.typesKnown = true;
    c.types = {land ? QStringLiteral("Land") : QStringLiteral("Creature")};
    c.colorsKnown = true;
    c.colors = colors;
    return c;
}

std::optional<int> shared(const char *text, const QList<rules::CardFacts> &cards)
{
    rules::BoardView board;
    board.remembered = cards;
    return rules::CountExpr::parseAmount(QString::fromLatin1(text), {}).evaluate(board);
}
} // namespace

TEST(T8698LoopReplan, CountsOnlyCardsThatShareAColorWithAnotherRememberedCard)
{
    const char *form = "Remembered$Valid Card.SharesColorWithOther Remembered";
    EXPECT_EQ(shared(form, {milled({"W"}), milled({"W", "U"})}), 2);
    EXPECT_EQ(shared(form, {milled({"W"}), milled({"U"})}), 0);
    EXPECT_EQ(shared(form, {milled({"W", "U"})}), 0);     // a lone card shares nothing with "other" cards
    EXPECT_EQ(shared(form, {milled({}), milled({})}), 0); // colourless cards share no colour
}

TEST(T8698LoopReplan, NonlandFilterNarrowsTheCountedCardsOnly)
{
    const char *form = "Remembered$Valid Card.nonLand+SharesColorWithOther Remembered";
    EXPECT_EQ(shared(form, {milled({"G"}), milled({"G"}, true)}), 1); // the land still shares green with the other
    EXPECT_EQ(shared(form, {milled({"G"}), milled({"R"})}), 0);
}
