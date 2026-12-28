// F1-4: a pick that asks nobody ("sacrifice this", "discard your hand", "discard N at random") may follow an earlier
// effect; any pick where a player chooses stays manual. Fixtures are made-up scripts in Forge's syntax.

#include <QMap>
#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/paused_pick.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList reasonsOf(const QString &spell, const QString &sub)
{
    CardFace face;
    face.abilities.append(ScriptAbility::parse(spell));
    face.svars.insert("B", sub);
    return checkSupport(face).abilities[0].reasons;
}

const QString kToken = QStringLiteral("SP$ Token | TokenScript$ w_1_1_soldier | SubAbility$ B");
const QString kFetch = QStringLiteral("SP$ ChangeZone | Origin$ Library | Destination$ Hand | ChangeType$ Card | "
                                      "Hidden$ True | SubAbility$ B");
} // namespace

TEST(UnpromptedAfter, SacrificeSelfAfterTokenIsAccepted)
{
    EXPECT_TRUE(reasonsOf(kToken, "DB$ Sacrifice").isEmpty());
    EXPECT_TRUE(reasonsOf(kToken, "DB$ Sacrifice | SacValid$ Self").isEmpty());
    EXPECT_TRUE(reasonsOf(kToken, "DB$ Sacrifice | SacValid$ Card.Self | Amount$ 1").isEmpty());
}

TEST(UnpromptedAfter, DiscardHandAndRandomAfterFetchAreAccepted)
{
    EXPECT_TRUE(reasonsOf(kFetch, "DB$ Discard | Defined$ You | Mode$ Hand").isEmpty());
    EXPECT_TRUE(reasonsOf(kFetch, "DB$ Discard | Defined$ You | Mode$ Random | NumCards$ 2").isEmpty());
    EXPECT_TRUE(reasonsOf(kFetch, "DB$ Discard | Defined$ Player.Opponent | Mode$ Random").isEmpty());
}

// F1-6: the resolver runs the first part, then asks one player for a plain last pick.
TEST(UnpromptedAfter, PlainLastPickByOnePlayerIsAccepted)
{
    EXPECT_TRUE(reasonsOf(kToken, "DB$ Sacrifice | SacValid$ Creature").isEmpty());
    EXPECT_TRUE(reasonsOf(kToken, "DB$ Sacrifice | Defined$ You | SacValid$ Creature | Amount$ 2").isEmpty());
    EXPECT_TRUE(reasonsOf(kFetch, "DB$ Discard | Defined$ You | Mode$ TgtChoose").isEmpty());
    EXPECT_TRUE(reasonsOf(kFetch, "DB$ Discard | Defined$ You | Mode$ TgtChoose | NumCards$ 2").isEmpty());
}

TEST(UnpromptedAfter, OtherChosenPicksStayRefused)
{
    const QStringList afterFetch{"prompt:after-changezone"};
    EXPECT_TRUE(reasonsOf(kFetch, "DB$ Discard | Defined$ Player.Opponent | Mode$ TgtChoose").isEmpty());
    EXPECT_EQ(reasonsOf(kFetch, "DB$ Discard | Defined$ Player.Opponent | Mode$ TgtChoose | Optional$ True"),
              afterFetch);
    EXPECT_EQ(reasonsOf(kFetch, "DB$ Discard | Defined$ You | Mode$ TgtChoose | AnyNumber$ True"), afterFetch);
    // Remembering what the pick took asks nothing more (#3294).
    EXPECT_TRUE(reasonsOf(kFetch, "DB$ Discard | Defined$ You | Mode$ TgtChoose | RememberDiscarded$ True").isEmpty());
    EXPECT_EQ(reasonsOf(kToken, "DB$ Sacrifice | SacValid$ Creature | Optional$ True"),
              QStringList{"prompt:after-token"});
    EXPECT_EQ(reasonsOf(kToken, "DB$ Sacrifice | SacValid$ Self | Optional$ True"), QStringList{"prompt:after-token"});
    EXPECT_TRUE(reasonsOf(kFetch, "DB$ Discard | Defined$ You | Mode$ Random | NumCards$ X")
                    .contains("prompt:after-changezone"));
    // A random discard with a restricted pool asks nobody: the pick handler runs it against the live hand.
    EXPECT_TRUE(reasonsOf(kFetch, "DB$ Discard | Defined$ You | Mode$ Random | DiscardValid$ Land").isEmpty());
    // Remembering an unprompted discard asks nothing (automated by #1719): the hand discard still runs on the live hand.
    EXPECT_TRUE(reasonsOf(kFetch, "DB$ Discard | Defined$ You | Mode$ Hand | RememberDiscarded$ True").isEmpty());
}

// The shared Mode$ table's quiet rows are not all unprompted: Mode$ Defined and Mode$ RevealDiscardAll are quiet at
// resolve yet must stay prompted behind an earlier hand change.
TEST(UnpromptedAfter, DefinedAndRevealDiscardAllStayPrompted)
{
    const ScriptAbility defined =
        ScriptAbility::parse("DB$ Discard | Defined$ You | Mode$ Defined | DefinedCards$ ValidHand Card");
    EXPECT_FALSE(discardModeAsks(defined));
    EXPECT_FALSE(unpromptedPick(defined));
    EXPECT_EQ(reasonsOf(kFetch, "DB$ Discard | Defined$ You | Mode$ Defined | DefinedCards$ ValidHand Card"),
              QStringList{"prompt:after-changezone"});
    const ScriptAbility revealAll = ScriptAbility::parse(
        "DB$ Discard | Defined$ Player.Opponent | Mode$ RevealDiscardAll | DiscardValid$ Card.nonLand");
    EXPECT_FALSE(discardModeAsks(revealAll));
    EXPECT_FALSE(unpromptedPick(revealAll));
    EXPECT_EQ(reasonsOf(kFetch, "DB$ Discard | Defined$ Player.Opponent | Mode$ RevealDiscardAll | "
                                "DiscardValid$ Card.nonLand"),
              QStringList{"prompt:after-changezone"});
}

TEST(UnpromptedAfter, SecondPickAfterAPickStaysRefused)
{
    CardFace face;
    face.abilities.append(ScriptAbility::parse("SP$ Discard | Defined$ You | Mode$ Hand | SubAbility$ B"));
    face.svars.insert("B", "DB$ Discard | Defined$ Player.Opponent | Mode$ TgtChoose");
    EXPECT_TRUE(checkSupport(face).abilities[0].reasons.isEmpty());
    face.svars.insert("B", "DB$ Discard | Defined$ Player.Opponent | Mode$ TgtChoose | Optional$ True");
    EXPECT_EQ(checkSupport(face).abilities[0].reasons, QStringList{"prompt:after-discard"});
}

// P1b: Forge reads a missing Defined$ as the controller, so "discard your hand" and "discard N at random" need no
// Defined$ to be picked when the step runs.
TEST(UnpromptedAfter, DiscardWithoutDefinedMeansTheController)
{
    EXPECT_TRUE(reasonsOf(kFetch, "DB$ Discard | Mode$ Hand").isEmpty());
    EXPECT_TRUE(reasonsOf(kFetch, "DB$ Discard | Mode$ Random | NumCards$ 3").isEmpty());
    EXPECT_TRUE(reasonsOf(kToken, "DB$ Discard | Mode$ Hand").isEmpty());
}

// P1b: the wording of the question (TgtPrompt$, SacMessage$) doesn't change who is asked or what.
TEST(UnpromptedAfter, QuestionWordingDoesNotKeepAPickManual)
{
    EXPECT_TRUE(reasonsOf(kToken, "DB$ Sacrifice | ValidTgts$ Opponent | TgtPrompt$ Select an opponent | "
                                  "SacValid$ Creature | Amount$ 1")
                    .isEmpty());
    EXPECT_TRUE(
        reasonsOf(kToken,
                  "DB$ Sacrifice | Defined$ Opponent | SacValid$ Creature.!token | SacMessage$ nontoken creature")
            .isEmpty());
    EXPECT_EQ(
        reasonsOf(kToken, "DB$ Sacrifice | Defined$ Opponent | SacValid$ Creature | SacMessage$ x | Optional$ True"),
        QStringList{"prompt:after-token"});
}

namespace
{
QStringList faceReasons(const QString &text)
{
    const CardScript script = CardScript::parse(text);
    QStringList all;
    for (const AbilitySupport &a : checkSupport(script.faces[0]).abilities) {
        all += a.reasons;
    }
    return all;
}
} // namespace

// P1b: a revealed-hand pick (the caster chooses) asks after an earlier link, like a plain chosen discard.
TEST(UnpromptedAfter, RevealYouChooseAfterAnEarlierLinkIsAccepted)
{
    EXPECT_TRUE(
        reasonsOf(kFetch, "DB$ Discard | Defined$ Player.Opponent | Mode$ RevealYouChoose | NumCards$ 1").isEmpty());
    // The "may" is the opponent's, and the server asks that player only for a Mode$ TgtChoose pick (#3838).
    QStringList optional =
        reasonsOf(kFetch, "DB$ Discard | Defined$ Player.Opponent | Mode$ RevealYouChoose | Optional$ True");
    optional.sort();
    EXPECT_EQ(optional, (QStringList{"param:Discard.Optional", "prompt:after-changezone"}));
}

// P1b: Condition$ Kicked is decided when the chain is expanded, so a kicked pick behind another pick is judged alone.
TEST(UnpromptedAfter, KickedPickAfterAPickIsAccepted)
{
    CardFace face;
    face.abilities.append(ScriptAbility::parse("SP$ Draw | NumCards$ 1 | SubAbility$ B"));
    face.svars.insert("B", "DB$ Discard | Defined$ You | Mode$ TgtChoose | NumCards$ 1 | SubAbility$ C");
    face.svars.insert("C", "DB$ Discard | Condition$ Kicked | Defined$ Player.Opponent | Mode$ TgtChoose");
    EXPECT_TRUE(checkSupport(face).abilities[0].reasons.isEmpty());
}

// P1b: a Remembered-gated sacrifice of the source asks nobody, so it follows the move that remembered.
TEST(UnpromptedAfter, RememberedGatedSelfSacrificeAfterAMoveIsNotAPrompt)
{
    EXPECT_FALSE(reasonsOf(kFetch, "DB$ Sacrifice | SacValid$ Self | ConditionDefined$ Remembered | "
                                   "ConditionPresent$ Card | ConditionCompare$ EQ0")
                     .contains("prompt:after-changezone"));
}
