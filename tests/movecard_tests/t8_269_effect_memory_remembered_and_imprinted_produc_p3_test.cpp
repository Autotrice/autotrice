/** @file t8_269_effect_memory_remembered_and_imprinted_produc_p3_test.cpp
 *  @brief T8-269 (part 3): effect memory - which links count as Remembered producers for the
 *         without-producer gates, and the Remembered value forms the shared reader takes.
 *         Uses made-up scripts only.
 *  @ingroup Tests
 */

#include <QString>
#include <QStringList>
#include <gtest/gtest.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

namespace
{

/// Every blocking reason of the first face of @p text, the way the coverage dump collects them.
QStringList faceReasons(const QString &text)
{
    const rules::CardScript script = rules::CardScript::parse(text);
    if (script.faces.isEmpty()) {
        return {QStringLiteral("unparsed")};
    }
    const rules::FaceSupport support = rules::checkSupport(script.faces.first());
    QStringList reasons = support.vetoReasons;
    for (const rules::AbilitySupport &ability : support.abilities) {
        reasons += ability.reasons;
    }
    reasons.removeDuplicates();
    return reasons;
}

} // namespace

// Hint of Insanity: "target player reveals their hand. That player discards all nonland cards with the same
// name as another card in their hand." The Discard is Mode$ Defined over the revealed set, so its
// `Defined$ Remembered` names CARDS: it must not be judged as a remembered player.
TEST(T8_269Memory, DiscardModeDefinedReadsTheRememberedCards)
{
    EXPECT_EQ(faceReasons(QStringLiteral(
                  "Name:Test Reveal Then Discard\nManaCost:2 B\nTypes:Sorcery\n"
                  "A:SP$ RevealHand | ValidTgts$ Player | RememberRevealed$ True | RememberTargets$ True "
                  "| SubAbility$ DBDiscard\n"
                  "SVar:DBDiscard:DB$ Discard | Mode$ Defined | Defined$ Remembered "
                  "| DefinedCards$ ValidHand Card.IsRemembered+nonLand\n")),
              QStringList{});
}

// The same word on a Discard that makes a player choose still names the remembered player, so it needs a
// link that remembers one (Sonic Shrieker: a damaged player, once RememberDamaged records players).
TEST(T8_269Memory, DiscardOfARememberedPlayerStillNeedsAPlayerProducer)
{
    const QStringList reasons = faceReasons(
        QStringLiteral("Name:Test Damage Then Discard\nManaCost:2 R\nTypes:Instant\n"
                       "A:SP$ DealDamage | ValidTgts$ Any | NumDmg$ 2 | RememberDamaged$ True | SubAbility$ DBDiscard\n"
                       "SVar:DBDiscard:DB$ Discard | Defined$ Player.IsRemembered | Mode$ TgtChoose | NumCards$ 1\n"));
    EXPECT_TRUE(reasons.contains(QStringLiteral("defined:Discard.Player.IsRemembered-without-producer")))
        << reasons.join(QLatin1Char(',')).toStdString();
}

// Plargg and Nassari: an opponent chooses one of the exiled cards, and the two others may be cast
// (`Play | Defined$ Remembered.!ChosenCard`). The filter the shared selector reads is the same subject as a
// plain Remembered, so the form is accepted.
TEST(T8_269Memory, PlayFilteredRememberedAfterADigIsRead)
{
    EXPECT_EQ(faceReasons(QStringLiteral(
                  "Name:Test Play All But Chosen\nManaCost:3 R R\nTypes:Sorcery\n"
                  "A:SP$ DigUntil | Defined$ Player | Valid$ Card.nonLand | FoundDestination$ Exile "
                  "| RevealedDestination$ Exile | RememberFound$ True | SubAbility$ DBChoosePlayer\n"
                  "SVar:DBChoosePlayer:DB$ ChoosePlayer | Defined$ You | Choices$ Opponent | SubAbility$ DBPick\n"
                  "SVar:DBPick:DB$ ChooseCard | Defined$ ChosenPlayer | Amount$ 1 | Mandatory$ True "
                  "| Choices$ Card.IsRemembered+nonLand | ChoiceZone$ Exile | SubAbility$ DBPlay\n"
                  "SVar:DBPlay:DB$ Play | Defined$ Remembered.!ChosenCard | WithoutManaCost$ True | ValidSA$ Spell "
                  "| Optional$ True | Amount$ 2\n")),
              QStringList{});
}

// Without an earlier producer the same Play is still refused (the filter is not a memory of its own).
TEST(T8_269Memory, PlayFilteredRememberedWithoutAProducerStaysManual)
{
    const QStringList reasons = faceReasons(QStringLiteral(
        "Name:Test Play Nothing Remembered\nManaCost:3 R R\nTypes:Sorcery\n"
        "A:SP$ ChooseCard | Defined$ You | Amount$ 1 | Mandatory$ True | Choices$ Card.nonLand "
        "| SubAbility$ DBPlay\n"
        "SVar:DBPlay:DB$ Play | Defined$ Remembered.!ChosenCard | WithoutManaCost$ True | ValidSA$ Spell "
        "| Optional$ True | Amount$ 2\n"));
    EXPECT_TRUE(reasons.contains(QStringLiteral("param:Play.nothing-remembered")))
        << reasons.join(QLatin1Char(',')).toStdString();
}

// Torment of Scarabs / Torment of Venom: a GenericChoice whose fallback reads `Player.IsRemembered`. The
// branch runs for the chooser, so that form names them and needs no TempRemember$ Chooser.
TEST(T8_269Memory, FallbackNamesTheChooserAsRememberedPlayer)
{
    EXPECT_EQ(faceReasons(QStringLiteral("Name:Test Choice Fallback\nManaCost:2 B\nTypes:Enchantment\n"
                                         "A:SP$ GenericChoice | Choices$ Pay | Defined$ You | FallbackAbility$ Lose\n"
                                         "SVar:Pay:DB$ LoseLife | LifeAmount$ 3\n"
                                         "SVar:Lose:DB$ LoseLife | Defined$ Player.IsRemembered | LifeAmount$ 3\n")),
              QStringList{});
}

// A bare `Remembered` may name cards an earlier link remembered, so the fallback only reads it as the
// chooser when the script says TempRemember$ Chooser.
TEST(T8_269Memory, BareRememberedFallbackNeedsTempRemember)
{
    const QStringList reasons =
        faceReasons(QStringLiteral("Name:Test Choice Bare Remembered\nManaCost:2 B\nTypes:Instant\n"
                                   "A:SP$ GenericChoice | Choices$ Pay | FallbackAbility$ Lose\n"
                                   "SVar:Pay:DB$ LoseLife | LifeAmount$ 3\n"
                                   "SVar:Lose:DB$ LoseLife | Defined$ Remembered | LifeAmount$ 3\n"));
    EXPECT_TRUE(reasons.contains(QStringLiteral("defined:LoseLife.Remembered-without-producer")))
        << reasons.join(QLatin1Char(',')).toStdString();
}

TEST(T8_269Memory, TempRememberFallbackBindsBareRemembered)
{
    EXPECT_EQ(faceReasons(
                  QStringLiteral("Name:Test Choice Temp Remember\nManaCost:2 B\nTypes:Instant\n"
                                 "A:SP$ GenericChoice | Choices$ Pay | TempRemember$ Chooser | FallbackAbility$ Lose\n"
                                 "SVar:Pay:DB$ LoseLife | LifeAmount$ 3\n"
                                 "SVar:Lose:DB$ LoseLife | Defined$ Remembered | LifeAmount$ 3\n")),
              QStringList{});
}

// The binding itself: `Player.IsRemembered` always becomes the chooser (with its id when known), while a
// bare `Remembered` is left alone unless the script opted in.
TEST(T8_269Memory, ChooserBindingRewritesPlayerFormsOnly)
{
    const rules::ScriptAbility branch =
        rules::ScriptAbility::parse(QStringLiteral("DB$ LoseLife | Defined$ Player.IsRemembered | LifeAmount$ 3"));
    const rules::ScriptAbility bound = rules::bindTempRememberedChooser(branch, 7, false);
    EXPECT_EQ(bound.param(QStringLiteral("Defined")), QStringLiteral("RepeatEachPlayer:7"));

    const rules::ScriptAbility bare =
        rules::ScriptAbility::parse(QStringLiteral("DB$ LoseLife | Defined$ Remembered | LifeAmount$ 3"));
    EXPECT_EQ(rules::bindTempRememberedChooser(bare, 7, false).param(QStringLiteral("Defined")),
              QStringLiteral("Remembered"));
    EXPECT_EQ(rules::bindTempRememberedChooser(bare, 7, true).param(QStringLiteral("Defined")),
              QStringLiteral("RepeatEachPlayer:7"));
}
