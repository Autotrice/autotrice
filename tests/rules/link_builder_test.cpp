// A link the server builds reads back exactly as its script line does (#4656).
#include <gtest/gtest.h>
#include <libcockatrice/rules/link_builder.h>

using namespace rules;

namespace
{

LinkBuilder builderFor(const QString &line)
{
    const QStringList parts = line.split(QStringLiteral(" | "));
    const auto halves = [](const QString &part) {
        const int at = part.indexOf(QStringLiteral("$ "));
        return std::make_pair(part.left(at), part.mid(at + 2));
    };
    const auto head = halves(parts.first());
    LinkBuilder builder(head.first, head.second);
    for (int i = 1; i < parts.size(); ++i) {
        const auto pair = halves(parts[i]);
        builder.param(pair.first, pair.second);
    }
    return builder;
}

} // namespace

TEST(LinkBuilder, BuildEqualsParse)
{
    const QStringList samples{
        "DB$ Nothing",
        "DB$ Nothing | ValidTgts$ Creature.OppCtrl",
        "DB$ Cleanup | ClearRemembered$ True",
        "DB$ Cleanup | EmptyRemembered$ True",
        "DB$ Token | TokenScript$ c_1_1_a_soldier | TokenAmount$ 2",
        "DB$ Tap | Defined$ Self",
        "DB$ Connive | ConniveStage$ Draw | ConniveCtrl$ 1 | ConniveSubject$ 12 | ConniveNum$ 2 | ConniveLeft$ 1",
        "DB$ CharmMemory | Ability$ DBA,DBB | Restriction$ ThisTurn | Modes$ DBA",
        "DB$ ChangeZone | Defined$ Remembered | Origin$ Battlefield | Destination$ Graveyard",
        "DB$ TargetOnly | ValidTgts$ Creature | TargetMin$ 0 | TargetMax$ 2",
        "DB$ PutCounter | Defined$ Self | CounterType$ LORE | CounterNum$ 3",
        "DB$ GainLife | UnlessCost$ 2",
        "DB$ Counter | ValidTgts$ Card | TargetType$ Spell",
        "DB$ Draw | Defined$ You | NumCards$ 1",
        "DB$ Animate | Defined$ Self | Types$ Creature,Artifact | Duration$ UntilEndOfTurn",
        "DB$ VoteDone | VoteResults$ A:1,B:2",
        "DB$ StoreSVar | SVar$ X | Type$ Number | Expression$ 3",
        "DB$ SetState | Mode$ TurnFaceUp | Optional$ True | ValidNewFace$ Card",
        "SP$ Attach | ValidTgts$ Creature.inZoneGraveyard | TgtZone$ Graveyard",
        "SP$ Destroy | ValidTgts$ Card",
        "AB$ Mana | Cost$ T | Produced$ G",
        "AB$ Cycling | Cost$ 2",
        "AB$ Unearth | Cost$ B",
    };
    for (const QString &line : samples) {
        const LinkBuilder builder = builderFor(line);
        EXPECT_EQ(builder.text(), line);
        EXPECT_TRUE(builder.build() == ScriptAbility::parse(line)) << line.toStdString();
    }
}

TEST(LinkBuilder, ParamOrderKept)
{
    const ScriptAbility link =
        LinkBuilder::db("Draw").param("NumCards", 2).param("Defined", "You").sub("DBNext").build();
    ASSERT_EQ(link.params.size(), 3); // the `DB$ Draw` head is kind and api, not a param
    EXPECT_EQ(link.params[0].first, "NumCards");
    EXPECT_EQ(link.params[0].second, "2");
    EXPECT_EQ(link.params[1].first, "Defined");
    EXPECT_EQ(link.params[2].first, "SubAbility");
}
