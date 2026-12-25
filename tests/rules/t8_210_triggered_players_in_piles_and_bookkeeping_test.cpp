// t8-210: triggered players in piles and bookkeeping (a follow-up to t8-049's Still manual list).
// TwoPiles reads its Defined$ / Separator$ / Chooser$ player words through the same reader as every other
// effect (definedPlayerSupported), so a trigger's own player is accepted wherever the trigger's record fills
// it. The Bookkeeping and Draw forms below name a record field their trigger does not fill, so they stay
// manual and are pinned to their exact reason. Scripts are made-up cards in the shape the real cards use.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
/// Every reason a whole face raises: its static/replacement vetoes and each ability's own.
QStringList faceReasons(const char *text)
{
    const FaceSupport support = checkSupport(CardScript::parse(QString::fromUtf8(text)).faces[0]);
    QStringList reasons = support.vetoReasons;
    for (const AbilitySupport &ability : support.abilities) {
        reasons.append(ability.reasons);
    }
    return reasons;
}

bool has(const QStringList &reasons, const char *reason)
{
    return reasons.contains(QString::fromLatin1(reason));
}

std::string joined(const QStringList &reasons)
{
    return reasons.join(QStringLiteral(", ")).toStdString();
}

/// A face with one trigger and the SVar links it runs.
QString cardWithTrigger(const char *trigger, const char *svars)
{
    return QStringLiteral("Name:Test\nManaCost:1\nTypes:Enchantment\nT:") + QString::fromLatin1(trigger) +
           QLatin1Char('\n') + QString::fromLatin1(svars);
}
} // namespace

// Fight or Flight: "At the beginning of combat on each opponent's turn, separate all creatures that player
// controls into two piles." The phase trigger names the turn player, so Defined$ and Chooser$ may read it.
TEST(T8_210TriggeredPlayersInPiles, TwoPilesTakesThePhaseTriggersPlayer)
{
    const QString script = cardWithTrigger(
        "Mode$ Phase | Phase$ BeginCombat | ValidPlayer$ Player.Opponent | Execute$ TrigTwoPile | "
        "TriggerZones$ Battlefield",
        "SVar:TrigTwoPile:DB$ TwoPiles | Defined$ TriggeredPlayer | Chooser$ TriggeredPlayer | ValidCards$ Creature | "
        "Zone$ Battlefield | Separator$ You | ChosenPile$ DBEffect\n"
        "SVar:DBEffect:DB$ GainLife | LifeAmount$ 1");
    const QStringList reasons = faceReasons(qPrintable(script));
    EXPECT_FALSE(has(reasons, "defined:TwoPiles.TriggeredPlayer")) << joined(reasons);
}

// The Celestial Toymaker: the defending player chooses the pile. That player word is read now; the pre-made piles
// (DefinedPiles$) are not, so the card stays manual for those. FaceDown$ One is read (t8-476).
TEST(T8_210TriggeredPlayersInPiles, TwoPilesTakesTheAttackTriggersDefendingPlayer)
{
    const QString script =
        cardWithTrigger("Mode$ Attacks | ValidCard$ Card.Self | TriggerZones$ Battlefield | Execute$ Separate",
                        "SVar:Separate:DB$ TwoPiles | Defined$ You | DefinedPiles$ Imprinted,Remembered | "
                        "Chooser$ TriggeredDefendingPlayer | ChosenPile$ DBHand | FaceDown$ One\n"
                        "SVar:DBHand:DB$ GainLife | LifeAmount$ 1");
    const QStringList reasons = faceReasons(qPrintable(script));
    EXPECT_FALSE(has(reasons, "defined:TwoPiles.TriggeredDefendingPlayer")) << joined(reasons);
    // The piles come from memory: that stays manual. FaceDown$ One is read now (t8-476).
    EXPECT_TRUE(has(reasons, "param:TwoPiles.DefinedPiles")) << joined(reasons);
    EXPECT_FALSE(has(reasons, "param:TwoPiles.FaceDown")) << joined(reasons);
}

// Separator$ and Chooser$ read the same player words as Defined$.
TEST(T8_210TriggeredPlayersInPiles, TwoPilesSeparatorAndChooserTakeTriggeredPlayers)
{
    const QString script =
        cardWithTrigger("Mode$ Attacks | ValidCard$ Card.Self | Execute$ TrigPile",
                        "SVar:TrigPile:DB$ TwoPiles | Defined$ You | Separator$ TriggeredDefendingPlayer | "
                        "Chooser$ TriggeredAttackerController");
    const QStringList reasons = faceReasons(qPrintable(script));
    EXPECT_FALSE(has(reasons, "defined:TwoPiles.TriggeredDefendingPlayer")) << joined(reasons);
    EXPECT_FALSE(has(reasons, "defined:TwoPiles.TriggeredAttackerController")) << joined(reasons);
}

// A counter trigger names no player, so the same word stays manual there.
TEST(T8_210TriggeredPlayersInPiles, TwoPilesTriggeredPlayerNeedsTheTriggersRecord)
{
    const QString script =
        cardWithTrigger("Mode$ CounterAddedOnce | ValidCard$ Card.Self | CounterType$ P1P1 | Execute$ TrigPile",
                        "SVar:TrigPile:DB$ TwoPiles | Defined$ TriggeredPlayer | Separator$ You");
    const QStringList reasons = faceReasons(qPrintable(script));
    EXPECT_TRUE(has(reasons, "defined:TwoPiles.TriggeredPlayer")) << joined(reasons);
}

// Backdraft: a damage trigger's record names the source's controller, so Bookkeeping reads it (the per-source
// damage tally that keeps the card manual is its own engine piece).
TEST(T8_210TriggeredPlayersInPiles, BookkeepingTakesTheDamageTriggersSourceController)
{
    const QString script =
        cardWithTrigger("Mode$ DamageDone | ValidSource$ Card.Self | Execute$ TrigRemember | Static$ True",
                        "SVar:TrigRemember:DB$ Bookkeeping | Defined$ TriggeredSourceController | "
                        "RememberObjects$ TriggeredSourceController");
    const QStringList reasons = faceReasons(qPrintable(script));
    EXPECT_FALSE(has(reasons, "defined:Bookkeeping.TriggeredSourceController")) << joined(reasons);
}

// Yume, Chronicler of Valor: who spent mana on the spell is not in the offer record, so the combined player
// word stays manual.
TEST(T8_210TriggeredPlayersInPiles, DrawManaSpenderStaysManual)
{
    const QString script =
        cardWithTrigger("Mode$ SpellCast | ValidCard$ Card | Execute$ TrigDraw",
                        "SVar:TrigDraw:DB$ Draw | Defined$ You & TriggeredSpellAbility>ManaSpender.Other");
    const QStringList reasons = faceReasons(qPrintable(script));
    EXPECT_TRUE(has(reasons, "defined:Draw.You & TriggeredSpellAbility>ManaSpender.Other")) << joined(reasons);
}
