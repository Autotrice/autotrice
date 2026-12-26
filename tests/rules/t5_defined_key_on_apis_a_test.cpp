// T5A-DEFINED-KEY-ON-APIS-A: whether an API reads `Defined$` / `DefinedCards$` is decided by the shared
// Defined machinery, not by the key being missing from a per-shape allow set. This file covers the APIs whose
// allow set lacked the key at all while the resolver reads the value: Nothing (a no-op), ChangeZone (a
// Defined$ that restates the link's own target), AddOrRemoveCounter and Assimilate (a card-valued Defined$),
// ChangeZoneAll (player forms the resolver names) and EndTurn. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList reasonsFor(const QString &line, const QString &extra = {})
{
    const QString text = QStringLiteral("Name:Test\nManaCost:B\nTypes:Sorcery\n") + line + QLatin1Char('\n') + extra;
    const FaceSupport support = checkSupport(CardScript::parse(text).faces[0]);
    return support.abilities.isEmpty() ? QStringList{QStringLiteral("no-ability")} : support.abilities.first().reasons;
}

QString joined(const QStringList &reasons)
{
    return reasons.isEmpty() ? QStringLiteral("(none)") : reasons.join(QStringLiteral(", "));
}
} // namespace

TEST(DefinedKeyOnApisA, NothingIgnoresItsParameters)
{
    // Nothing is Forge's explicit no-op link: the card Defined$ names is never acted on, so it doesn't block.
    // (An unknown parameter still does; nothing_api_test pins that.)
    EXPECT_TRUE(reasonsFor(QStringLiteral("A:SP$ Nothing | Defined$ Remembered")).isEmpty());
    EXPECT_TRUE(reasonsFor(QStringLiteral("A:SP$ Nothing | Defined$ Self")).isEmpty());
}

TEST(DefinedKeyOnApisA, ChangeZoneDefinedTargetedWithItsOwnTargetIsTheTarget)
{
    // `Defined$ Targeted` on a link that targets restates that target; the targeted path already moves it.
    const QStringList reasons =
        reasonsFor(QStringLiteral("A:SP$ ChangeZone | Defined$ Targeted | ValidTgts$ Creature | Origin$ Battlefield | "
                                  "Destination$ Exile"));
    EXPECT_TRUE(reasons.isEmpty()) << joined(reasons).toStdString();
}

TEST(DefinedKeyOnApisA, ChangeZoneDefinedTargetedWithoutATargetStaysManual)
{
    // No target of its own and none earlier: `Targeted` names nobody.
    const QStringList reasons =
        reasonsFor(QStringLiteral("A:SP$ ChangeZone | Defined$ Targeted | Origin$ Battlefield | Destination$ Exile"));
    EXPECT_FALSE(reasons.isEmpty()) << joined(reasons).toStdString();
}

TEST(DefinedKeyOnApisA, ChangeZoneTriggeredCardWithAPlayerTargetStaysManual)
{
    // The link targets a player (the payer), not the card Defined$ names: the targeted path can't move it.
    const QStringList reasons =
        reasonsFor(QStringLiteral("A:SP$ ChangeZone | Defined$ TriggeredNewCardLKICopy | ValidTgts$ Opponent | "
                                  "Origin$ Graveyard | Destination$ Hand"));
    EXPECT_FALSE(reasons.isEmpty()) << joined(reasons).toStdString();
}

TEST(DefinedKeyOnApisA, AddOrRemoveCounterReadsACardDefined)
{
    // The resolver reads Defined$ for the one permanent the counters go on (Self is its own permanent).
    const QStringList self = reasonsFor(
        QStringLiteral("A:AB$ AddOrRemoveCounter | Cost$ 1 | Defined$ Self | CounterType$ P1P1 | CounterNum$ 1"));
    EXPECT_TRUE(self.isEmpty()) << joined(self).toStdString();
    const QStringList enchanted =
        reasonsFor(QStringLiteral("A:AB$ AddOrRemoveCounter | Cost$ 1 | Defined$ Enchanted | CounterType$ P1P1 | "
                                  "CounterNum$ 1"));
    EXPECT_TRUE(enchanted.isEmpty()) << joined(enchanted).toStdString();
    // A selector the counter path doesn't read stays manual.
    const QStringList selector =
        reasonsFor(QStringLiteral("A:AB$ AddOrRemoveCounter | Cost$ 1 | Defined$ Valid Creature | CounterType$ P1P1 | "
                                  "CounterNum$ 1"));
    EXPECT_FALSE(selector.isEmpty()) << joined(selector).toStdString();
}

TEST(DefinedKeyOnApisA, AssimilateReadsACardDefined)
{
    // The handler rewrites the link to the graveyard-to-battlefield move, which applies its animation and counter to
    // the card itself or a triggered card.
    const QStringList self = reasonsFor(QStringLiteral("A:SP$ Assimilate | Defined$ Self"));
    EXPECT_TRUE(self.isEmpty()) << joined(self).toStdString();
    // A chosen or remembered card is moved by hand: the animation and the counter don't apply to it.
    const QStringList chosen = reasonsFor(QStringLiteral("A:SP$ Assimilate | Defined$ ChosenCard"));
    EXPECT_TRUE(chosen.contains(QStringLiteral("param:Assimilate.Defined"))) << joined(chosen).toStdString();
    const QStringList remembered = reasonsFor(QStringLiteral("A:SP$ Assimilate | Defined$ Remembered"));
    EXPECT_TRUE(remembered.contains(QStringLiteral("param:Assimilate.Defined")))
        << joined(remembered).toStdString();
    // A player is not a card to assimilate, and the targeted form still needs its own arrow.
    const QStringList player = reasonsFor(QStringLiteral("A:SP$ Assimilate | Defined$ You"));
    EXPECT_FALSE(player.isEmpty()) << joined(player).toStdString();
}

TEST(DefinedKeyOnApisA, ChangeZoneAllNamesThePlayerFormsTheResolverReads)
{
    // `Player.Opponent` is every opponent, which definedresolver::resolvePlayers names.
    const QStringList opponents =
        reasonsFor(QStringLiteral("A:SP$ ChangeZoneAll | Defined$ Player.Opponent | Origin$ Graveyard | "
                                  "Destination$ Exile | ChangeType$ Card"));
    EXPECT_TRUE(opponents.isEmpty()) << joined(opponents).toStdString();
    // A player form no resolver reads stays manual.
    const QStringList unknown =
        reasonsFor(QStringLiteral("A:SP$ ChangeZoneAll | Defined$ Player.NotedForExileDraw | Origin$ Hand | "
                                  "Destination$ Exile | ChangeType$ Card"));
    EXPECT_FALSE(unknown.isEmpty()) << joined(unknown).toStdString();
}

TEST(DefinedKeyOnApisA, EndTurnReadsTheActivePlayer)
{
    // Ending the turn always ends the active player's turn, so Defined$ ActivePlayer says nothing extra.
    const QStringList active =
        reasonsFor(QStringLiteral("A:AB$ EndTurn | Cost$ T | Defined$ ActivePlayer | Optional$ True"));
    EXPECT_TRUE(active.isEmpty()) << joined(active).toStdString();
    // Any other player would be a different turn than the one being ended.
    const QStringList other = reasonsFor(QStringLiteral("A:AB$ EndTurn | Cost$ T | Defined$ Opponent"));
    EXPECT_FALSE(other.isEmpty()) << joined(other).toStdString();
}

TEST(DefinedKeyOnApisA, DefinedNamingOnePlayerIsRead)
{
    // #2924 and #2977: these APIs act for the one player Defined$ names.
    for (const char *link : {"SVar:DBNext:DB$ Amass | Type$ Goblin | Num$ 2 | Defined$ TargetedController",
                             "SVar:DBNext:DB$ Incubate | Defined$ TargetedController | Amount$ 2"}) {
        const QStringList reasons = reasonsFor(
            QStringLiteral("A:SP$ Destroy | ValidTgts$ Creature | SubAbility$ DBNext"), QString::fromLatin1(link));
        EXPECT_TRUE(reasons.isEmpty()) << link << ' ' << joined(reasons).toStdString();
    }
    for (const char *line : {"A:SP$ PeekAndReveal | ValidTgts$ Opponent | Defined$ You | PeekAmount$ 1",
                             "A:SP$ TapAll | ValidCards$ Creature | Defined$ You"}) {
        const QStringList reasons = reasonsFor(QString::fromLatin1(line));
        EXPECT_TRUE(reasons.isEmpty()) << line << ' ' << joined(reasons).toStdString();
    }
}

TEST(DefinedKeyOnApisA, HandlerLimitedDefinedFormsStayManual)
{
    // Forms that stay refused: a word that names several players, or `Targeted` on a PumpAll with no target (read since
    // #2977 when an earlier link has one).
    const auto refused = [](const QStringList &reasons, const QString &want) { return reasons.contains(want); };
    EXPECT_TRUE(refused(reasonsFor(QStringLiteral("A:SP$ TapAll | ValidCards$ Creature | Defined$ Player")),
                        QStringLiteral("param:TapAll.Defined")));
    EXPECT_TRUE(refused(reasonsFor(QStringLiteral("A:SP$ UntapAll | ValidCards$ Creature | Defined$ Opponent")),
                        QStringLiteral("param:UntapAll.Defined")));
    EXPECT_TRUE(refused(reasonsFor(QStringLiteral("A:SP$ PumpAll | ValidCards$ Creature | Defined$ Targeted | "
                                                  "NumAtt$ 1")),
                        QStringLiteral("param:PumpAll.Defined")));
    EXPECT_TRUE(refused(reasonsFor(QStringLiteral("A:SP$ PeekAndReveal | ValidTgts$ Opponent | Defined$ Player | "
                                                  "PeekAmount$ 1")),
                        QStringLiteral("param:PeekAndReveal.Defined")));
    EXPECT_TRUE(refused(reasonsFor(QStringLiteral("A:SP$ Amass | Type$ Goblin | Num$ 2 | "
                                                  "Defined$ Player")),
                        QStringLiteral("param:Amass.Defined")));
    EXPECT_FALSE(reasonsFor(QStringLiteral("A:SP$ Branch | Defined$ TriggeredTarget | "
                                           "BranchConditionSVar$ X | BranchConditionSVarCompare$ EQ0 | "
                                           "TrueSubAbility$ DBTrue | FalseSubAbility$ DBFalse"),
                            QStringLiteral("SVar:X:Number$1\nSVar:DBTrue:DB$ GainLife | LifeAmount$ 1\n"
                                           "SVar:DBFalse:DB$ LoseLife | Defined$ You | LifeAmount$ 1"))
                     .contains(QStringLiteral("param:Branch.Defined")));
    EXPECT_TRUE(refused(reasonsFor(QStringLiteral("A:SP$ Incubate | Defined$ Player | Amount$ 2")),
                        QStringLiteral("param:Incubate.Defined")));
    EXPECT_TRUE(refused(reasonsFor(QStringLiteral("A:SP$ RollDice | Defined$ Player | Sides$ 20")),
                        QStringLiteral("param:RollDice.Defined")));
    EXPECT_FALSE(reasonsFor(QStringLiteral("A:SP$ GainControl | ValidTgts$ Creature | SubAbility$ DBChange"),
                            QStringLiteral("SVar:DBChange:DB$ ChangeText | Defined$ ParentTarget | "
                                           "ChangeTypeWord$ Choose Choose | Duration$ Permanent"))
                     .contains(QStringLiteral("param:ChangeText.Defined")));
}

TEST(DefinedKeyOnApisA, EffectReadsSelfAndItsOwnRememberedTargets)
{
    const auto refusedDefined = [](const QStringList &reasons) {
        for (const QString &reason : reasons) {
            if (reason.startsWith(QLatin1String("defined:Effect")) || reason == QLatin1String("param:Effect.Defined")) {
                return true;
            }
        }
        return false;
    };
    // The effect's source is implicit, and a remembered target is already read through RememberObjects$.
    const QStringList self = reasonsFor(QStringLiteral("A:AB$ Effect | Cost$ 1 | Defined$ Self | "
                                                       "StaticAbilities$ Unblockable"),
                                        QStringLiteral("SVar:Unblockable:Mode$ CantBlockBy | ValidAttacker$ "
                                                       "Card.EffectSource"));
    EXPECT_FALSE(refusedDefined(self)) << joined(self).toStdString();
    const QStringList targeted = reasonsFor(
        QStringLiteral("A:SP$ Pump | ValidTgts$ Creature | SubAbility$ DBEffect"),
        QStringLiteral("SVar:DBEffect:DB$ Effect | Defined$ Targeted | RememberObjects$ Targeted | "
                       "StaticAbilities$ STCant\nSVar:STCant:Mode$ Continuous | Affected$ Card.IsRemembered | "
                       "AddKeyword$ Hexproof"));
    EXPECT_FALSE(refusedDefined(targeted)) << joined(targeted).toStdString();
    // A subject the effect does not read stays manual.
    const QStringList other =
        reasonsFor(QStringLiteral("A:SP$ Effect | Defined$ TriggeredCard | StaticAbilities$ STCant"));
    EXPECT_TRUE(refusedDefined(other)) << joined(other).toStdString();
}
