// T8-266 (part 5): a loop body's amount, gate or pile branch that reads the chain's remembered set. The scripts are
// the real card texts, trimmed to the lines the rules reader needs.

#include <QMap>
#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/repeat_each.h>
#include <libcockatrice/rules/script_support.h>

namespace
{

QStringList reasonsOf(const QString &script)
{
    rules::CardScriptLibrary library;
    library.addScript(QStringLiteral("probe"), script);
    const auto loaded = library.load(QStringLiteral("probe"));
    if (!loaded || loaded->faces.isEmpty()) {
        return {QStringLiteral("unparsed")};
    }
    QStringList reasons;
    const rules::FaceSupport support = rules::checkSupport(loaded->faces.first());
    reasons.append(support.vetoReasons);
    for (const rules::AbilitySupport &ability : support.abilities) {
        reasons.append(ability.reasons);
    }
    reasons.removeDuplicates();
    return reasons;
}

const QString kKamahl = QStringLiteral("Name:Kamahl's Summons\n"
                        "ManaCost:3 G\n"
                        "Types:Sorcery\n"
                        "A:SP$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBChoose | StackDescription$ SpellDescription | SubAbility$ DBRepeatToken | SpellDescription$ Each player may reveal any number of creature cards from their hand. Then each player creates a 2/2 green Bear creature token for each card they revealed this way.\n"
                        "SVar:DBChoose:DB$ Reveal | Defined$ Player.IsRemembered | AnyNumber$ True | RevealValid$ Creature | RememberRevealed$ True\n"
                        "SVar:DBRepeatToken:DB$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBToken | SubAbility$ DBCleanup | ChangeZoneTable$ True\n"
                        "SVar:DBToken:DB$ Token | TokenAmount$ X | TokenScript$ g_2_2_bear | TokenOwner$ Player.IsRemembered\n"
                        "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
                        "SVar:X:Count$ValidHand Card.IsRemembered+RememberedPlayerCtrl\n"
                        "SVar:Y:Count$ValidHand Creature.YouCtrl\n");

const QString kMarch = QStringLiteral("Name:March of Souls\n"
                        "ManaCost:4 W\n"
                        "Types:Sorcery\n"
                        "A:SP$ DestroyAll | ValidCards$ Creature | RememberDestroyed$ True | NoRegen$ True | SubAbility$ DBRepeat | SpellDescription$ Destroy all creatures.\n"
                        "SVar:DBRepeat:DB$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBToken | SubAbility$ DBCleanup | ChangeZoneTable$ True\n"
                        "SVar:DBToken:DB$ Token | TokenAmount$ X | TokenScript$ w_1_1_spirit_flying | TokenOwner$ Player.IsRemembered | SpellDescription$ They can't be regenerated. For each creature destroyed this way, its controller creates a 1/1 white Spirit creature token with flying.\n"
                        "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
                        "SVar:X:RememberedLKI$Valid Card.RememberedPlayerCtrl\n");

const QString kGarruk = QStringLiteral("Name:Garruk, Veiled Butcher\n"
                        "ManaCost:3 B B\n"
                        "Types:Legendary Planeswalker Garruk\n"
                        "Loyalty:5\n"
                        "R:Event$ Moved | ValidLKI$ Creature.OppCtrl | Origin$ Battlefield | Destination$ Graveyard | ActiveZones$ Battlefield | ReplaceWith$ DBExile | Description$ If a creature an opponent controls would die, exile it instead.\n"
                        "SVar:DBExile:DB$ ChangeZone | Defined$ ReplacedCard | Origin$ Battlefield | Destination$ Exile\n"
                        "A:AB$ Pump | Cost$ AddCounter<2/LOYALTY> | Planeswalker$ True | NumAtt$ -4 | NumDef$ -1 | IsCurse$ True | Duration$ UntilYourNextTurn | TargetMin$ 0 | TargetMax$ 1 | ValidTgts$ Creature | SpellDescription$ Up to one target creature gets -4/-1 until your next turn.\n"
                        "A:AB$ Sacrifice | Cost$ SubCounter<2/LOYALTY> | Planeswalker$ True | SacValid$ Creature | Defined$ Player | RememberSacrificed$ True | SubAbility$ DBToken | SpellDescription$ Each player sacrifices a creature of their choice. If you sacrificed a creature this way, create a 4/4 green Beast creature token with trample.\n"
                        "SVar:DBToken:DB$ Token | TokenScript$ g_4_4_beast_trample | TokenOwner$ You | ConditionDefined$ Remembered | ConditionPresent$ Creature.YouCtrl | SubAbility$ DBCleanup\n"
                        "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
                        "A:AB$ Discard | Cost$ SubCounter<3/LOYALTY> | Planeswalker$ True | Defined$ Opponent | NumCards$ 2 | Mode$ TgtChoose | RememberDiscarded$ True | SubAbility$ DBStoreSVar | SpellDescription$ Each opponent discards two cards. For each opponent who didn't discard two nonland cards this way, you draw a card.\n"
                        "SVar:DBStoreSVar:DB$ StoreSVar | SVar$ X | Type$ Number | Expression$ 0 | SubAbility$ DBRepeatEach\n"
                        "SVar:DBRepeatEach:DB$ RepeatEach | RepeatPlayers$ Opponent | RepeatSubAbility$ DBIncrease | SubAbility$ DBDraw\n"
                        "SVar:DBIncrease:DB$ StoreSVar | SVar$ X | Type$ CountSVar | Expression$ X/Plus.1 | ConditionCheckSVar$ Y | ConditionSVarCompare$ LT2\n"
                        "SVar:DBDraw:DB$ Draw | NumCards$ X | SubAbility$ DBCleanup\n"
                        "SVar:Y:Remembered$Valid Card.nonLand+RememberedPlayerOwn\n");

const QString kBend = QStringLiteral("Name:Bend or Break\n"
                        "ManaCost:3 R\n"
                        "Types:Sorcery\n"
                        "A:SP$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBChoosePlayer | SpellDescription$ Each player separates all nontoken lands they control into two piles. For each player, one of their piles is chosen by one of their opponents of their choice. Destroy all lands in the chosen piles. Tap all lands in the other piles.\n"
                        "SVar:DBChoosePlayer:DB$ ChoosePlayer | Defined$ Remembered | Choices$ Player.OpponentOf Remembered | AILogic$ Curse | SubAbility$ DBTwoPiles\n"
                        "SVar:DBTwoPiles:DB$ TwoPiles | Defined$ Remembered | Separator$ Remembered | Chooser$ ChosenPlayer | ChosenPile$ DBBreak | UnchosenPile$ DBBend | ValidCards$ Land.!token+RememberedPlayerCtrl | Zone$ Battlefield | SubAbility$ DBCleanupChosen\n"
                        "SVar:DBBreak:DB$ DestroyAll | ValidCards$ Land.IsRemembered\n"
                        "SVar:DBBend:DB$ TapAll | ValidCards$ Land.IsRemembered\n"
                        "SVar:DBCleanupChosen:DB$ Cleanup | ClearChosenPlayer$ True\n");

const QString kAshes = QStringLiteral("Name:From the Ashes\n"
                        "ManaCost:3 R\n"
                        "Types:Sorcery\n"
                        "A:SP$ DestroyAll | ValidCards$ Land.nonBasic | RememberDestroyed$ True | SubAbility$ DBRepeat | SpellDescription$ Destroy all nonbasic lands. For each land destroyed this way, its controller may search their library for a basic land card and put it onto the battlefield. Then each player who searched their library this way shuffles.\n"
                        "SVar:DBRepeat:DB$ RepeatEach | UseImprinted$ True | DefinedCards$ DirectRemembered | RepeatSubAbility$ DBSearch | SubAbility$ DBShuffle\n"
                        "SVar:DBSearch:DB$ ChangeZone | Origin$ Library | Destination$ Battlefield | ChangeType$ Land.Basic | ChangeTypeDesc$ basic land | RememberChanged$ True | DefinedPlayer$ ImprintedController | Chooser$ ImprintedController | NoShuffle$ True | Optional$ True\n"
                        "SVar:DBShuffle:DB$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ ShuffleSearched | SubAbility$ DBCleanup\n"
                        "SVar:ShuffleSearched:DB$ Shuffle | Defined$ Player.IsRemembered | ConditionCheckSVar$ X | ConditionSVarCompare$ GE1\n"
                        "SVar:X:Count$Valid Card.IsRemembered+RememberedPlayerCtrl\n"
                        "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n");

const QString kPox = QStringLiteral("Name:Pox\n"
                        "ManaCost:B B B\n"
                        "Types:Sorcery\n"
                        "A:SP$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBLoseLife | AILifeThreshold$ 1 | SpellDescription$ Each player loses a third of their life, then discards a third of the cards in their hand, then sacrifices a third of the creatures they control, then sacrifices a third of the lands they control. Round up each time.\n"
                        "SVar:DBLoseLife:DB$ LoseLife | LifeAmount$ A | Defined$ Player.IsRemembered | SubAbility$ DBDiscard\n"
                        "SVar:DBDiscard:DB$ Discard | NumCards$ C | Defined$ Player.IsRemembered | Mode$ TgtChoose | SubAbility$ DBCreature\n"
                        "SVar:DBCreature:DB$ Sacrifice | SacValid$ Creature | Amount$ E | Defined$ Player.IsRemembered | SubAbility$ DBLand\n"
                        "SVar:DBLand:DB$ Sacrifice | SacValid$ Land | Amount$ G | Defined$ Player.IsRemembered\n"
                        "SVar:A:PlayerCountRemembered$LifeTotal/ThirdUp\n"
                        "SVar:C:PlayerCountRemembered$CardsInHand/ThirdUp\n"
                        "SVar:E:PlayerCountRemembered$Valid Creature.RememberedPlayerCtrl/ThirdUp\n"
                        "SVar:G:PlayerCountRemembered$Valid Land.RememberedPlayerCtrl/ThirdUp\n");

} // namespace

TEST(T8_266ForEachExpr, KamahlsSummonsTokenAmountCountsTheRememberedHandCards)
{
    const QStringList reasons = reasonsOf(kKamahl);
    EXPECT_FALSE(reasons.contains(QStringLiteral("repeat:Token.TokenAmount.expr")));
    EXPECT_FALSE(reasons.contains(QStringLiteral("repeat:Token.TokenAmount.after-iteration")));
}

TEST(T8_266ForEachExpr, MarchOfSoulsTokenAmountIsTheRememberedLastKnownCards)
{
    EXPECT_FALSE(reasonsOf(kMarch).contains(QStringLiteral("repeat:Token.TokenAmount.expr")));
}

TEST(T8_266ForEachExpr, GarruksStoreSVarGateReadsTheRememberedCards)
{
    EXPECT_FALSE(reasonsOf(kGarruk).contains(QStringLiteral("repeat:StoreSVar.ConditionCheckSVar.expr")));
}

TEST(T8_266ForEachExpr, FromTheAshesShuffleGateReadsTheRememberedCards)
{
    EXPECT_FALSE(reasonsOf(kAshes).contains(QStringLiteral("repeat:Shuffle.ConditionCheckSVar.expr")));
}

TEST(T8_266ForEachExpr, PoxSacrificeAmountIsAThirdOfThePassPlayersPermanents)
{
    EXPECT_FALSE(reasonsOf(kPox).contains(QStringLiteral("repeat:Sacrifice.Amount.expr")));
}

TEST(T8_266ForEachExpr, BendOrBreakPileBranchesAreNotAmounts)
{
    const QStringList reasons = reasonsOf(kBend);
    EXPECT_FALSE(reasons.contains(QStringLiteral("repeat:TwoPiles.ChosenPile.expr")));
    EXPECT_FALSE(reasons.contains(QStringLiteral("repeat:TwoPiles.UnchosenPile.expr")));
}
