// t8-280 static abilities, small single-effect pieces (part 2): ManaRestriction (a spell's own spend rule), SetCost
// RaiseTo, Devotion. Scripts are made-up cards in Forge syntax.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/count_expr.h>
#include <libcockatrice/rules/restricted_mana.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
FaceSupport supportOfStatic(const QString &line, const QString &extra = QString())
{
    const QString text = QStringLiteral("Name:Test\nManaCost:2\nTypes:Artifact\nS:") + line + QLatin1Char('\n') + extra;
    return checkSupport(CardScript::parse(text).faces[0]);
}

QString reasonsOf(const FaceSupport &support)
{
    return support.vetoReasons.join(QLatin1Char(','));
}

CardFacts land(bool basic, bool creature)
{
    CardFacts facts;
    facts.youControl = true;
    facts.typesKnown = true;
    facts.types = {QStringLiteral("Land")};
    if (creature) {
        facts.types.append(QStringLiteral("Creature"));
    }
    if (basic) {
        facts.types.append(QStringLiteral("Basic"));
    }
    return facts;
}
} // namespace

TEST(T8280SpendRules, ManaRestrictionOnASpellsOwnSourcesIsRead)
{
    EXPECT_FALSE(
        supportOfStatic("Mode$ ManaRestriction | ValidSource$ Land.Basic+inZoneBattlefield | EffectZone$ All | "
                        "Description$ Spend only mana produced by basic lands to cast this spell.")
            .vetoed);
    EXPECT_FALSE(
        supportOfStatic("Mode$ ManaRestriction | ValidSource$ Creature.inZoneBattlefield | EffectZone$ All").vetoed);
    EXPECT_FALSE(
        supportOfStatic("Mode$ ManaRestriction | ValidSource$ Card,Emblem | InvertValidSource$ True | EffectZone$ All")
            .vetoed);
}

TEST(T8280SpendRules, ManaRestrictionOfAnotherHostOrWithOtherKeysStaysManual)
{
    EXPECT_TRUE(supportOfStatic("Mode$ ManaRestriction | ValidSource$ Land | EffectZone$ Battlefield").vetoed);
    EXPECT_TRUE(supportOfStatic("Mode$ ManaRestriction | ValidSource$ Land | EffectZone$ All | ValidSA$ Spell").vetoed);
    EXPECT_TRUE(supportOfStatic("Mode$ ManaRestriction | EffectZone$ All").vetoed);
}

TEST(T8280SpendRules, SourceRuleJudgesTheProducer)
{
    const SpendSourceRule basics =
        SpendSourceRule::parse(QStringLiteral("Land.Basic+inZoneBattlefield"), false, QStringLiteral("All"));
    ASSERT_TRUE(basics.reasons.isEmpty()) << basics.reasons.join(',').toStdString();
    CardFacts basicLand = land(true, false);
    CardFacts nonbasic = land(false, false);
    EXPECT_EQ(basics.allows(basicLand), Match::Yes);
    EXPECT_EQ(basics.allows(nonbasic), Match::No);

    // Hogaak: inverted `Card,Emblem` allows no source.
    const SpendSourceRule none = SpendSourceRule::parse(QStringLiteral("Card,Emblem"), true, QStringLiteral("All"));
    ASSERT_TRUE(none.reasons.isEmpty()) << none.reasons.join(',').toStdString();
    EXPECT_EQ(none.allows(basicLand), Match::No);
}

TEST(T8280SpendRules, SetCostRaiseToIsReadOtherFormsAreNot)
{
    EXPECT_FALSE(supportOfStatic("Mode$ SetCost | ValidCard$ Card | Type$ Spell | Amount$ 3 | RaiseTo$ True | "
                                 "IsPresent$ Card.Self+untapped | Description$ x")
                     .vetoed);
    EXPECT_TRUE(supportOfStatic("Mode$ SetCost | ValidCard$ Card | Type$ Spell | Amount$ 3").vetoed);
    // An activator or presence condition the server can't read keeps the line manual.
    EXPECT_TRUE(supportOfStatic("Mode$ SetCost | ValidCard$ Card | Type$ Spell | Amount$ 3 | RaiseTo$ True | "
                                "Activator$ Player.Foo")
                    .vetoed);
    EXPECT_TRUE(supportOfStatic("Mode$ SetCost | ValidCard$ Card | Type$ Spell | Amount$ 3 | RaiseTo$ True | "
                                "IsPresent$ Card.Self+untapped | PresentCompare$ Bogus")
                    .vetoed);
    EXPECT_TRUE(supportOfStatic("Mode$ SetCost | ValidCard$ Card | Type$ Spell | Amount$ X | RaiseTo$ True").vetoed);
    EXPECT_TRUE(supportOfStatic("Mode$ SetCost | ValidCard$ Card | Type$ Ability | Amount$ 3 | RaiseTo$ True").vetoed);
}

TEST(T8280SpendRules, DevotionStaticAddsOneToEveryColour)
{
    EXPECT_FALSE(
        supportOfStatic("Mode$ Devotion | ValidPlayer$ You | Description$ Your devotion is increased.").vetoed);
    EXPECT_TRUE(supportOfStatic("Mode$ Devotion | ValidPlayer$ Opponent").vetoed);

    const CountExpr red = CountExpr::parseAmount("Count$Devotion.Red", {});
    ASSERT_TRUE(red.isSupported()) << red.unsupported.join(',').toStdString();
    BoardView board;
    CardFacts goblin;
    goblin.youControl = true;
    goblin.manaCostKnown = true;
    goblin.manaCost = "1 R R";
    goblin.typesKnown = true;
    goblin.types = {QStringLiteral("Creature")};
    board.battlefield.append(goblin);
    EXPECT_EQ(red.evaluate(board), 2);
    CardFacts altar = goblin;
    altar.manaCost = "3";
    altar.types = {QStringLiteral("Artifact")};
    altar.devotionBonus = 1;
    board.battlefield.append(altar);
    EXPECT_EQ(red.evaluate(board), 3);
    // Chroma counts the same symbols but is not devotion: the bonus never reaches it.
    const CountExpr chroma = CountExpr::parseAmount("Count$Chroma.Red", {});
    ASSERT_TRUE(chroma.isSupported());
    EXPECT_EQ(chroma.evaluate(board), 2);
}
