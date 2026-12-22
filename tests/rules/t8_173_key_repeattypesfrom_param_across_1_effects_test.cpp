// t8-173: `RepeatEach | RepeatTypesFrom$ <pool>`: the loop runs once per distinct card type among the pool's cards,
// the type standing in for `ChosenType` in the sub-ability. Scripts are made-up cards unless they are the real
// RepeatEach lines quoted from Forge.

#include <QMap>
#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/flow_spec.h>
#include <libcockatrice/rules/repeat_each.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{

RepeatEachPlan planFor(const QString &header, const QMap<QString, QString> &svars = {})
{
    QMap<QString, QString> all{
        {QStringLiteral("DBA"), QStringLiteral("DB$ ChooseCard | Choices$ Card.ChosenType | RememberChosen$ True")}};
    for (auto it = svars.cbegin(); it != svars.cend(); ++it) {
        all.insert(it.key(), it.value());
    }
    return RepeatEachPlan::parse(
        ScriptAbility::parse(QStringLiteral("DB$ RepeatEach | %1 | RepeatSubAbility$ DBA").arg(header)), all);
}

bool reasonContains(const QStringList &reasons, const QString &part)
{
    for (const QString &reason : reasons) {
        if (reason.contains(part)) {
            return true;
        }
    }
    return false;
}

FaceSupport supportOf(const char *ability, const char *extra = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:") + QString::fromLatin1(ability) +
                         QLatin1Char('\n') + QString::fromLatin1(extra);
    return checkSupport(CardScript::parse(text).faces[0]);
}

} // namespace

TEST(RepeatTypesFrom, ValidZonePoolsNameTheirZone)
{
    const RepeatEachPlan library = planFor(QStringLiteral("RepeatTypesFrom$ ValidLibrary Card.IsImprinted"));
    EXPECT_TRUE(library.isSupported()) << library.reasons.join(",").toStdString();
    EXPECT_EQ(library.over, RepeatEachPlan::Over::Types);
    EXPECT_EQ(library.zones, QStringList{QStringLiteral("deck")});
    EXPECT_EQ(library.typesValid, QStringLiteral("Card.IsImprinted"));

    // Grime Gorger: a graveyard pool owned by the defending player.
    const RepeatEachPlan graveyard =
        planFor(QStringLiteral("RepeatTypesFrom$ ValidGraveyard Card.OwnedBy TriggeredDefendingPlayer"));
    EXPECT_TRUE(graveyard.isSupported()) << graveyard.reasons.join(",").toStdString();
    EXPECT_EQ(graveyard.zones, QStringList{QStringLiteral("grave")});

    // Only I Know What Awaits: a bare `Valid` is the battlefield.
    const RepeatEachPlan battlefield = planFor(QStringLiteral("RepeatTypesFrom$ Valid Permanent.OppCtrl"));
    EXPECT_TRUE(battlefield.isSupported()) << battlefield.reasons.join(",").toStdString();
    EXPECT_EQ(battlefield.zones, QStringList{QStringLiteral("table")});

    const RepeatEachPlan exile = planFor(QStringLiteral("RepeatTypesFrom$ ValidExile Card"));
    EXPECT_TRUE(exile.isSupported()) << exile.reasons.join(",").toStdString();
    EXPECT_EQ(exile.zones, QStringList{QStringLiteral("rfg")});
}

TEST(RepeatTypesFrom, ChosenTypeInTheBodyIsThePassType)
{
    // Atraxa: the body picks a card of the type the pass is on. The type is framed by the pass, so the plan keeps
    // `ChosenType` as written rather than rewriting it like a remembered card or player.
    const RepeatEachPlan plan = planFor(QStringLiteral("RepeatTypesFrom$ ValidLibrary Card.IsImprinted"));
    ASSERT_TRUE(plan.isSupported()) << plan.reasons.join(",").toStdString();
    ASSERT_EQ(plan.chain.size(), 1);
    EXPECT_EQ(plan.chain.first().param(QStringLiteral("Choices")), QStringLiteral("Card.ChosenType"));
}

TEST(RepeatTypesFrom, ThisTurnCastPoolReadsTheCastCards)
{
    // Hurkyl: this turn's cast noncreature spells sharing a type with the chain's remembered (revealed) cards.
    const RepeatEachPlan plan =
        planFor(QStringLiteral("RepeatTypesFrom$ ThisTurnCast_Card.nonCreature+YouCtrl+sharesCardTypeWith Remembered"));
    EXPECT_TRUE(plan.isSupported()) << plan.reasons.join(",").toStdString();
    EXPECT_TRUE(plan.typesFromCast);
    EXPECT_TRUE(plan.zones.isEmpty());
    EXPECT_EQ(plan.typesValid, QStringLiteral("Card.nonCreature+YouCtrl+sharesCardTypeWith Remembered"));
}

TEST(RepeatTypesFrom, UnreadablePoolSelectorStaysManual)
{
    const RepeatEachPlan plan = planFor(QStringLiteral("RepeatTypesFrom$ ValidLibrary Card.NoSuchProperty"));
    EXPECT_FALSE(plan.isSupported());
    EXPECT_TRUE(reasonContains(plan.reasons, QStringLiteral("valid:"))) << plan.reasons.join(",").toStdString();
}

TEST(RepeatTypesFrom, TwoLoopSourcesAreAmbiguous)
{
    const RepeatEachPlan plan = planFor(QStringLiteral("RepeatPlayers$ Player | RepeatTypesFrom$ ValidLibrary Card"));
    EXPECT_FALSE(plan.isSupported());
    EXPECT_TRUE(reasonContains(plan.reasons, QStringLiteral("param:RepeatEach.what:ambiguous")))
        << plan.reasons.join(",").toStdString();
}

TEST(RepeatTypesFrom, SecondCardTypePassChoicesAreOrdinaryLinks)
{
    // The type pass frames a type, not a card: the chain's `Remembered` words stay the chain's own set, judged by the
    // ordinary check of each link, which adds nothing here. #2523: the resolver can't run a pass per type yet, so the
    // only reason left is that gap, the key the resolver refuses with.
    const FaceSupport s = supportOf(
        "SP$ RepeatEach | RepeatTypesFrom$ ValidGraveyard Card.OwnedBy TriggeredDefendingPlayer | "
        "RepeatSubAbility$ DBChoose | SubAbility$ DBCleanup",
        "SVar:DBChoose:DB$ ChooseCard | ChoiceZone$ Graveyard | Choices$ Card.ChosenType | RememberChosen$ True\n"
        "SVar:DBCleanup:DB$ Cleanup | ClearChosenCard$ True\n");
    ASSERT_EQ(s.abilities.size(), 1);
    EXPECT_FALSE(s.abilities[0].supported);
    EXPECT_EQ(s.abilities[0].reasons, QStringList{QStringLiteral("repeat:RepeatEach.types")})
        << s.abilities[0].reasons.join(",").toStdString();
}

TEST(RepeatTypesFrom, TheSupportCheckKeepsTheLoopManualUntilTheResolverRunsIt)
{
    // #2523: the issue's scenario. The parser reads the pool, but checkSupport reports the resolver's gap.
    const FaceSupport s = supportOf("SP$ RepeatEach | RepeatTypesFrom$ ValidGraveyard Card.YouOwn | "
                                    "RepeatSubAbility$ DBPump",
                                    "SVar:DBPump:DB$ PumpAll | ValidCards$ Creature.ChosenType+YouCtrl | NumAtt$ +1\n");
    ASSERT_EQ(s.abilities.size(), 1);
    EXPECT_FALSE(s.abilities[0].supported);
    EXPECT_TRUE(s.abilities[0].reasons.contains(QStringLiteral("repeat:RepeatEach.types")))
        << s.abilities[0].reasons.join(",").toStdString();
}

TEST(RepeatTypesFrom, FlowSpecReadsRepeatTypesAsALoopSource)
{
    const CardFace face =
        CardScript::parse(QStringLiteral("Name:Test\nTypes:Sorcery\n"
                                         "A:SP$ RepeatEach | RepeatTypesFrom$ ValidLibrary Card.IsImprinted | "
                                         "RepeatSubAbility$ DBDraw\n"
                                         "SVar:DBDraw:DB$ Draw | Defined$ You | NumCards$ 1\n"))
            .faces[0];
    FlowSpec spec;
    ASSERT_TRUE(FlowSpec::parse(face, face.abilities.value(0), spec));
    EXPECT_EQ(spec.kind, FlowSpec::Kind::RepeatEach);
    EXPECT_EQ(spec.repeatTypes, QStringLiteral("ValidLibrary Card.IsImprinted"));
    for (const QString &reason : spec.reasons) {
        EXPECT_FALSE(reason.contains(QLatin1String("RepeatTypesFrom"))) << reason.toStdString();
    }
}
