/** @file t8_351_for_each_loop_bodies_smaller_keys_part_p1_test.cpp
 *  @brief T8-351 (part 1): RepeatEach bodies read the smaller keys. A selector over the pass's own card
 *         (`!IsRemembered`, `Imprinted`) is read in an imprinted pass, a `ChangeType` over the iteration player's
 *         cards (`RememberedPlayerCtrl`) is read in a player pass, a `BranchConditionSVar` naming the chain's
 *         remembered count is not mistaken for a value of the iteration, and `AlternativeDecider$ RememberedOwner`
 *         becomes the owner of the moved card. Scripts are made-up cards shaped like the real ones.
 *  @ingroup Tests
 */

#include <QMap>
#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/repeat_each.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{

FaceSupport check(const QString &ability, const QString &svars = QString())
{
    const QString text =
        QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ") + ability + QLatin1Char('\n') + svars;
    return checkSupport(CardScript::parse(text).faces[0]);
}

QString reasonsOf(const FaceSupport &support)
{
    if (support.abilities.isEmpty()) {
        return QStringLiteral("<no ability>");
    }
    return support.abilities[0].reasons.join(QLatin1Char(','));
}

RepeatEachPlan planFor(const QString &repeat, const QMap<QString, QString> &svars)
{
    return RepeatEachPlan::parse(ScriptAbility::parse(QStringLiteral("DB$ ") + repeat), svars);
}

const QString kRepeatImprinted = QStringLiteral("RepeatEach | RepeatCards$ Creature.IsRemembered | Zone$ Exile | "
                                                "UseImprinted$ True | RepeatSubAbility$ DBA");
const QString kRepeatPlayers = QStringLiteral("RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBA");

} // namespace

TEST(T8_351ForEachLoopBodiesSmallerKeys, ChangeTypeReadsTheRealRememberedSetInAnImprintedPass)
{
    // Liberated Livestock: the pass frames its card as the imprinted one and leaves the remembered set alone, so
    // `!IsRemembered` (the tokens an earlier link remembered) is a selector the pass can judge. The ChangeZone
    // reader still refuses the rest of that card's shape, but the loop no longer does.
    const FaceSupport support =
        check(QStringLiteral("RepeatEach | DefinedCards$ DirectRemembered | UseImprinted$ True | RepeatSubAbility$ "
                             "DBA"),
              QStringLiteral("SVar:DBA:DB$ ChangeZone | Origin$ Hand,Graveyard | Destination$ Battlefield | "
                             "ChangeType$ Aura.YouCtrl+!IsRemembered | DefinedPlayer$ You | AttachedTo$ Imprinted | "
                             "Optional$ True\n"));
    ASSERT_EQ(support.abilities.size(), 1);
    EXPECT_FALSE(support.abilities[0].reasons.contains(QStringLiteral("repeat:ChangeZone.ChangeType")))
        << reasonsOf(support).toStdString();
}

TEST(T8_351ForEachLoopBodiesSmallerKeys, ChangeTypeReadsTheImprintedCardInAnImprintedPass)
{
    // Reap Intellect: the iteration card is the imprinted one, so a selector naming `Imprinted` reads it.
    const QString body =
        QStringLiteral("SVar:DBA:DB$ ChangeZone | Origin$ Graveyard | Destination$ Exile | DefinedPlayer$ You | "
                       "Chooser$ You | ChangeType$ Card.sharesNameWith Imprinted | ChangeNum$ 1 | Hidden$ True\n");
    const FaceSupport support = check(QStringLiteral("RepeatEach | RepeatCards$ Creature | Zone$ Exile | "
                                                     "UseImprinted$ True | RepeatSubAbility$ DBA"),
                                      body);
    ASSERT_EQ(support.abilities.size(), 1);
    EXPECT_TRUE(support.abilities[0].supported) << reasonsOf(support).toStdString();
    // The same body over the remembered cards in exile, as on the card, stays manual for the loop alone: the resolver
    // can't pick those cards out before they get there (#2586).
    const FaceSupport onMemory = check(kRepeatImprinted, body);
    ASSERT_EQ(onMemory.abilities.size(), 1);
    EXPECT_FALSE(onMemory.abilities[0].supported);
    EXPECT_EQ(onMemory.abilities[0].reasons, QStringList{QStringLiteral("param:RepeatEach.RepeatCards:memory")});
}

TEST(T8_351ForEachLoopBodiesSmallerKeys, ChangeTypeReadsTheIterationPlayersCardsInAPlayerPass)
{
    // Life Cloud / Tempt with Immortality: the pass frames its player as the remembered one, so
    // `RememberedPlayerCtrl` names that player's cards.
    const FaceSupport support =
        check(kRepeatPlayers,
              QStringLiteral("SVar:DBA:DB$ ChangeZone | Origin$ Graveyard | Destination$ Battlefield | "
                             "ChangeType$ Creature.RememberedPlayerCtrl | DefinedPlayer$ Player.IsRemembered | "
                             "Chooser$ Player.IsRemembered | ChangeNum$ 1 | Hidden$ True | Mandatory$ True\n"));
    ASSERT_EQ(support.abilities.size(), 1);
    EXPECT_TRUE(support.abilities[0].supported) << reasonsOf(support).toStdString();
}

TEST(T8_351ForEachLoopBodiesSmallerKeys, AlternativeDeciderRememberedOwnerIsTheMovedCardsOwner)
{
    // Tolarian Contempt: the body moves the iteration card, so its owner decides the library position. The zone
    // handler reads the owner of the moved card as `TargetedOwner`.
    const QString repeat = QStringLiteral("RepeatEach | DefinedCards$ Targeted | RepeatSubAbility$ DBA");
    const QMap<QString, QString> svars{
        {QStringLiteral("DBA"),
         QStringLiteral("DB$ ChangeZone | Defined$ Remembered | Origin$ Battlefield | Destination$ Library | "
                        "DestinationAlternative$ Library | LibraryPositionAlternative$ -1 | AlternativeDecider$ "
                        "RememberedOwner")}};
    const RepeatEachPlan plan = planFor(repeat, svars);
    ASSERT_TRUE(plan.isSupported()) << plan.reasons.join(QLatin1Char(',')).toStdString();
    const QList<ScriptAbility> chain = plan.instantiateCard(-1);
    ASSERT_FALSE(chain.isEmpty());
    EXPECT_EQ(chain.first().param(QStringLiteral("AlternativeDecider")), QStringLiteral("TargetedOwner"));
}

TEST(T8_351ForEachLoopBodiesSmallerKeys, BranchConditionSVarNamingTheRememberedCountIsNotTheIterations)
{
    // Psychic Battle: the condition is an SVar the Branch evaluates when it runs (`Remembered$Valid Card`), so its
    // name saying Remembered does not make it a value the pass has to frame.
    const FaceSupport support =
        check(kRepeatPlayers,
              QStringLiteral("SVar:DBA:DB$ Branch | BranchConditionSVar$ NumRememberedCard | TrueSubAbility$ DBB | "
                             "FalseSubAbility$ DBC\n"
                             "SVar:NumRememberedCard:Remembered$Valid Card\n"
                             "SVar:DBB:DB$ GainLife | LifeAmount$ 1\n"
                             "SVar:DBC:DB$ GainLife | LifeAmount$ 2\n"));
    ASSERT_EQ(support.abilities.size(), 1);
    EXPECT_TRUE(support.abilities[0].supported) << reasonsOf(support).toStdString();
}

TEST(T8_351ForEachLoopBodiesSmallerKeys, AttachChoicesReadTheRealRememberedSet)
{
    // Goldwardens' Gambit: the choices are the real remembered set (the tokens), which the imprinted pass keeps.
    const FaceSupport support =
        check(QStringLiteral("RepeatEach | DefinedCards$ DirectRemembered | UseImprinted$ True | RepeatSubAbility$ "
                             "DBA"),
              QStringLiteral("SVar:DBA:DB$ Attach | Choices$ Equipment.YouCtrl+!IsRemembered | Defined$ Imprinted | "
                             "RememberAttached$ True | Optional$ True\n"));
    ASSERT_EQ(support.abilities.size(), 1);
    EXPECT_TRUE(support.abilities[0].supported) << reasonsOf(support).toStdString();
}

TEST(T8_351ForEachLoopBodiesSmallerKeys, FlickerformAttachedToARememberedHostStaysManual)
{
    // Flickerform attaches each returned Aura to the creature the chain remembered. The pass can judge
    // `IsRemembered`, but the ChangeZone reader has no selector host yet, so the form stays manual.
    const FaceSupport support = check(
        kRepeatImprinted, QStringLiteral("SVar:DBA:DB$ ChangeZone | Defined$ Imprinted | Origin$ Exile | Destination$ "
                                         "Battlefield | AttachedTo$ Valid Creature.IsRemembered\n"));
    ASSERT_EQ(support.abilities.size(), 1);
    EXPECT_FALSE(support.abilities[0].supported);
    EXPECT_TRUE(support.abilities[0].reasons.contains(QStringLiteral("repeat:ChangeZone.AttachedTo")))
        << reasonsOf(support).toStdString();
}

TEST(T8_351ForEachLoopBodiesSmallerKeys, MixedRememberedAndPlayerWordsStillRefuse)
{
    // Only a selector whose Remembered words are all the pass's own set is read: a mix with a player form is not.
    const FaceSupport support =
        check(QStringLiteral("RepeatEach | RepeatCards$ Creature | RepeatSubAbility$ DBA"),
              QStringLiteral("SVar:DBA:DB$ ChangeZone | Origin$ Hand | Destination$ Battlefield | "
                             "ChangeType$ Creature.IsRemembered+RememberedPlayerCtrl\n"));
    ASSERT_EQ(support.abilities.size(), 1);
    EXPECT_FALSE(support.abilities[0].supported);
    EXPECT_TRUE(support.abilities[0].reasons.contains(QStringLiteral("repeat:ChangeZone.ChangeType")))
        << reasonsOf(support).toStdString();
}
