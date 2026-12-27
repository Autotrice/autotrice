/** @file player_word_predicate_test.cpp
 *  @brief review-G1: the player-word questions readers used to answer by hand-matching strings are asked of
 *         rules::PlayerSpec instead: "every opponent" (isOpponentsOnly) and Forge's `A & B` joiner (joinedParts).
 *  @ingroup Tests
 */

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/choose_spec.h>
#include <libcockatrice/rules/player_spec.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/rules/script_support.h>

using rules::PlayerSpec;
using namespace rules;

namespace
{
struct Line
{
    CardFace face;
    ReplacementSpec spec;
};

/// A made-up card with @p text (an `R:` line and its SVars); the spec of its first replacement line.
Line line(const QString &text)
{
    Line out;
    out.face =
        CardScript::parse(QStringLiteral("Name:Test\nManaCost:1\nTypes:Creature Human\nPT:2/2\n") + text).faces[0];
    out.spec = ReplacementSpec::parse(out.face, out.face.replacements[0]);
    return out;
}

/// @p text with every `{who}` replaced by @p who.
QString with(QString text, const QString &who)
{
    return text.replace(QStringLiteral("{who}"), who);
}

const QStringList kOpponentWords = {QStringLiteral("Opponent"), QStringLiteral("Player.Opponent"),
                                    QStringLiteral("Player.Other")};
} // namespace

TEST(PlayerWordPredicate, OpponentsOnlyIsThePlainOpponentWords)
{
    for (const char *form : {"Opponent", "Player.Opponent", " Player.Opponent ", "Player.Other"}) {
        EXPECT_TRUE(PlayerSpec::parse(form).isOpponentsOnly()) << form;
    }
    // A property on an opponent base names some opponents, not every one; the other player words are not opponents.
    for (const char *form : {"Opponent.withMoreLandsThanYou", "Opponent.IsCorrupted", "Player", "You", "Opponents",
                             "OppNonTriggeredTarget", "TriggeredCardOpponent", "Player.OppCtrl", ""}) {
        EXPECT_FALSE(PlayerSpec::parse(form).isOpponentsOnly()) << form;
    }
}

TEST(PlayerWordPredicate, JoinedPartsSplitsForgesJoiner)
{
    EXPECT_EQ(PlayerSpec::joinedParts(QStringLiteral("CardController & ReplacedTarget")),
              (QStringList{QStringLiteral("CardController"), QStringLiteral("ReplacedTarget")}));
    EXPECT_EQ(
        PlayerSpec::joinedParts(QStringLiteral(" You & TriggeredTarget & TriggeredPlayer ")),
        (QStringList{QStringLiteral("You"), QStringLiteral("TriggeredTarget"), QStringLiteral("TriggeredPlayer")}));
    // No joiner, or an empty side: not a joined value.
    for (const char *form : {"You", "", "You & ", " & You", "You &  & Player"}) {
        EXPECT_TRUE(PlayerSpec::joinedParts(form).isEmpty()) << form;
    }
}

TEST(PlayerWordPredicate, CombinedKindReadsThroughTheJoiner)
{
    const PlayerSpec both = PlayerSpec::parse(QStringLiteral("You & TriggeredTarget"));
    ASSERT_EQ(both.kind, PlayerSpec::Kind::Combined);
    ASSERT_EQ(both.parts.size(), 2);
    EXPECT_EQ(both.parts[0].kind, PlayerSpec::Kind::You);
    EXPECT_EQ(both.parts[1].kind, PlayerSpec::Kind::TriggeredTarget);
    EXPECT_EQ(PlayerSpec::parse(QStringLiteral("You & ")).kind, PlayerSpec::Kind::Unsupported);
    EXPECT_EQ(PlayerSpec::parse(QStringLiteral("Targeted & You")).kind, PlayerSpec::Kind::Unsupported);
}

// The behaviour change: every reader that used to hand-match `Opponent || Player.Opponent` asks isOpponentsOnly, so
// `Player.Other` (Forge's other spelling of "an opponent") reads the same at each of them.

TEST(PlayerWordPredicate, EnterChoosePlayerTakesEveryOpponentSpelling)
{
    // Canker Abomination's line, with its Choices$ spelled each way. It used to take only `Player.Opponent`.
    const QString text = QStringLiteral(
        "R:Event$ Moved | ValidCard$ Card.Self | Destination$ Battlefield | ReplaceWith$ ChooseP | "
        "ReplacementResult$ Updated | Description$ x\n"
        "SVar:ChooseP:DB$ ChoosePlayer | Defined$ You | Choices$ {who} | AILogic$ LeastCreatures | SubAbility$ Put\n"
        "SVar:Put:DB$ PutCounter | ETB$ True | Defined$ Self | CounterType$ M1M1 | CounterNum$ X\n"
        "SVar:X:Count$Valid Creature.ChosenCtrl\n");
    for (const QString &who : kOpponentWords) {
        const Line l = line(with(text, who));
        EXPECT_TRUE(l.spec.enterPrompt.choosePlayer) << who.toStdString();
        EXPECT_TRUE(l.spec.enterPrompt.reasons.isEmpty()) << who.toStdString();
        // The pick is offered to the opponents only (choose.cpp reads the same word the same way).
        const EtbChooseSpec etb = EtbChooseSpec::parse(l.face);
        EXPECT_TRUE(etb.playerChoice) << who.toStdString();
        EXPECT_TRUE(etb.opponentsOnly) << who.toStdString();
    }
    // Any player, or some opponents only, is not this prompt.
    for (const char *who : {"Player", "Opponent.withMoreLandsThanYou"}) {
        const Line l = line(with(text, QString::fromLatin1(who)));
        EXPECT_FALSE(l.spec.enterPrompt.choosePlayer) << who;
        EXPECT_TRUE(l.spec.enterPrompt.reasons.contains(QStringLiteral("etbchoose:player"))) << who;
    }
}

TEST(PlayerWordPredicate, PreventionTargetTakesEveryOpponentSpelling)
{
    const QString text =
        QStringLiteral("R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ {who} | Prevent$ True | "
                       "Description$ x\n");
    for (const QString &who : kOpponentWords) {
        const Line l = line(with(text, who));
        EXPECT_TRUE(l.spec.prevention.targetOpponent) << who.toStdString();
        EXPECT_TRUE(l.spec.prevention.permanentSupported()) << who.toStdString();
    }
    EXPECT_FALSE(line(with(text, QStringLiteral("Opponent.withMoreLandsThanYou"))).spec.prevention.targetOpponent);
}

TEST(PlayerWordPredicate, MillAmountTakesEveryOpponentSpelling)
{
    // Bruvac the Grandiloquent's line.
    const QString text = QStringLiteral(
        "R:Event$ Mill | ActiveZones$ Battlefield | ValidPlayer$ {who} | ReplaceWith$ MillTwice | Description$ x\n"
        "SVar:MillTwice:DB$ ReplaceEffect | VarName$ Number | VarValue$ X\n"
        "SVar:X:ReplaceCount$Number/Twice\n");
    for (const QString &who : kOpponentWords) {
        const Line l = line(with(text, who));
        EXPECT_EQ(l.spec.kind, ReplacementSpec::MillAmountLine) << who.toStdString();
        EXPECT_TRUE(l.spec.millAmount.opponent) << who.toStdString();
    }
    EXPECT_NE(line(with(text, QStringLiteral("Opponent.withMoreLandsThanYou"))).spec.kind,
              ReplacementSpec::MillAmountLine);
}

TEST(PlayerWordPredicate, DamageChainChoosePlayerTakesEveryOpponentSpelling)
{
    // Khârn the Betrayer's line.
    const QString text =
        QStringLiteral("R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ Card.Self | ReplaceWith$ Pick | "
                       "PreventionEffect$ True | AlwaysReplace$ True | Description$ x\n"
                       "SVar:Pick:DB$ ChoosePlayer | Choices$ {who} | SubAbility$ Give\n"
                       "SVar:Give:DB$ GainControl | NewController$ ChosenPlayer | SubAbility$ Clear\n"
                       "SVar:Clear:DB$ Cleanup | ClearChosenPlayer$ True\n");
    for (const QString &who : kOpponentWords) {
        const Line l = line(with(text, who));
        EXPECT_TRUE(l.spec.bodySupported(l.face)) << who.toStdString();
    }
    const Line some = line(with(text, QStringLiteral("Opponent.withMoreLandsThanYou")));
    EXPECT_FALSE(some.spec.bodySupported(some.face));
}

TEST(PlayerWordPredicate, DrawChainTakesEveryOpponentSpelling)
{
    const QString text =
        QStringLiteral("R:Event$ Draw | ActiveZones$ Battlefield | ValidPlayer$ You | ReplaceWith$ OppDraws | "
                       "Description$ x\n"
                       "SVar:OppDraws:DB$ Draw | Defined$ {who} | NumCards$ 1\n");
    for (const QString &who : kOpponentWords) {
        const Line l = line(with(text, who));
        EXPECT_TRUE(l.spec.bodySupported(l.face)) << who.toStdString();
    }
    const Line some = line(with(text, QStringLiteral("Opponent.withMoreLandsThanYou")));
    EXPECT_FALSE(some.spec.bodySupported(some.face));
}

TEST(PlayerWordPredicate, ReplacementBodiesSplitOnForgesJoiner)
{
    // Sokrates' body joins two players with Forge's ` & `; an unspaced `&` is not Forge's joiner and stays manual.
    const QString damage = QStringLiteral("R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ Player | "
                                          "Prevent$ True | IsCombat$ True | ValidSource$ Card.Self | ReplaceWith$ Draw "
                                          "| Description$ x\n"
                                          "SVar:Draw:DB$ Draw | Defined$ {who} | NumCards$ X\n"
                                          "SVar:X:ReplaceCount$DamageAmount/HalfDown\n");
    const Line joined = line(with(damage, QStringLiteral("CardController & ReplacedTarget")));
    EXPECT_TRUE(joined.spec.bodySupported(joined.face));
    const Line unspaced = line(with(damage, QStringLiteral("CardController&ReplacedTarget")));
    EXPECT_FALSE(unspaced.spec.bodySupported(unspaced.face));

    // The draw gate's own body reads `You & ReplacedPlayer` the same way.
    const QString draw =
        QStringLiteral("R:Event$ Draw | ActiveZones$ Battlefield | ValidPlayer$ You | ReplaceWith$ Both | "
                       "Description$ x\n");
    const auto bodyOf = [&](const QString &who) {
        return ReplacementSpec::parseDrawBody(
            line(draw).face, ScriptAbility::parse(QStringLiteral("DB$ Draw | Defined$ ") + who + " | NumCards$ 1"));
    };
    ASSERT_TRUE(bodyOf(QStringLiteral("You & ReplacedPlayer")).has_value());
    EXPECT_EQ(bodyOf(QStringLiteral("You & ReplacedPlayer"))->order, (QList<bool>{false, true}));
    EXPECT_TRUE(bodyOf(QStringLiteral("ReplacedPlayer")).has_value());
    EXPECT_FALSE(bodyOf(QStringLiteral("You&ReplacedPlayer")).has_value());
}
