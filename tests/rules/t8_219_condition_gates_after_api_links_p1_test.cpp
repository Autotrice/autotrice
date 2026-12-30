// T8-219 (part 1 of 7): the `condition:after-<api>` refusal for a gate that sits behind an earlier link.
//
// The gate is measured when the link is planned, before the earlier links have run. It stands when the earlier links
// can't write what it reads. Two writes used to be too coarse here: a Dig that reveals one card and puts it back on
// top was treated as changing the library (so an `X:Count$TopOfLibraryCMC` selector looked unstable), and a count
// fixed when the spell was cast (`Count$wasCastFromExile.A.B`) was treated as a live board read. Both are fixed in
// the shared readers (link_facts.h), so the fixtures below are the in-scope cards' scripts, trimmed to the links
// that carry the gate.

#include <QMap>
#include <QStringList>
#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/link_condition.h>
#include <libcockatrice/rules/link_facts.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{

/// The support reasons of every ability of every face of @p script.
QStringList reasonsFor(const QString &script)
{
    QStringList reasons;
    for (const CardFace &face : CardScript::parse(script).faces) {
        for (const auto &ability : checkSupport(face).abilities) {
            reasons += ability.reasons;
        }
    }
    reasons.removeDuplicates();
    return reasons;
}

/// True when @p reasons names @p reason (the coverage dump joins reasons with commas).
bool has(const QStringList &reasons, const QString &reason)
{
    return reasons.contains(reason);
}

/// True when @p reasons names an `condition:after-<api>` refusal.
bool afterReason(const QStringList &reasons)
{
    for (const QString &reason : reasons) {
        if (reason.startsWith(QLatin1String("condition:after-"))) {
            return true;
        }
    }
    return false;
}

// The in-scope cards, trimmed to the links that carry the gate. Kept verbatim otherwise.
const QMap<QString, QString> &inScopeCards()
{
    static const QMap<QString, QString> cards = {
        {QStringLiteral("Burn the Impure"),
         QStringLiteral("Name:Burn the Impure\nManaCost:1 R\nTypes:Instant\n"
                        "A:SP$ DealDamage | NumDmg$ 3 | ValidTgts$ Creature | SubAbility$ DBDamage\n"
                        "SVar:DBDamage:DB$ DealDamage | Defined$ TargetedController | NumDmg$ 3 | "
                        "ConditionDefined$ Targeted | ConditionPresent$ Creature.withInfect\n")},
        {QStringLiteral("Calming Verse"),
         QStringLiteral("Name:Calming Verse\nManaCost:3 G\nTypes:Sorcery\n"
                        "A:SP$ DestroyAll | ValidCards$ Enchantment.YouDontCtrl | SubAbility$ DBDestroyAll\n"
                        "SVar:DBDestroyAll:DB$ DestroyAll | ValidCards$ Enchantment.YouCtrl | "
                        "ConditionPresent$ Land.untapped+YouCtrl | ConditionCompare$ GE1\n")},
        {QStringLiteral("Chandra, Fire of Kaladesh"),
         QStringLiteral(
             "Name:Chandra, Fire of Kaladesh\nManaCost:1 R R\nTypes:Legendary Creature Human Shaman\nPT:2/2\n"
             "A:AB$ DealDamage | Cost$ T | ValidTgts$ Player,Planeswalker | NumDmg$ 1 | SubAbility$ DBTransform\n"
             "SVar:DBTransform:DB$ ChangeZone | Origin$ Battlefield | Destination$ Exile | RememberChanged$ True | "
             "SubAbility$ DBReturn | ConditionCheckSVar$ X | ConditionSVarCompare$ GE3\n"
             "SVar:DBReturn:DB$ ChangeZone | Defined$ Remembered | Origin$ Exile | Destination$ Battlefield | "
             "Transformed$ True | SubAbility$ DBCleanup\n"
             "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
             "SVar:X:Count$TotalDamageDoneByThisTurn\n")},
        {QStringLiteral("Convert to Slime"),
         QStringLiteral("Name:Convert to Slime\nManaCost:3 B G\nTypes:Sorcery\n"
                        "A:SP$ TargetOnly | TargetMin$ 0 | TargetMax$ 1 | ValidTgts$ Artifact | "
                        "SubAbility$ DBTarget1\n"
                        "SVar:DBTarget1:DB$ TargetOnly | TargetMin$ 0 | TargetMax$ 1 | ValidTgts$ Creature | "
                        "SubAbility$ DBTarget2\n"
                        "SVar:DBTarget2:DB$ TargetOnly | TargetMin$ 0 | TargetMax$ 1 | ValidTgts$ Enchantment | "
                        "SubAbility$ DBDestroy\n"
                        "SVar:DBDestroy:DB$ Destroy | Defined$ Targeted | RememberDestroyed$ True | "
                        "SubAbility$ DBToken\n"
                        "SVar:DBToken:DB$ Token | Condition$ Delirium | TokenScript$ g_x_x_ooze | TokenOwner$ You | "
                        "TokenPower$ X | TokenToughness$ X | SubAbility$ DBCleanup\n"
                        "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
                        "SVar:X:Remembered$CardManaCost\n")},
        {QStringLiteral("Counterbalance"),
         QStringLiteral(
             "Name:Counterbalance\nManaCost:U U\nTypes:Enchantment\n"
             "T:Mode$ SpellCast | ValidCard$ Card | ValidActivatingPlayer$ Opponent | OptionalDecider$ You | "
             "TriggerZones$ Battlefield | Execute$ TrigReveal\n"
             "SVar:TrigReveal:DB$ Dig | DigNum$ 1 | Reveal$ True | DestinationZone$ Library | LibraryPosition$ 0 | "
             "LibraryPosition2$ 0 | SubAbility$ DBCounter\n"
             "SVar:DBCounter:DB$ Counter | Defined$ TriggeredSpellAbility | ConditionPresent$ Card.cmcEQX | "
             "ConditionDefined$ TriggeredCard | ConditionCompare$ GE1\n"
             "SVar:X:Count$TopOfLibraryCMC\n")},
        {QStringLiteral("Faller's Faithful"),
         QStringLiteral("Name:Faller's Faithful\nManaCost:2 B\nTypes:Creature Human Wizard\nPT:3/1\n"
                        "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | "
                        "Execute$ TrigDestroy\n"
                        "SVar:TrigDestroy:DB$ Destroy | ValidTgts$ Creature.Other | TargetMin$ 0 | TargetMax$ 1 | "
                        "SubAbility$ DBDraw\n"
                        "SVar:DBDraw:DB$ Draw | NumCards$ 2 | Defined$ TargetedController | "
                        "ConditionDefined$ Targeted | ConditionPresent$ Card.!wasDealtDamageThisTurn\n")},
        {QStringLiteral("Flames of the Raze-Boar"),
         QStringLiteral("Name:Flames of the Raze-Boar\nManaCost:5 R\nTypes:Instant\n"
                        "A:SP$ DealDamage | NumDmg$ 4 | ValidTgts$ Creature.OppCtrl | SubAbility$ DBDealDamage\n"
                        "SVar:DBDealDamage:DB$ DamageAll | NumDmg$ 2 | "
                        "ValidCards$ Creature.NotDefinedTargeted+ControlledBy TargetedController | "
                        "ConditionPresent$ Creature.powerGE4+YouCtrl\n")},
        {QStringLiteral("Impossible Inferno"),
         QStringLiteral(
             "Name:Impossible Inferno\nManaCost:4 R\nTypes:Instant\n"
             "A:SP$ DealDamage | ValidTgts$ Creature | NumDmg$ 6 | SubAbility$ DBDig\n"
             "SVar:DBDig:DB$ Dig | Condition$ Delirium | Defined$ You | DigNum$ 1 | ChangeNum$ All | "
             "DestinationZone$ Exile | RememberChanged$ True | SubAbility$ DBEffect\n"
             "SVar:DBEffect:DB$ Effect | RememberObjects$ RememberedCard | StaticAbilities$ STPlay | "
             "SubAbility$ DBCleanup | ForgetOnMoved$ Exile\n"
             "SVar:STPlay:Mode$ Continuous | MayPlay$ True | Affected$ Card.IsRemembered | AffectedZone$ Exile\n"
             "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n")},
        {QStringLiteral("Kamahl's Sledge"),
         QStringLiteral("Name:Kamahl's Sledge\nManaCost:5 R R\nTypes:Sorcery\n"
                        "A:SP$ DealDamage | NumDmg$ 4 | ValidTgts$ Creature | SubAbility$ DBDamage | "
                        "DamageMap$ True\n"
                        "SVar:DBDamage:DB$ DealDamage | NumDmg$ 4 | Condition$ Threshold | "
                        "Defined$ TargetedController | SubAbility$ DBDamageResolve\n"
                        "SVar:DBDamageResolve:DB$ DamageResolve\n")},
        {QStringLiteral("Prophesied End"),
         QStringLiteral("Name:Prophesied End\nManaCost:1 W\nTypes:Instant\n"
                        "A:SP$ Destroy | ValidTgts$ Creature | SubAbility$ DBDraw\n"
                        "SVar:DBDraw:DB$ Draw | Defined$ TargetedController | ConditionDefined$ Targeted | "
                        "ConditionPresent$ Card.!attacking\n")},
        {QStringLiteral("Stubborn Denial"),
         QStringLiteral(
             "Name:Stubborn Denial\nManaCost:U\nTypes:Instant\n"
             "A:SP$ Counter | TargetType$ Spell | ValidTgts$ Card.nonCreature | UnlessCost$ 1 | "
             "ConditionPresent$ Creature.YouCtrl+powerGE4 | ConditionCompare$ EQ0 | SubAbility$ DBCounter\n"
             "SVar:DBCounter:DB$ Counter | Defined$ Targeted | ConditionPresent$ Creature.YouCtrl+powerGE4 | "
             "ConditionCompare$ GE1\n")},
        {QStringLiteral("Timesifter"),
         QStringLiteral(
             "Name:Timesifter\nManaCost:5\nTypes:Artifact\n"
             "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ Player | Execute$ TrigExile | "
             "TriggerZones$ Battlefield\n"
             "SVar:TrigExile:DB$ Dig | Defined$ Player | DigNum$ 1 | ChangeNum$ All | DestinationZone$ Exile | "
             "RememberChanged$ True | SubAbility$ FindHighestCMCFirst\n"
             "SVar:FindHighestCMCFirst:DB$ Bookkeeping | ImprintCards$ ValidAll Card.greatestRememberedCMC | "
             "SubAbility$ FindOne\n"
             "SVar:FindOne:DB$ Repeat | RepeatCheckSVar$ X | RepeatSVarCompare$ GE2 | "
             "ConditionCheckSVar$ X | ConditionSVarCompare$ GE2 | RepeatSubAbility$ DBClear | "
             "SubAbility$ DBAddTurn\n"
             "SVar:X:Count$ValidExile Card.IsImprinted\n")},
        {QStringLiteral("Ultimate Magic: Meteor"),
         QStringLiteral("Name:Ultimate Magic: Meteor\nManaCost:5 R\nTypes:Sorcery\nK:Foretell:5 R\n"
                        "A:SP$ DamageAll | ValidCards$ Creature | NumDmg$ 7 | SubAbility$ DBRepeat\n"
                        "SVar:DBRepeat:DB$ RepeatEach | RepeatPlayers$ Player.Opponent | "
                        "RepeatSubAbility$ DBChooseCard | ConditionCheckSVar$ X | SubAbility$ DBDestroy\n"
                        "SVar:DBChooseCard:DB$ ChooseCard | Defined$ You | "
                        "Choices$ Artifact.ControlledBy Remembered,Land.ControlledBy Remembered | "
                        "Mandatory$ True | RememberChosen$ True\n"
                        "SVar:DBDestroy:DB$ DestroyAll | ValidCards$ Permanent.IsRemembered | "
                        "ConditionCheckSVar$ X | SubAbility$ DBCleanup\n"
                        "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True | ClearChosenCard$ True\n"
                        "SVar:X:Count$wasCastFromExile.1.0\n")},
        {QStringLiteral("Azog, Moria's Ruin"),
         QStringLiteral("Name:Azog, Moria's Ruin\nManaCost:2 B\nTypes:Creature Goblin Soldier\nPT:1/3\n"
                        "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | "
                        "Execute$ TrigDestroy\n"
                        "SVar:TrigDestroy:DB$ Destroy | ValidTgts$ Creature.Other | TargetMin$ 0 | "
                        "TargetMax$ 1 | SubAbility$ DBAmass\n"
                        "SVar:DBAmass:DB$ Amass | Type$ Goblin | Num$ X | Defined$ TargetedController | "
                        "SubAbility$ DBDraw\n"
                        "SVar:DBDraw:DB$ Draw | ConditionDefined$ Targeted | ConditionPresent$ Card.YouCtrl | "
                        "NumCards$ 1\n"
                        "SVar:X:Targeted$CardPower\n")},
        {QStringLiteral("Break the Spell"),
         QStringLiteral("Name:Break the Spell\nManaCost:W\nTypes:Instant\n"
                        "A:SP$ Destroy | ValidTgts$ Enchantment | RememberLKI$ True | SubAbility$ DBDraw\n"
                        "SVar:DBDraw:DB$ Draw | ConditionDefined$ RememberedLKI | "
                        "ConditionPresent$ Permanent.YouCtrl,Card.token | ConditionCompare$ EQ1 | "
                        "SubAbility$ DBCleanup\n"
                        "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n")},
        {QStringLiteral("Demonic Junker"),
         QStringLiteral("Name:Demonic Junker\nManaCost:6 B\nTypes:Artifact Vehicle\nPT:4/3\n"
                        "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | "
                        "Execute$ TrigDestroy\n"
                        "SVar:TrigDestroy:DB$ Destroy | ValidTgts$ Creature | TargetMin$ 0 | "
                        "TargetMax$ OneEach | TargetsForEachPlayer$ True | RememberLKI$ True | "
                        "SubAbility$ DBPutCounter\n"
                        "SVar:DBPutCounter:DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | "
                        "ConditionDefined$ RememberedLKI | ConditionPresent$ Creature.YouCtrl | "
                        "ConditionCompare$ GE1 | CounterNum$ 2 | SubAbility$ DBCleanup\n"
                        "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n")},
        {QStringLiteral("Unlicensed Disintegration"),
         QStringLiteral("Name:Unlicensed Disintegration\nManaCost:1 B R\nTypes:Instant\n"
                        "A:SP$ Destroy | ValidTgts$ Creature | SubAbility$ DBDamageController\n"
                        "SVar:DBDamageController:DB$ DealDamage | Defined$ ParentTargetedController | "
                        "NumDmg$ 3 | ConditionPresent$ Artifact.YouCtrl\n")},
    };
    return cards;
}

QString card(const char *name)
{
    return inScopeCards().value(QString::fromLatin1(name));
}

} // namespace

// The Dig reveals the top card and puts it back at position 0, so `X:Count$TopOfLibraryCMC` reads the same value
// when the Counter step is reached: the gate stands.
TEST(T8_219ConditionGates, ADigThatPutsTheCardBackLeavesATopOfLibraryCountStable)
{
    EXPECT_TRUE(reasonsFor(card("Counterbalance")).isEmpty())
        << reasonsFor(card("Counterbalance")).join(' ').toStdString();
}

// The same gate after a Dig that exiles the card: the top of the library changed, and the Counter link is now
// guardable, so the gate is measured again when the step runs instead of refusing the card.
TEST(T8_219ConditionGates, ADigThatMovesTheCardLetsTheGuardRereadTheTopOfLibraryCount)
{
    const QString script =
        QStringLiteral("Name:Test Exiling Dig\nManaCost:U U\nTypes:Enchantment\n"
                       "T:Mode$ SpellCast | ValidCard$ Card | ValidActivatingPlayer$ Opponent | OptionalDecider$ You | "
                       "TriggerZones$ Battlefield | Execute$ TrigExile\n"
                       "SVar:TrigExile:DB$ Dig | DigNum$ 1 | Reveal$ True | DestinationZone$ Exile | "
                       "RememberChanged$ True | SubAbility$ DBCounter\n"
                       "SVar:DBCounter:DB$ Counter | Defined$ TriggeredSpellAbility | ConditionPresent$ Card.cmcEQX | "
                       "ConditionDefined$ TriggeredCard | ConditionCompare$ GE1\n"
                       "SVar:X:Count$TopOfLibraryCMC\n");
    EXPECT_FALSE(has(reasonsFor(script), QStringLiteral("condition:after-dig")))
        << reasonsFor(script).join(' ').toStdString();
}

// `Count$wasCastFromExile.A.B` is fixed when the spell is cast: no link of the resolve can change it, so the
// RepeatEach gate stands after the mass damage.
TEST(T8_219ConditionGates, ACastFromExileCountIsFixedAtCast)
{
    EXPECT_TRUE(reasonsFor(card("Ultimate Magic: Meteor")).isEmpty())
        << reasonsFor(card("Ultimate Magic: Meteor")).join(' ').toStdString();
}

// A count of the damage this turn is not fixed: the earlier DealDamage changes it. The guard reads it with the damage
// the resolve has dealt so far added (T8-679-s3), so the gated ChangeZone passes.
TEST(T8_219ConditionGates, ADamageCountAfterAnEarlierDamageIsReadWithTheDamageSoFar)
{
    EXPECT_FALSE(has(reasonsFor(card("Chandra, Fire of Kaladesh")), QStringLiteral("condition:after-dealdamage")))
        << reasonsFor(card("Chandra, Fire of Kaladesh")).join(' ').toStdString();
}

// The shared readers, directly.
TEST(T8_219ConditionGates, CastFixedCountKnowsCastFromExile)
{
    EXPECT_TRUE(linkfacts::castFixedCount(QStringLiteral("Count$wasCastFromExile.1.0")));
    EXPECT_TRUE(linkfacts::castFixedCount(QStringLiteral("Count$Foretold")));
    EXPECT_FALSE(linkfacts::castFixedCount(QStringLiteral("Count$TotalDamageDoneByThisTurn")));
}

TEST(T8_219ConditionGates, TopOfLibraryCountReadsTheLibrary)
{
    linkfacts::Reads reads;
    EXPECT_TRUE(linkfacts::svarReads(QStringLiteral("Count$TopOfLibraryCMC"), reads));
    EXPECT_EQ(reads.facts.bits, static_cast<quint32>(linkfacts::Library));
    EXPECT_TRUE(linkfacts::svarReads(QStringLiteral("Count$ValidLibrary Card"), reads));
    EXPECT_EQ(reads.facts.bits, static_cast<quint32>(linkfacts::Library));
}

TEST(T8_219ConditionGates, DiggingOneCardBackWritesNothing)
{
    linkfacts::Writes back;
    back.add(ScriptAbility::parse(QStringLiteral("DB$ Dig | DigNum$ 1 | DestinationZone$ Library | "
                                                 "LibraryPosition$ 0 | LibraryPosition2$ 0")));
    linkfacts::Reads library;
    library.facts.bits = linkfacts::Library;
    EXPECT_FALSE(linkfacts::conflicts(library, back));

    linkfacts::Writes exile;
    exile.add(ScriptAbility::parse(QStringLiteral("DB$ Dig | DigNum$ 1 | DestinationZone$ Exile")));
    EXPECT_TRUE(linkfacts::conflicts(library, exile));
}

// The shapes this part does not reach yet: each stays manual for the reason named, so a later part or a re-bucketing
// pass can pick it up from the same test.
TEST(T8_219ConditionGates, RemainingInScopeShapesStayManualForTheirReason)
{
    // A gate on the target after damage or a destroy, where the link that would have to be guarded isn't guardable.
    // (T8-679-s3: Impossible Inferno's Delirium gate reads graveyard types, which the damage doesn't change.)
    EXPECT_FALSE(has(reasonsFor(card("Impossible Inferno")), QStringLiteral("condition:after-dealdamage")));
    // (T8-643: Prophesied End and Faller's Faithful read the target as it was before the Destroy, so they pass.)
    EXPECT_FALSE(has(reasonsFor(card("Prophesied End")), QStringLiteral("condition:after-destroy")));
    EXPECT_FALSE(has(reasonsFor(card("Faller's Faithful")), QStringLiteral("condition:after-destroy")));
    // The shape of Calming Verse with a second link that asks something, which can't be guarded.
    EXPECT_TRUE(has(reasonsFor(QStringLiteral("Name:Test Verse\nManaCost:3 G\nTypes:Sorcery\n"
                                              "A:SP$ DestroyAll | ValidCards$ Enchantment.YouDontCtrl | "
                                              "SubAbility$ DBDraw\n"
                                              "SVar:DBDraw:DB$ Draw | NumCards$ 2 | Upto$ True | "
                                              "ConditionPresent$ Land.untapped+YouCtrl | ConditionCompare$ GE1\n")),
                    QStringLiteral("condition:after-destroyall")));
    EXPECT_TRUE(has(reasonsFor(card("Timesifter")), QStringLiteral("condition:after-dig")));
}

// #2932: a gated DestroyAll is guardable too: Calming Verse's untapped land is looked for when the second step runs.
TEST(T8_219ConditionGates, AGuardedDestroyAllClearsItsReason)
{
    const QStringList reasons = reasonsFor(card("Calming Verse"));
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(' ').toStdString();
}

// t8-444: the gated DealDamage / DamageAll / Counter links are guardable now, so these cards are planned with a
// guard that re-reads the condition when the step runs.
TEST(T8_219ConditionGates, GuardedDamageAndCounterLinksClearTheirReason)
{
    for (const char *name : {"Burn the Impure", "Flames of the Raze-Boar", "Kamahl's Sledge", "Stubborn Denial"}) {
        EXPECT_FALSE(afterReason(reasonsFor(card(name))))
            << name << ' ' << reasonsFor(card(name)).join(' ').toStdString();
    }
}

// t8-220 (part 2): a Remembered amount on a guarded link is readable when an earlier link plans the set.
TEST(T8_219ConditionGates, APlannedRememberedSetMakesItsAmountReadable)
{
    EXPECT_FALSE(afterReason(reasonsFor(card("Convert to Slime"))))
        << reasonsFor(card("Convert to Slime")).join(' ').toStdString();
}
