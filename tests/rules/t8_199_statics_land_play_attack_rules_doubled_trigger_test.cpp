// TRAIN-T8-199-STATICS-LAND-PLAY-ATTACK-RULES-DOUBLED-TRIGGER: statics: land play, attack rules, doubled triggers.
// Script lines are `S:`/`A:` values as they appear in Forge scripts; the cards are not copied.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/combat_restriction.h>
#include <libcockatrice/rules/count_expr.h>
#include <libcockatrice/rules/land_play_static.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/turn_history.h>
#include <memory>

using namespace rules;

namespace
{
FaceSupport staticSupport(const char *line, const char *extra = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Creature\nS:") + QString::fromLatin1(line) +
                         QLatin1Char('\n') + QString::fromLatin1(extra);
    return checkSupport(CardScript::parse(text).faces[0]);
}

/// Surveillance Phantasm's SVars: scried or surveilled this turn.
QMap<QString, QString> scryOrSurveilSvars()
{
    return {{QStringLiteral("X"), QStringLiteral("Count$YouScryThisTurn/Plus.Y")},
            {QStringLiteral("Y"), QStringLiteral("Count$YouSurveilThisTurn")}};
}
} // namespace

TEST(T8199StaticsLandPlayAttackRulesDoubledTriggerTest, CanAttackDefenderReadsScriedOrSurveilledThisTurn)
{
    // "As long as you've scried or surveilled this turn, this creature can attack as though it didn't have defender."
    const CombatRestriction restriction = CombatRestriction::parse(
        ScriptAbility::parse(QStringLiteral("Mode$ CanAttackDefender | ValidCard$ Card.Self | CheckSVar$ X")));
    EXPECT_EQ(restriction.kind, CombatRestriction::IgnoreDefender);
    EXPECT_TRUE(restriction.isSupported());
    EXPECT_TRUE(restriction.condition.hasSVarCheck);
    EXPECT_TRUE(restriction.condition.unmeasurable(scryOrSurveilSvars()).isEmpty());
    // An unreadable count still keeps it manual.
    const QMap<QString, QString> unknown = {{QStringLiteral("X"), QStringLiteral("Count$NoSuchThing")}};
    EXPECT_FALSE(restriction.condition.unmeasurable(unknown).isEmpty());
}

TEST(T8199StaticsLandPlayAttackRulesDoubledTriggerTest, ScryThisTurnComesFromTheTurnHistory)
{
    const CountExpr expr = CountExpr::parseAmount(QStringLiteral("X"), scryOrSurveilSvars());
    ASSERT_TRUE(expr.isSupported());
    BoardView board;
    board.viewerId = 1;
    EXPECT_EQ(expr.evaluate(board), std::nullopt); // no history: stays manual
    auto history = std::make_shared<TurnHistory>();
    board.turnHistory = history;
    EXPECT_EQ(expr.evaluate(board), 0);
    history->scried[1] = 2;
    history->surveilled[1] = 1;
    EXPECT_EQ(expr.evaluate(board), 3); // both halves add up
    history->scried[2] = 5;             // another player's scries are not yours
    history->surveilled[2] = 5;
    EXPECT_EQ(expr.evaluate(board), 3);
}

TEST(T8199StaticsLandPlayAttackRulesDoubledTriggerTest, CantPlayLandFromHandIsRead)
{
    // Memory Vessel: "Players can't play lands from their hand."
    const LandPlayStatic spec = LandPlayStatic::parse(
        ScriptAbility::parse(QStringLiteral("Mode$ CantPlayLand | Player$ Player | Origin$ Hand")));
    EXPECT_TRUE(spec.isSupported());
    EXPECT_TRUE(spec.forbids);
    EXPECT_EQ(spec.originZone, QStringLiteral("Hand"));
    EXPECT_TRUE(spec.appliesFrom(QStringLiteral("Hand")));
    EXPECT_TRUE(spec.appliesFrom(QStringLiteral("hand"))); // zone words are compared without case
    EXPECT_FALSE(spec.appliesFrom(QStringLiteral("Exile")));
    EXPECT_FALSE(spec.appliesFrom(QString())); // an unknown zone does not apply it
    // The Effect-hosting reader takes the same line.
    const LandPlayStatic host =
        LandPlayStatic::forEffect(ScriptAbility::parse(QStringLiteral("Mode$ CantPlayLand | Player$ Player | "
                                                                      "Origin$ Hand | Description$ x")));
    EXPECT_TRUE(host.isSupported());
}

TEST(T8199StaticsLandPlayAttackRulesDoubledTriggerTest, CantPlayLandWithoutOriginAppliesEverywhere)
{
    const LandPlayStatic spec =
        LandPlayStatic::parse(ScriptAbility::parse(QStringLiteral("Mode$ CantPlayLand | Player$ Player")));
    EXPECT_TRUE(spec.isSupported());
    EXPECT_TRUE(spec.originZone.isEmpty());
    EXPECT_TRUE(spec.appliesFrom(QString()));
    EXPECT_TRUE(spec.appliesFrom(QStringLiteral("Exile")));
}

TEST(T8199StaticsLandPlayAttackRulesDoubledTriggerTest, CantPlayLandFromTwoZonesStaysManual)
{
    const LandPlayStatic spec = LandPlayStatic::parse(
        ScriptAbility::parse(QStringLiteral("Mode$ CantPlayLand | Player$ Player | Origin$ Hand,Graveyard")));
    EXPECT_FALSE(spec.isSupported());
    EXPECT_TRUE(spec.reasons.contains(QStringLiteral("static-param:CantPlayLand.Origin")));
    // A zone no play comes from is refused too.
    EXPECT_FALSE(LandPlayStatic::parse(
                     ScriptAbility::parse(QStringLiteral("Mode$ CantPlayLand | Player$ Player | Origin$ Sideboard")))
                     .isSupported());
}

TEST(T8199StaticsLandPlayAttackRulesDoubledTriggerTest, CantPlayLandOriginMatchesEveryForgeZoneWord)
{
    // The zone a land is played from reaches the static as a Forge zone word (serverrules::affectedZoneWordOf), so
    // every origin the parser takes must match its zone, not only Hand.
    for (const char *zone : {"Hand", "Graveyard", "Exile", "Library", "Battlefield", "Stack", "Command"}) {
        const QString word = QString::fromLatin1(zone);
        const LandPlayStatic spec = LandPlayStatic::parse(
            ScriptAbility::parse(QStringLiteral("Mode$ CantPlayLand | Player$ Player | Origin$ %1").arg(word)));
        EXPECT_TRUE(spec.isSupported()) << zone;
        EXPECT_TRUE(spec.appliesFrom(word)) << zone;
    }
    // One zone's origin does not apply to a play from another.
    const LandPlayStatic fromGraveyard = LandPlayStatic::parse(
        ScriptAbility::parse(QStringLiteral("Mode$ CantPlayLand | Player$ Player | Origin$ Graveyard")));
    EXPECT_FALSE(fromGraveyard.appliesFrom(QStringLiteral("Hand")));
    EXPECT_FALSE(fromGraveyard.appliesFrom(QStringLiteral("Exile")));
    // `Origin$ All` forbids every zone.
    const LandPlayStatic all = LandPlayStatic::parse(
        ScriptAbility::parse(QStringLiteral("Mode$ CantPlayLand | Player$ Player | Origin$ All")));
    EXPECT_TRUE(all.isSupported());
    EXPECT_TRUE(all.appliesFrom(QString()));
    EXPECT_TRUE(all.appliesFrom(QStringLiteral("Exile")));
}

TEST(T8199StaticsLandPlayAttackRulesDoubledTriggerTest, CantPlayLandNamedCardStaysManual)
{
    // Conjurer's Ban: the chosen name is not read, so the line stays manual. Since #2825 a ValidCard$ that every land
    // fits is read, and the reason names the selector that doesn't.
    const LandPlayStatic named =
        LandPlayStatic::parse(ScriptAbility::parse(QStringLiteral("Mode$ CantPlayLand | ValidCard$ Card.NamedCard")));
    EXPECT_FALSE(named.isSupported());
    EXPECT_TRUE(named.reasons.contains(QStringLiteral("valid:Card.NamedCard")));
    EXPECT_TRUE(staticSupport("Mode$ CantPlayLand | ValidCard$ Card.NamedCard").vetoed);
    EXPECT_TRUE(LandPlayStatic::parse(ScriptAbility::parse(QStringLiteral("Mode$ CantPlayLand | ValidCard$ Land")))
                    .isSupported());
    // The origin form is read.
    const FaceSupport fromHand = staticSupport("Mode$ CantPlayLand | Player$ Player | Origin$ Hand");
    EXPECT_FALSE(fromHand.vetoed);
}
