// t8-319 cost parts: unless cost (part 3): ExileFromStack beside a graveyard exile (Dragon's Approach, Sphinx's
// Approach), ExileFromTop (cumulative upkeep), FlipCoin (Karplusan Minotaur) and GainControl of a picked permanent
// (Herald of Leshrac). Scripts are made-up links in Forge syntax, shaped like the real ones.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/unless_spec.h>

using namespace rules;

namespace
{
UnlessSpec specOf(const QString &cost, const QString &link = QStringLiteral("DB$ Draw"))
{
    return UnlessSpec::parse(ScriptAbility::parse(link + QStringLiteral(" | UnlessCost$ ") + cost));
}

QStringList reasonsOf(const char *text)
{
    const CardScript script = CardScript::parse(QString::fromLatin1(text));
    QStringList all;
    for (const auto &face : script.faces) {
        const FaceSupport support = checkSupport(face);
        for (const AbilitySupport &each : support.abilities) {
            all.append(each.reasons);
        }
        for (const KeywordSupport &each : support.keywordLines) {
            all.append(each.reasons);
        }
        all.append(support.vetoReasons);
    }
    return all;
}

const QString kUpkeep = QStringLiteral("DB$ Sacrifice | Defined$ Self | UnlessPayer$ You | UnlessPerCounter$ AGE");
} // namespace

TEST(T8319CostPartsUnlessCostP3, ApproachExilesItselfAndFourCopiesAsOneCost)
{
    const UnlessSpec spec =
        specOf(QStringLiteral("ExileFromGrave<4/Card.namedDragon's Approach> ExileFromStack<1/Card.Self>"),
               QStringLiteral("DB$ ChangeZone | UnlessPayer$ You | UnlessSwitched$ True"));
    ASSERT_TRUE(spec.isSupported()) << spec.unsupported.join(",").toStdString();
    EXPECT_TRUE(spec.switched);
    const QList<ScriptAbility> links = spec.paymentLinks();
    ASSERT_EQ(links.size(), 2);
    EXPECT_EQ(links[0].api, QStringLiteral("ChangeZone"));
    EXPECT_EQ(links[0].param(QStringLiteral("Origin")), QStringLiteral("Graveyard"));
    EXPECT_EQ(links[0].param(QStringLiteral("ChangeNum")), QStringLiteral("4"));
    EXPECT_EQ(links[1].api, QStringLiteral("ChangeZone"));
    EXPECT_EQ(links[1].param(QStringLiteral("Origin")), QStringLiteral("Stack"));
    EXPECT_EQ(links[1].param(QStringLiteral("Defined")), QStringLiteral("Self"));
    EXPECT_EQ(links[1].param(QStringLiteral("Destination")), QStringLiteral("Exile"));
    EXPECT_TRUE(spec.partText().contains(QStringLiteral("exile this spell")));
    // Sphinx's Approach is the same shape under another name.
    EXPECT_TRUE(specOf(QStringLiteral("ExileFromGrave<4/Card.namedSphinx's Approach> ExileFromStack<1/Card.Self>"),
                       QStringLiteral("DB$ ChangeZone | UnlessPayer$ You | UnlessSwitched$ True"))
                    .isSupported());
}

TEST(T8319CostPartsUnlessCostP3, SpellExileStaysAWholeCostOfLiteralParts)
{
    // The spell's own exile is the only part that makes a plain link's two-part cost one question.
    EXPECT_FALSE(specOf(QStringLiteral("Discard<1/Card> PayLife<2>")).isSupported());
    EXPECT_FALSE(specOf(QStringLiteral("ExileFromStack<2/Card.Self>")).isSupported());
}

TEST(T8319CostPartsUnlessCostP3, ExileFromTopExilesTheTopCardsPerCounter)
{
    const UnlessSpec spec = specOf(QStringLiteral("ExileFromTop<1/Card>"), kUpkeep);
    ASSERT_TRUE(spec.isSupported()) << spec.unsupported.join(",").toStdString();
    const QList<ScriptAbility> links = spec.paymentLinks();
    ASSERT_EQ(links.size(), 1);
    EXPECT_EQ(links[0].api, QStringLiteral("Dig"));
    EXPECT_EQ(links[0].param(QStringLiteral("DigNum")), QStringLiteral("1"));
    EXPECT_EQ(links[0].param(QStringLiteral("DestinationZone")), QStringLiteral("Exile"));
    EXPECT_FALSE(specOf(QStringLiteral("ExileFromTop<1/Creature>")).isSupported());
}

TEST(T8319CostPartsUnlessCostP3, FlipCoinIsPaidByFlipping)
{
    const UnlessSpec spec = specOf(QStringLiteral("FlipCoin<1>"), kUpkeep);
    ASSERT_TRUE(spec.isSupported()) << spec.unsupported.join(",").toStdString();
    ASSERT_EQ(spec.paymentLinks().size(), 1);
    EXPECT_EQ(spec.paymentLinks()[0].api, QStringLiteral("FlipCoin"));
    EXPECT_EQ(spec.paymentLinks()[0].param(QStringLiteral("Amount")), QStringLiteral("1"));
    // Another player's flip is not planned by the caster's link: stays manual.
    EXPECT_FALSE(specOf(QStringLiteral("FlipCoin<1>"), QStringLiteral("DB$ Draw | UnlessPayer$ Player")).isSupported());
}

TEST(T8319CostPartsUnlessCostP3, GainControlPicksAPermanentTheTriggersPlayerDoesNotControl)
{
    const UnlessSpec spec = specOf(QStringLiteral("GainControl<1/Land.YouDontCtrl/land you don't control>"), kUpkeep);
    ASSERT_TRUE(spec.isSupported()) << spec.unsupported.join(",").toStdString();
    const QList<ScriptAbility> links = spec.paymentLinks();
    ASSERT_EQ(links.size(), 2);
    EXPECT_EQ(links[0].api, QStringLiteral("ChooseCard"));
    EXPECT_EQ(links[0].param(QStringLiteral("Choices")), QStringLiteral("Land.YouDontCtrl"));
    EXPECT_EQ(links[0].param(QStringLiteral("RememberChosen")), QStringLiteral("True"));
    EXPECT_EQ(links[1].api, QStringLiteral("GainControl"));
    EXPECT_EQ(links[1].param(QStringLiteral("Defined")), QStringLiteral("Remembered"));
    // Each age counter is one more distinct permanent: one ChooseCard of that many, then one GainControl.
    UnlessSpec twice = spec;
    twice.repeatPayments = 2;
    const QList<ScriptAbility> pair = twice.paymentLinks();
    ASSERT_EQ(pair.size(), 2);
    EXPECT_EQ(pair[0].param(QStringLiteral("Amount")), QStringLiteral("2"));
    EXPECT_EQ(pair[1].api, QStringLiteral("GainControl"));
    EXPECT_FALSE(links[0].has(QStringLiteral("Amount")));
    EXPECT_FALSE(specOf(QStringLiteral("GainControl<2/Land.YouDontCtrl>")).isSupported());
}

TEST(T8319CostPartsUnlessCostP3, RealCardLinesLeaveTheUnlessCostReasons)
{
    const QStringList dragon = reasonsOf(
        "Name:Dragon's Approach\nManaCost:2 R\nTypes:Sorcery\n"
        "A:SP$ DealDamage | Defined$ Player.Opponent | NumDmg$ 3 | SubAbility$ DBSearch | SpellDescription$ x\n"
        "SVar:DBSearch:DB$ ChangeZone | UnlessCost$ ExileFromGrave<4/Card.namedDragon's Approach> "
        "ExileFromStack<1/Card.Self> | UnlessSwitched$ True | UnlessPayer$ You | Origin$ Library | "
        "Destination$ Battlefield | ChangeType$ Creature.Dragon | ChangeNum$ 1 | SpellDescription$ x\n");
    EXPECT_FALSE(dragon.join(QLatin1Char(',')).contains(QStringLiteral("unless:cost")))
        << dragon.join(",").toStdString();
    const QStringList herald =
        reasonsOf("Name:Herald of Leshrac\nManaCost:6 B\nTypes:Creature Avatar\nPT:2/4\n"
                  "K:Cumulative upkeep:GainControl<1/Land.YouDontCtrl/land you don't control>:Gain control of a land "
                  "you don't control.\n");
    EXPECT_TRUE(herald.isEmpty()) << herald.join(",").toStdString();
    const QStringList minotaur = reasonsOf("Name:Karplusan Minotaur\nManaCost:2 R R\nTypes:Creature Minotaur\n"
                                           "PT:3/3\nK:Cumulative upkeep:FlipCoin<1>:Flip a coin.\n");
    EXPECT_TRUE(minotaur.isEmpty()) << minotaur.join(",").toStdString();
    const QStringList top = reasonsOf("Name:Arc Slogger\nManaCost:2 R R\nTypes:Creature Human\nPT:2/2\n"
                                      "K:Cumulative upkeep:ExileFromTop<1/Card>:Exile the top card of your library.\n");
    EXPECT_TRUE(top.isEmpty()) << top.join(",").toStdString();
}
