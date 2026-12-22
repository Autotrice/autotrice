// t8-142: other amounts, small support-check pieces. Inline Count$ text is read where a named SVar was expected
// (static P/T), and a leading '+' amount reads like the bare name. Scripts are made-up cards; no card names are
// branched on.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/pt_static.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{

CardFacts card(const QStringList &types, bool youOwn = false)
{
    CardFacts facts;
    facts.typesKnown = true;
    facts.types = types;
    facts.ownerKnown = youOwn;
    facts.youOwn = youOwn;
    return facts;
}

QStringList reasonsOf(const char *body)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Enchantment\n") + QString::fromUtf8(body);
    const CardFace face = CardScript::parse(text).faces.value(0);
    QStringList reasons;
    for (const ScriptAbility &line : face.statics) {
        reasons += checkStaticLine(face, line);
    }
    return reasons;
}

} // namespace

// The parser support check used to refuse inline Count$ text where a named SVar is read, although CountExpr can
// parse and evaluate it: the CDA's P/T now reads it directly.
TEST(T8142OtherAmounts, InlineCountIsReadAsStaticPtAmount)
{
    const PtStatic pt = PtStatic::parse(ScriptAbility::parse(
        "Mode$ Continuous | CharacteristicDefining$ True | SetPower$ Count$ValidGraveyard Card.YouOwn$CardTypes | "
        "SetToughness$ Count$YourSpeed"));
    ASSERT_EQ(pt.kind, PtStatic::Cda);
    BoardView board;
    board.yourGraveyard = {card({"Creature"}, true), card({"Land"}, true), card({"Creature"}, true)};
    board.yourSpeed = 3;
    EXPECT_EQ(pt.power.evaluate(board), 2); // Creature and Land: two different card types
    EXPECT_EQ(pt.toughness.evaluate(board), 3);

    const QStringList lineReasons =
        reasonsOf("S:Mode$ Continuous | CharacteristicDefining$ True | Affected$ Card.Self | "
                  "SetPower$ Count$ValidGraveyard Card.YouOwn$CardTypes | SetToughness$ 1\n");
    EXPECT_TRUE(lineReasons.isEmpty()) << lineReasons.join(',').toStdString();
}

// `+X` names the same SVar as `X` (Forge reads the sign as a hint, not part of the name).
TEST(T8142OtherAmounts, LeadingPlusAmountIsTheNamedSVar)
{
    const QMap<QString, QString> svars = {{"X", "Count$Valid Creature.YouCtrl"}};
    const PtStatic pt =
        PtStatic::parse(ScriptAbility::parse("Mode$ Continuous | Affected$ Creature.YouCtrl | AddPower$ +X"), svars);
    ASSERT_EQ(pt.kind, PtStatic::Additive);
    BoardView board;
    board.battlefield = {card({"Creature"}), card({"Creature"})};
    board.battlefield[0].youControl = true;
    board.battlefield[1].youControl = true;
    EXPECT_EQ(pt.power.evaluate(board), 2);
}

// A negation in front of inline text still negates the count.
TEST(T8142OtherAmounts, NegatedInlineCountStillNegates)
{
    const PtStatic pt =
        PtStatic::parse(ScriptAbility::parse("Mode$ Continuous | Affected$ Creature | AddToughness$ -Count$YourSpeed"));
    ASSERT_EQ(pt.kind, PtStatic::Additive);
    BoardView board;
    board.yourSpeed = 2;
    EXPECT_EQ(pt.toughness.evaluate(board), -2);
}

// The supported form did not widen to everything: a name that is no SVar is still named, and a count the server
// cannot run (the caster's library) stays manual.
TEST(T8142OtherAmounts, UnreadableAmountsStayManual)
{
    const PtStatic missing =
        PtStatic::parse(ScriptAbility::parse("Mode$ Continuous | Affected$ Creature | AddPower$ Missing"));
    EXPECT_EQ(missing.kind, PtStatic::Unsupported) << missing.reasons.join(',').toStdString();
    EXPECT_TRUE(missing.reasons.contains("svar-missing:Missing")) << missing.reasons.join(',').toStdString();

    const PtStatic library = PtStatic::parse(
        ScriptAbility::parse("Mode$ Continuous | Affected$ Creature | AddPower$ Count$ValidLibrary Creature.YouOwn"));
    EXPECT_EQ(library.kind, PtStatic::Unsupported) << library.reasons.join(',').toStdString();
    EXPECT_TRUE(library.reasons.contains("count:ValidLibrary")) << library.reasons.join(',').toStdString();
}
