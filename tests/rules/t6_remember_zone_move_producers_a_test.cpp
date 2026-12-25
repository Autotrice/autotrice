// t6-remember-zone-move-producers-a: the second pass over link-memory producers on ChangeZone(All) and Play.
// The first pass (t5a) read the plain shapes; these build on it: a spell that remembers itself as it leaves the
// stack, `RememberSearcher$` on a search, a caster-chosen search that imprints, an exile pick that imprints, a
// spell off the stack that imprints, and a hand pick of a targeted player's card that forgets the older memories.
// Scripts are made-up cards.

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
} // namespace

// --- ChangeZone: a spell remembering itself as it leaves the stack ------------------------------------------------

TEST(T6RememberZoneMoveProducersA, SpellSelfExileRemembersItself)
{
    // All Hallow's Eve: the resolving sorcery exiles itself with scream counters, and the counter link reads it back.
    EXPECT_TRUE(noReason("Name:Test Eve\nManaCost:2 B\nTypes:Sorcery\n"
                         "A:SP$ ChangeZone | Origin$ Stack | Destination$ Exile | RememberChanged$ True | "
                         "SubAbility$ DBPutCounter\n"
                         "SVar:DBPutCounter:DB$ PutCounter | Defined$ Remembered | CounterType$ SCREAM | "
                         "CounterNum$ 2 | SubAbility$ DBCleanup\n"
                         "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n",
                         "param:ChangeZone.RememberChanged"));
    // Esper Origins: the flashback spell exiles itself, then returns transformed with a finality counter.
    EXPECT_TRUE(noReason("Name:Test Origins\nManaCost:1 G\nTypes:Sorcery\n"
                         "A:SP$ ChangeZone | Origin$ Stack | Destination$ Exile | RememberChanged$ True | "
                         "ConditionDefined$ Self | ConditionPresent$ Card.wasCastFromGraveyard | "
                         "SubAbility$ DBReturn\n"
                         "SVar:DBReturn:DB$ ChangeZone | Defined$ Remembered | Origin$ Exile | "
                         "Destination$ Battlefield | Transformed$ True | WithCountersType$ FINALITY | "
                         "SubAbility$ DBCleanup\n"
                         "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n",
                         "param:ChangeZone.RememberChanged"));
}

TEST(T6RememberZoneMoveProducersA, SpellSelfExileWithAnotherRememberValueStaysManual)
{
    EXPECT_TRUE(reasonsOf("Name:Test Eve\nManaCost:2 B\nTypes:Sorcery\n"
                          "A:SP$ ChangeZone | Origin$ Stack | Destination$ Exile | RememberChanged$ Maybe\n")
                    .contains(QStringLiteral("param:ChangeZone.RememberChanged")));
}

// --- ChangeZone: RememberSearcher$ on a library search -------------------------------------------------------------

TEST(T6RememberZoneMoveProducersA, RememberSearcherRemembersTheFoundCard)
{
    // Prishe's Wanderings: the found land feeds a Count$RememberedSize condition on the next link.
    EXPECT_TRUE(noReason(
        "Name:Test Wanderings\nManaCost:2 G\nTypes:Instant\n"
        "A:SP$ ChangeZone | Origin$ Library | Destination$ Battlefield | ChangeType$ Land.Basic | Tapped$ True | "
        "ChangeNum$ 1 | RememberSearcher$ True | SubAbility$ DBImmediateTrigger\n"
        "SVar:DBImmediateTrigger:DB$ ImmediateTrigger | Execute$ TrigPutCounter | "
        "ConditionCheckSVar$ Count$RememberedSize | SubAbility$ DBCleanup\n"
        "SVar:TrigPutCounter:DB$ PutCounter | ValidTgts$ Creature.YouCtrl | CounterType$ P1P1\n"
        "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n",
        "param:ChangeZone.RememberSearcher"));
    // Tempt with Discovery: each opponent's search is remembered, then the caster searches that many times.
    EXPECT_TRUE(noReason("Name:Test Tempt\nManaCost:3 G\nTypes:Sorcery\n"
                         "A:SP$ ChangeZone | Origin$ Library | Destination$ Battlefield | ChangeType$ Land.YouCtrl | "
                         "ChangeNum$ 1 | Hidden$ True | NoShuffle$ True | SubAbility$ DBOppSearch\n"
                         "SVar:DBOppSearch:DB$ ChangeZone | Origin$ Library | Destination$ Battlefield | "
                         "ChangeType$ Land | DefinedPlayer$ Opponent | RememberSearcher$ True | Optional$ True | "
                         "ChangeNum$ 1 | Hidden$ True | SubAbility$ DBSearchAgain\n"
                         "SVar:DBSearchAgain:DB$ ChangeZone | Origin$ Library | Destination$ Battlefield | "
                         "ChangeType$ Land.YouCtrl | ChangeNum$ Count$RememberedSize | Hidden$ True | "
                         "Shuffle$ True | SubAbility$ DBCleanup\n"
                         "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n",
                         "param:ChangeZone.RememberSearcher"));
}

// --- ChangeZone: Imprint on searches and picks ----------------------------------------------------------------------

TEST(T6RememberZoneMoveProducersA, ImprintOnACasterChosenSearch)
{
    // Jace, Architect of Thought: each player's library is searched by the caster, the found cards are imprinted,
    // and the next link casts them.
    EXPECT_TRUE(noReason("Name:Test Jace\nManaCost:2 U U\nTypes:Legendary Planeswalker Jace\nLoyalty:4\n"
                         "A:AB$ ChangeZone | Cost$ SubCounter<8/LOYALTY> | Planeswalker$ True | Ultimate$ True | "
                         "Origin$ Library | Destination$ Exile | DefinedPlayer$ Player | Chooser$ You | "
                         "ChangeType$ Card.nonLand | ChangeNum$ 1 | Imprint$ True | Shuffle$ True | "
                         "SubAbility$ DBPlayIt\n"
                         "SVar:DBPlayIt:DB$ Play | Defined$ Imprinted | Amount$ All | Controller$ You | "
                         "WithoutManaCost$ True | ValidSA$ Spell | Optional$ True | SubAbility$ DBCleanup\n"
                         "SVar:DBCleanup:DB$ Cleanup | ClearImprinted$ True\n",
                         "param:ChangeZone.Imprint"));
}

TEST(T6RememberZoneMoveProducersA, ImprintOnAnotherPlayersOwnSearchStaysManual)
{
    // The searched player chooses and keeps the card on their side: only the caster's choice imprints.
    EXPECT_TRUE(reasonsOf("Name:Test Search\nManaCost:1 U\nTypes:Sorcery\n"
                          "A:SP$ ChangeZone | Origin$ Library | Destination$ Exile | DefinedPlayer$ Targeted | "
                          "Chooser$ Targeted | ChangeType$ Card | ChangeNum$ 1 | Imprint$ True\n")
                    .contains(QStringLiteral("param:ChangeZone.Imprint")));
}

TEST(T6RememberZoneMoveProducersA, ImprintOnAnExilePick)
{
    // Anzrag's Rampage: the picked creature is put onto the battlefield, imprinted, then animated from Imprinted.
    EXPECT_TRUE(noReason("Name:Test Rampage\nManaCost:3 R R\nTypes:Sorcery\n"
                         "A:SP$ ChangeZone | Origin$ Exile | Destination$ Battlefield | Imprint$ True | "
                         "ChangeType$ Creature.IsRemembered | Hidden$ True | Optional$ True | ChangeNum$ 1 | "
                         "SubAbility$ DBAnimate\n"
                         "SVar:DBAnimate:DB$ Animate | Keywords$ Haste | Duration$ Permanent | "
                         "Defined$ Imprinted | SubAbility$ DBCleanup | AtEOT$ Hand\n"
                         "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True | ClearImprinted$ True\n",
                         "param:ChangeZone.Imprint"));
}

TEST(T6RememberZoneMoveProducersA, ImprintOnASpellOffTheStack)
{
    // Knowledge Pool: the cast spell is exiled and imprinted; a later Play reads IsImprinted.
    EXPECT_TRUE(noReason("Name:Test Pool\nManaCost:6\nTypes:Artifact\n"
                         "T:Mode$ SpellCast | ValidCard$ Card.wasCastFromTheirHand | Execute$ TrigExileSpell | "
                         "TriggerZones$ Battlefield\n"
                         "SVar:TrigExileSpell:DB$ ChangeZone | Defined$ TriggeredCardLKICopy | Origin$ Stack | "
                         "Destination$ Exile | Imprint$ True | RememberChanged$ True | SubAbility$ DBPlay\n"
                         "SVar:DBPlay:DB$ Play | ValidZone$ Exile | Valid$ Card.IsImprinted+!IsRemembered+nonLand | "
                         "Controller$ TriggeredCardController | WithoutManaCost$ True | Optional$ True | "
                         "SubAbility$ DBCleanup\n"
                         "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n",
                         "param:ChangeZone.Imprint"));
    // Possibility Storm: the same exile and imprint without RememberChanged.
    EXPECT_TRUE(noReason("Name:Test Storm\nManaCost:3 R R\nTypes:Enchantment\n"
                         "T:Mode$ SpellCast | ValidCard$ Card.wasCastFromTheirHand | Execute$ TrigExileSpell | "
                         "TriggerZones$ Battlefield\n"
                         "SVar:TrigExileSpell:DB$ ChangeZone | Defined$ TriggeredCardLKICopy | Origin$ Stack | "
                         "Destination$ Exile | Imprint$ True | SubAbility$ DBDig\n"
                         "SVar:DBDig:DB$ DigUntil | Defined$ TriggeredCardController | Valid$ Card | "
                         "FoundDestination$ Exile | RevealedDestination$ Exile | RememberFound$ True | "
                         "ImprintRevealed$ True | SubAbility$ DBCleanup\n"
                         "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True | ClearImprinted$ True\n",
                         "param:ChangeZone.Imprint"));
}

// --- ChangeZone: ForgetOtherRemembered$ on a targeted player's hand pick -------------------------------------------

TEST(T6RememberZoneMoveProducersA, ForgetOtherRememberedOnATargetedPlayersHandPick)
{
    // Taster of Wares: the targeted opponent's revealed cards are exiled, and only the exiled one stays remembered.
    EXPECT_TRUE(noReason(
        "Name:Test Wares\nManaCost:2 B\nTypes:Creature Goblin\nPT:3/2\n"
        "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ OppRevealX\n"
        "SVar:OppRevealX:DB$ Reveal | ValidTgts$ Opponent | NumCards$ X | RememberRevealed$ True | "
        "SubAbility$ PickOne\n"
        "SVar:PickOne:DB$ ChangeZone | Origin$ Hand | Destination$ Exile | Chooser$ You | "
        "DefinedPlayer$ Targeted | ChangeType$ Card.IsRemembered | AlreadyRevealed$ True | Mandatory$ True | "
        "ForgetOtherRemembered$ True | RememberChanged$ True | SubAbility$ DBEffect\n"
        "SVar:DBEffect:DB$ Effect | RememberObjects$ RememberedCard | StaticAbilities$ STPlay | "
        "SubAbility$ DBCleanup | ForgetOnMoved$ Exile | Duration$ AsLongAsControl | "
        "ConditionDefined$ Remembered | ConditionPresent$ Instant,Sorcery\n"
        "SVar:STPlay:Mode$ Continuous | MayPlay$ True | Affected$ Card.nonLand+IsRemembered | "
        "AffectedZone$ Exile | MayPlayIgnoreType$ True\n"
        "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\nSVar:X:Count$Valid Goblin.YouCtrl\n",
        "param:ChangeZone.ForgetOtherRemembered"));
}

// --- What stays manual ----------------------------------------------------------------------------------------------

TEST(T6RememberZoneMoveProducersA, PlayCopyRememberPlayedIsReadUnlessThePoolIsRemembered)
{
    // Kaervek, the Punisher (#2791): the resolver pauses before the link that reads the copy, so the copy exists.
    EXPECT_TRUE(noReason("Name:Test Kaervek\nManaCost:2 B\nTypes:Legendary Creature Human\nPT:3/3\n"
                         "T:Mode$ CommitCrime | ValidPlayer$ You | Execute$ TrigExile\n"
                         "SVar:TrigExile:DB$ ChangeZone | ValidTgts$ Card.Black+YouOwn | Origin$ Graveyard | "
                         "Destination$ Exile | Imprint$ True | TargetMin$ 0 | TargetMax$ 1 | SubAbility$ DBCast\n"
                         "SVar:DBCast:DB$ Play | Valid$ Card.IsImprinted | ValidZone$ Exile | CopyCard$ True | "
                         "ValidSA$ Spell | Optional$ True | RememberPlayed$ True | SubAbility$ DBLoseLife\n"
                         "SVar:DBLoseLife:DB$ LoseLife | LifeAmount$ 2 | ConditionDefined$ Remembered | "
                         "ConditionPresent$ Card\n",
                         "param:Play.RememberPlayed"));
    // Copies of cards that are remembered themselves could not be told apart from them.
    EXPECT_TRUE(reasonsOf("Name:Test Kaervek\nManaCost:2 B\nTypes:Legendary Creature Human\nPT:3/3\n"
                          "T:Mode$ CommitCrime | ValidPlayer$ You | Execute$ TrigExile\n"
                          "SVar:TrigExile:DB$ ChangeZone | ValidTgts$ Card.Black+YouOwn | Origin$ Graveyard | "
                          "Destination$ Exile | RememberChanged$ True | TargetMin$ 0 | TargetMax$ 1 | "
                          "SubAbility$ DBCast\n"
                          "SVar:DBCast:DB$ Play | Valid$ Card.IsRemembered | ValidZone$ Exile | CopyCard$ True | "
                          "ValidSA$ Spell | Optional$ True | RememberPlayed$ True\n")
                    .contains(QStringLiteral("param:Play.RememberPlayed")));
}

TEST(T6RememberZoneMoveProducersA, PlayFromAnotherResolvesMemoryStaysManual)
{
    // Living Lore: the exiled card is remembered by an earlier resolve, which the server does not keep.
    EXPECT_TRUE(reasonsOf("Name:Test Lore\nManaCost:3 U\nTypes:Creature Avatar\nPT:1/1\n"
                          "T:Mode$ DamageDealtOnce | CombatDamage$ True | ValidSource$ Card.Self | "
                          "Execute$ TrigSacLore\n"
                          "SVar:TrigSacLore:AB$ Play | Cost$ Sac<1/CARDNAME> | Defined$ Remembered | "
                          "Amount$ All | Controller$ You | WithoutManaCost$ True | ValidSA$ Spell | Optional$ True\n")
                    .contains(QStringLiteral("param:Play.nothing-remembered")));
}

TEST(T6RememberZoneMoveProducersA, ChangeZoneAllRememberedFilterMustBeReadable)
{
    // Collision of Realms (#2803): only the nontoken creatures stay remembered.
    EXPECT_TRUE(noReason("Name:Test Collision\nManaCost:5 R\nTypes:Sorcery\n"
                         "A:SP$ ChangeZoneAll | ChangeType$ Creature | RememberChanged$ Card.!token | "
                         "Origin$ Battlefield | Destination$ Library | Shuffle$ True\n",
                         "param:ChangeZoneAll.RememberChanged"));
    // A filter nobody can read stays manual.
    EXPECT_TRUE(reasonsOf("Name:Test Collision\nManaCost:5 R\nTypes:Sorcery\n"
                          "A:SP$ ChangeZoneAll | ChangeType$ Creature | RememberChanged$ Card.noSuchFilter | "
                          "Origin$ Battlefield | Destination$ Library | Shuffle$ True\n")
                    .contains(QStringLiteral("param:ChangeZoneAll.RememberChanged")));
}

TEST(T6RememberZoneMoveProducersA, ImprintLastIsReadOnlyBesideAnImprint)
{
    // Duplicant (#2762): ImprintLast$ keeps only the last card of the move imprinted.
    EXPECT_TRUE(noReason("Name:Test Duplicant\nManaCost:6\nTypes:Artifact Creature Shapeshifter\nPT:2/4\n"
                         "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | "
                         "Execute$ TrigExile\n"
                         "SVar:TrigExile:DB$ ChangeZone | Unimprint$ True | Imprint$ True | ImprintLast$ True | "
                         "Origin$ Battlefield | Destination$ Exile | ValidTgts$ Creature.!token\n",
                         "param:ChangeZone.ImprintLast"));
    // With no Imprint$ on the link there is nothing to narrow.
    EXPECT_TRUE(reasonsOf("Name:Test Duplicant\nManaCost:6\nTypes:Artifact Creature Shapeshifter\nPT:2/4\n"
                          "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | "
                          "Execute$ TrigExile\n"
                          "SVar:TrigExile:DB$ ChangeZone | ImprintLast$ True | "
                          "Origin$ Battlefield | Destination$ Exile | ValidTgts$ Creature.!token\n")
                    .contains(QStringLiteral("param:ChangeZone.ImprintLast")));
}
