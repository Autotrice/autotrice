// t5a-remember-zone-move-producers-b: link-memory producers on the draw, counter, destroy and dig APIs.
// RememberDrawn / RememberCountered / RememberForCounter / RememberCounteredSA / RememberLKI / RememberAllObjects /
// ForgetOtherTargets / RememberRevealed / RememberMovedToZone / Imprint / ImprintRevealed / ImprintFound /
// ImprintSacrificed are read on the shapes the server keeps the moved cards for. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList reasonsOf(const char *text)
{
    const FaceSupport s = checkSupport(CardScript::parse(QString::fromLatin1(text)).faces[0]);
    QStringList all;
    for (const auto &a : s.abilities) {
        all.append(a.reasons);
    }
    return all;
}

::testing::AssertionResult noReason(const char *text, const char *reason)
{
    const QStringList r = reasonsOf(text);
    if (r.contains(QString::fromLatin1(reason))) {
        return ::testing::AssertionFailure()
               << reason << " still refused; all reasons: " << r.join(QStringLiteral(", ")).toStdString();
    }
    return ::testing::AssertionSuccess();
}

::testing::AssertionResult hasReason(const char *text, const char *reason)
{
    const QStringList r = reasonsOf(text);
    if (!r.contains(QString::fromLatin1(reason))) {
        return ::testing::AssertionFailure()
               << reason << " not refused; all reasons: " << r.join(QStringLiteral(", ")).toStdString();
    }
    return ::testing::AssertionSuccess();
}
} // namespace

// --- Draw -----------------------------------------------------------------------------------------------------------

TEST(RememberZoneMoveProducersB, DrawRemembersTheDrawnCards)
{
    // A RememberDrawn draw feeding a link that reads how many were drawn.
    EXPECT_TRUE(noReason("Name:Test Draw\nManaCost:U\nTypes:Sorcery\n"
                         "A:SP$ Draw | NumCards$ 2 | RememberDrawn$ True | SubAbility$ DBGain\n"
                         "SVar:DBGain:DB$ GainLife | LifeAmount$ X\n"
                         "SVar:X:Remembered$Amount\n",
                         "param:Draw.RememberDrawn"));
}

TEST(RememberZoneMoveProducersB, DrawRememberedAfterAnotherLinkStaysManual)
{
    // The earlier link may change the library the draw reads, so the drawn cards aren't planned.
    EXPECT_TRUE(hasReason("Name:Test Draw Late\nManaCost:U\nTypes:Sorcery\n"
                          "A:SP$ Mill | NumCards$ 1 | SubAbility$ DBDraw\n"
                          "SVar:DBDraw:DB$ Draw | NumCards$ 1 | RememberDrawn$ True | SubAbility$ DBGain\n"
                          "SVar:DBGain:DB$ GainLife | LifeAmount$ X\n"
                          "SVar:X:Remembered$Amount\n",
                          "param:Draw.RememberDrawn"));
}

TEST(RememberZoneMoveProducersB, DrawRememberedStillNeedsAReadableFollower)
{
    // A RememberDrawn draw followed by a link that reads nothing of it: the drawn cards stay unread.
    EXPECT_TRUE(hasReason("Name:Test Draw Unread\nManaCost:U\nTypes:Sorcery\n"
                          "A:SP$ Draw | NumCards$ 1 | RememberDrawn$ True | SubAbility$ DBDestroy\n"
                          "SVar:DBDestroy:DB$ Destroy | ValidTgts$ Creature\n",
                          "param:Draw.RememberDrawn"));
}

// --- Counter --------------------------------------------------------------------------------------------------------

TEST(RememberZoneMoveProducersB, CounterRemembersTheCounteredCard)
{
    // Delay: the countered spell is exiled with time counters and gains suspend.
    EXPECT_TRUE(noReason("Name:Test Delay\nManaCost:1 U\nTypes:Instant\n"
                         "A:SP$ Counter | TargetType$ Spell | ValidTgts$ Card | RememberCountered$ True | "
                         "Destination$ Exile | SubAbility$ DBPutCounter\n"
                         "SVar:DBPutCounter:DB$ PutCounter | Defined$ Remembered | CounterNum$ 3 | CounterType$ TIME\n",
                         "param:Counter.RememberCountered"));
}

TEST(RememberZoneMoveProducersB, CounterRemembersForTheLaterLink)
{
    // Absorb Energy's shape: the countered spell's types are read by the next link.
    EXPECT_TRUE(noReason("Name:Test Absorb\nManaCost:1 U U\nTypes:Instant\n"
                         "A:SP$ Counter | TargetType$ Spell | ValidTgts$ Card | RememberForCounter$ True | "
                         "SubAbility$ DBGain\n"
                         "SVar:DBGain:DB$ GainLife | LifeAmount$ X\n"
                         "SVar:X:Remembered$Amount\n",
                         "param:Counter.RememberForCounter"));
}

TEST(RememberZoneMoveProducersB, CounterRemembersCounteredSA)
{
    // Glen Elendra's Answer: one token for each countered spell or ability.
    EXPECT_TRUE(noReason("Name:Test Answer\nManaCost:2 U U\nTypes:Instant\n"
                         "A:SP$ Counter | Defined$ ValidStack Spell.OppCtrl,Activated.OppCtrl,Triggered.OppCtrl | "
                         "RememberCounteredSA$ True | SubAbility$ DBGain\n"
                         "SVar:DBGain:DB$ GainLife | LifeAmount$ X\n"
                         "SVar:X:Count$RememberedSize\n",
                         "param:Counter.RememberCounteredSA"));
}

TEST(RememberZoneMoveProducersB, CounterSplicedMemoryStaysManual)
{
    // Minamo's Meddling reads the cards spliced onto the countered spell; splice isn't modelled.
    EXPECT_TRUE(
        hasReason("Name:Test Meddling\nManaCost:2 U U\nTypes:Instant\n"
                  "A:SP$ Counter | TargetType$ Spell | ValidTgts$ Card | "
                  "RememberSplicedOntoCounteredSpell$ True | SubAbility$ DBDiscard\n"
                  "SVar:DBDiscard:DB$ Discard | Defined$ TargetedController | DiscardValid$ Card.sharesNameWith "
                  "Remembered | Mode$ RevealDiscardAll\n",
                  "param:Counter.RememberSplicedOntoCounteredSpell"));
}

TEST(RememberZoneMoveProducersB, CounterMemoryOnlyTakesTrue)
{
    EXPECT_TRUE(hasReason("Name:Test Delay Maybe\nManaCost:1 U\nTypes:Instant\n"
                          "A:SP$ Counter | TargetType$ Spell | ValidTgts$ Card | RememberCountered$ Maybe\n",
                          "param:Counter.RememberCountered"));
}

// --- Destroy --------------------------------------------------------------------------------------------------------

TEST(RememberZoneMoveProducersB, DestroyRemembersTheDestroyedCardsAsLKI)
{
    // Break the Spell: the destroyed permanent is remembered for the draw gate.
    EXPECT_TRUE(noReason("Name:Test Break\nManaCost:W\nTypes:Instant\n"
                         "A:SP$ Destroy | ValidTgts$ Enchantment | RememberLKI$ True | SubAbility$ DBDraw\n"
                         "SVar:DBDraw:DB$ Draw | NumCards$ 1\n",
                         "param:Destroy.RememberLKI"));
}

TEST(RememberZoneMoveProducersB, DestroyLKIOnlyTakesTrue)
{
    EXPECT_TRUE(hasReason("Name:Test Break Maybe\nManaCost:W\nTypes:Instant\n"
                          "A:SP$ Destroy | ValidTgts$ Enchantment | RememberLKI$ Maybe\n",
                          "param:Destroy.RememberLKI"));
}

TEST(RememberZoneMoveProducersB, DestroyForgetsOtherTargets)
{
    // Afflicted Deserter: the artifact is the only remembered card afterwards.
    EXPECT_TRUE(noReason("Name:Test Deserter\nManaCost:2 R\nTypes:Creature Human\nPT:2/1\n"
                         "A:SP$ Destroy | ValidTgts$ Artifact | RememberTargets$ True | ForgetOtherTargets$ True | "
                         "SubAbility$ DBGain\n"
                         "SVar:DBGain:DB$ GainLife | LifeAmount$ X\n"
                         "SVar:X:Remembered$Amount\n",
                         "param:Destroy.ForgetOtherTargets"));
}

TEST(RememberZoneMoveProducersB, DestroyForgetOtherTargetsOnlyTakesTrue)
{
    EXPECT_TRUE(hasReason("Name:Test Deserter Maybe\nManaCost:2 R\nTypes:Creature Human\nPT:2/1\n"
                          "A:SP$ Destroy | ValidTgts$ Artifact | RememberTargets$ True | ForgetOtherTargets$ Maybe\n",
                          "param:Destroy.ForgetOtherTargets"));
    // Forgetting the others without a target of its own leaves nothing to read.
    EXPECT_TRUE(hasReason("Name:Test Deserter Alone\nManaCost:2 R\nTypes:Creature Human\nPT:2/1\n"
                          "A:SP$ Destroy | ValidTgts$ Artifact | ForgetOtherTargets$ True\n",
                          "param:Destroy.ForgetOtherTargets"));
}

TEST(RememberZoneMoveProducersB, DestroyAllRemembersAllObjects)
{
    // Angrath: the destroyed creatures' power is summed by the next link.
    EXPECT_TRUE(noReason("Name:Test Angrath\nManaCost:4 B R\nTypes:Planeswalker Angrath\nLoyalty:5\n"
                         "A:AB$ DestroyAll | Cost$ SubCounter<11/LOYALTY> | Planeswalker$ True | "
                         "ValidTgts$ Opponent | ValidCards$ Creature | RememberAllObjects$ True | "
                         "SubAbility$ DBDamage\n"
                         "SVar:DBDamage:DB$ DealDamage | Defined$ Targeted | NumDmg$ X\n"
                         "SVar:X:RememberedLKI$CardPower\n",
                         "param:DestroyAll.RememberAllObjects"));
}

// --- Dig ------------------------------------------------------------------------------------------------------------

TEST(RememberZoneMoveProducersB, DigRemembersTheRevealedCards)
{
    // Dihada: the revealed cards are read afterwards.
    EXPECT_TRUE(noReason("Name:Test Dihada\nManaCost:3 W\nTypes:Planeswalker Dihada\nLoyalty:4\n"
                         "A:AB$ Dig | Cost$ SubCounter<3/LOYALTY> | Planeswalker$ True | DigNum$ 4 | Reveal$ True | "
                         "ChangeNum$ Any | Defined$ You | ChangeValid$ Card.Legendary | "
                         "DestinationZone2$ Graveyard | SubAbility$ DBGain | RememberRevealed$ True\n"
                         "SVar:DBGain:DB$ GainLife | LifeAmount$ X\n"
                         "SVar:X:Remembered$Amount\n",
                         "param:Dig.RememberRevealed"));
}

TEST(RememberZoneMoveProducersB, DigRemembersTheMovedZone)
{
    // Discerning Taste: the cards put into the graveyard are remembered for the life gain.
    EXPECT_TRUE(noReason("Name:Test Taste\nManaCost:2 B\nTypes:Sorcery\n"
                         "A:SP$ Dig | DigNum$ 4 | DestinationZone2$ Graveyard | NoReveal$ True | "
                         "RememberMovedToZone$ 2 | SubAbility$ DBGain\n"
                         "SVar:DBGain:DB$ GainLife | LifeAmount$ X\n"
                         "SVar:X:Remembered$Amount\n",
                         "param:Dig.RememberMovedToZone"));
}

TEST(RememberZoneMoveProducersB, DigImprintsFromASpellIntoTheResolveMemory)
{
    // Reviving Vapors: the picked card is imprinted for a later link of the same spell.
    EXPECT_TRUE(noReason("Name:Test Vapors\nManaCost:2 W U\nTypes:Instant\n"
                         "A:SP$ Dig | DigNum$ 3 | Reveal$ True | SkipReorder$ True | ChangeNum$ 1 | "
                         "ChangeValid$ Card | LibraryPosition2$ 0 | RememberRevealed$ True | Imprint$ True | "
                         "SubAbility$ DBGain\n"
                         "SVar:DBGain:DB$ GainLife | LifeAmount$ X\n"
                         "SVar:X:Imprinted$CardManaCost\n",
                         "param:Dig.Imprint"));
}

// --- PeekAndReveal / RevealHand --------------------------------------------------------------------------------------

TEST(RememberZoneMoveProducersB, PeekAndRevealImprintsFromASpell)
{
    // A spell has no permanent to keep the revealed cards on, so they stay in the resolve's memory.
    EXPECT_TRUE(noReason("Name:Test Peek\nManaCost:U\nTypes:Sorcery\n"
                         "A:SP$ PeekAndReveal | PeekAmount$ 1 | NoPeek$ True | ImprintRevealed$ True | "
                         "SubAbility$ DBGain\n"
                         "SVar:DBGain:DB$ GainLife | LifeAmount$ X\n"
                         "SVar:X:Imprinted$CardManaCost\n",
                         "param:PeekAndReveal.ImprintRevealed"));
}

TEST(RememberZoneMoveProducersB, RevealHandImprintsFromASpell)
{
    // Dreams of Steel and Oil: the revealed hand cards are chosen from as Imprinted.
    EXPECT_TRUE(noReason("Name:Test Dreams\nManaCost:B\nTypes:Sorcery\n"
                         "A:SP$ RevealHand | ValidTgts$ Opponent | ImprintRevealed$ True | RememberTargets$ True | "
                         "SubAbility$ DBGain\n"
                         "SVar:DBGain:DB$ GainLife | LifeAmount$ X\n"
                         "SVar:X:Imprinted$CardManaCost\n",
                         "param:RevealHand.ImprintRevealed"));
}

// --- DigUntil / SacrificeAll ----------------------------------------------------------------------------------------

TEST(RememberZoneMoveProducersB, DigUntilImprintsFromASpell)
{
    // Venture Forth: the found land is imprinted for the play link.
    EXPECT_TRUE(noReason("Name:Test Venture\nManaCost:3 G\nTypes:Sorcery\n"
                         "A:SP$ DigUntil | Defined$ You | Valid$ Permanent.Land | ValidDescription$ land | "
                         "FoundDestination$ Exile | RevealedDestination$ Exile | ImprintFound$ True | "
                         "RememberRevealed$ True | SubAbility$ DBDraw\n"
                         "SVar:DBDraw:DB$ Draw | NumCards$ 1\n",
                         "param:DigUntil.ImprintFound"));
}

TEST(RememberZoneMoveProducersB, SacrificeAllImprintsTheSacrificedCards)
{
    // Knowledge Vault: the sacrificed permanent is the Imprinted gate of the next links.
    EXPECT_TRUE(noReason("Name:Test Vault\nManaCost:4\nTypes:Artifact\n"
                         "A:AB$ SacrificeAll | Cost$ 0 | Defined$ Self | ImprintSacrificed$ True | "
                         "SubAbility$ DBDraw\n"
                         "SVar:DBDraw:DB$ Draw | NumCards$ 1\n",
                         "param:SacrificeAll.ImprintSacrificed"));
}
