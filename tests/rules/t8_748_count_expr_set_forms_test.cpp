// t8-748: count forms over the caster's sideboard (`Count$ValidSideboard`, CR 400.11: outside the game).

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/count_expr.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
CardFacts named(const QString &name)
{
    CardFacts facts;
    facts.name = name;
    facts.nameKnown = true;
    facts.typesKnown = true;
    facts.types = {QStringLiteral("Enchantment")};
    facts.ownerKnown = true;
    facts.youOwn = true;
    return facts;
}

CountExpr amount(const char *text)
{
    return CountExpr::parseAmount(QString::fromLatin1(text), {});
}
} // namespace

TEST(T8748CountExprSetForms, SideboardCountByName)
{
    const CountExpr expr = amount("Count$ValidSideboard Card.namedCardboard Carapace");
    ASSERT_TRUE(expr.isSupported()) << expr.unsupported.join(',').toStdString();
    BoardView view;
    view.yourSideboard = QList<CardFacts>{named("Cardboard Carapace"), named("Cardboard Carapace"), named("Forest")};
    EXPECT_EQ(expr.evaluate(view), 2);
    view.yourSideboard = QList<CardFacts>();
    EXPECT_EQ(expr.evaluate(view), 0);
}

TEST(T8748CountExprSetForms, UnlistedSideboardStaysUnknown)
{
    const CountExpr expr = amount("Count$ValidSideboard Card.YouOwn");
    ASSERT_TRUE(expr.isSupported()) << expr.unsupported.join(',').toStdString();
    EXPECT_EQ(expr.evaluate(BoardView()), std::nullopt);
}

// Another player's sideboard is never listed, so a selector about one stays manual.
TEST(T8748CountExprSetForms, OtherPlayersSideboardsStayManual)
{
    for (const char *text : {"Count$ValidSideboard Card.OppOwn", "Count$ValidSideboard Card.TargetedPlayerOwn",
                             "Count$ValidSideboard,Exile Card.YouOwn"}) {
        EXPECT_FALSE(amount(text).isSupported()) << text;
    }
}

TEST(T8748CountExprSetForms, CardboardCarapaceLeavesTheDump)
{
    const QString text = QStringLiteral(
        "Name:Cardboard Carapace\nManaCost:5 G\nTypes:Enchantment Aura\nK:Enchant:Creature\n"
        "S:Mode$ Continuous | AffectedDefined$ Enchanted | Affected$ Creature | AddPower$ X | AddToughness$ X\n"
        "SVar:X:Count$ValidSideboard Card.namedCardboard Carapace\n");
    const FaceSupport support = checkSupport(CardScript::parse(text).faces[0]);
    QStringList reasons;
    for (const auto &ability : support.abilities) {
        reasons << ability.reasons;
    }
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(",").toStdString();
}

TEST(T8748CountExprSetForms, PlumbTheForbiddenLeavesTheDump)
{
    const QString text =
        QStringLiteral("Name:Plumb the Forbidden\nManaCost:1 B\nTypes:Instant\n"
                       "T:Mode$ SpellCast | ValidCard$ Card.Self | Execute$ TrigCopy | CheckSVar$ CastSA>Count$xPaid\n"
                       "SVar:TrigCopy:DB$ CopySpellAbility | Defined$ TriggeredSpellAbility | Amount$ X\n"
                       "A:SP$ Draw | Cost$ 1 B Sac<X/Creature> | SubAbility$ DBLoseLife\n"
                       "SVar:DBLoseLife:DB$ LoseLife | LifeAmount$ 1\nSVar:X:Count$xPaid\n");
    const FaceSupport support = checkSupport(CardScript::parse(text).faces[0]);
    QStringList reasons;
    for (const auto &ability : support.abilities) {
        reasons << ability.reasons;
    }
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(",").toStdString();
}

// The X is the spell's own: another permanent's "whenever you cast" trigger must not read its watcher's X instead.
TEST(T8748CountExprSetForms, OtherCardsCastTriggerGatedOnThePaidXStaysManual)
{
    const QString text =
        QStringLiteral("Name:Test Watcher\nManaCost:2\nTypes:Creature Bear\nPT:2/2\n"
                       "T:Mode$ SpellCast | ValidCard$ Instant | Execute$ TrigDraw | CheckSVar$ CastSA>Count$xPaid\n"
                       "SVar:TrigDraw:DB$ Draw\n");
    const FaceSupport support = checkSupport(CardScript::parse(text).faces[0]);
    QStringList reasons;
    for (const auto &ability : support.abilities) {
        reasons << ability.reasons;
    }
    EXPECT_TRUE(reasons.contains(QStringLiteral("count:CastSA>xPaid"))) << reasons.join(",").toStdString();
}
