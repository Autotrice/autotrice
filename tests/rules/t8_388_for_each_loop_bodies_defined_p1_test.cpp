// T8-388 (part 1): a RepeatEach body over cards reads `Defined$ Imprinted` as the iteration card when the loop
// imprints its subject (`UseImprinted$ True`), and a body over players reads `IsRemembered` player forms as the
// iteration player. Scripts are made-up cards.
//
// The loop over cards frames each pass with the iteration card imprinted (and leaves the real remembered set
// alone), so a `Defined$` word the effect readers already know (Imprinted) names exactly that card. Without
// UseImprinted nothing is imprinted and the same word would name the source's own cards: it stays manual.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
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

const QString kRepeatCardsImprint =
    QStringLiteral("RepeatEach | RepeatCards$ Creature.YouCtrl | UseImprinted$ True | RepeatSubAbility$ DBA");

} // namespace

TEST(T8_388ForEachLoopBodiesDefined, CopyPermanentDefinedImprintedIsTheIterationCard)
{
    // The shape of a "create a token that's a copy of that card" loop body.
    const FaceSupport support =
        check(kRepeatCardsImprint,
              QStringLiteral("SVar:DBA:DB$ CopyPermanent | Defined$ Imprinted | SetPower$ 1 | SetToughness$ 1 | "
                             "AddTypes$ Spirit | AddKeywords$ Flying\n"));
    ASSERT_EQ(support.abilities.size(), 1);
    EXPECT_TRUE(support.abilities[0].supported) << reasonsOf(support).toStdString();
}

TEST(T8_388ForEachLoopBodiesDefined, AnimateDefinedImprintedIsTheIterationCard)
{
    const FaceSupport support = check(kRepeatCardsImprint, QStringLiteral("SVar:DBA:DB$ Animate | Defined$ Imprinted | "
                                                                          "Duration$ Permanent\n"));
    ASSERT_EQ(support.abilities.size(), 1);
    EXPECT_TRUE(support.abilities[0].supported) << reasonsOf(support).toStdString();
}

TEST(T8_388ForEachLoopBodiesDefined, ChangeZoneDefinedImprintedMovesTheIterationCard)
{
    // The shape of a "for each card, put it into your graveyard unless you pay" loop body.
    const FaceSupport support =
        check(kRepeatCardsImprint,
              QStringLiteral("SVar:DBA:DB$ ChangeZone | Defined$ Imprinted | Origin$ Library | Destination$ "
                             "Graveyard | UnlessCost$ PayLife<2> | UnlessPayer$ You | ForgetChanged$ True\n"));
    ASSERT_EQ(support.abilities.size(), 1);
    EXPECT_TRUE(support.abilities[0].supported) << reasonsOf(support).toStdString();
}

TEST(T8_388ForEachLoopBodiesDefined, AttachDefinedImprintedWithRealRememberedChoices)
{
    // The shape of "for each token, you may attach an Equipment you control to it": the choices read the real
    // remembered set (the tokens), which the imprinted pass does not overwrite.
    const FaceSupport support =
        check(QStringLiteral("RepeatEach | DefinedCards$ DirectRemembered | UseImprinted$ True | RepeatSubAbility$ "
                             "DBA"),
              QStringLiteral("SVar:DBA:DB$ Attach | Choices$ Equipment.YouCtrl+!IsRemembered | Defined$ Imprinted "
                             "| RememberAttached$ True | Optional$ True\n"));
    ASSERT_EQ(support.abilities.size(), 1);
    EXPECT_TRUE(support.abilities[0].supported) << reasonsOf(support).toStdString();
}

TEST(T8_388ForEachLoopBodiesDefined, PlayerPassIsRememberedOpponentForm)
{
    // The shape of "for each player, deal damage to that player if they are an opponent": the pass frames its
    // player as the remembered one, and the opponent base filters it.
    const FaceSupport support =
        check(QStringLiteral("RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBA"),
              QStringLiteral("SVar:DBA:DB$ DealDamage | Defined$ Player.Opponent+IsRemembered | NumDmg$ 2\n"));
    ASSERT_EQ(support.abilities.size(), 1);
    EXPECT_TRUE(support.abilities[0].supported) << reasonsOf(support).toStdString();
}

TEST(T8_388ForEachLoopBodiesDefined, CombinedDefinedWordsStayManual)
{
    // A combined `Imprinted & Remembered` names two real cards (part 2 reads each part); CopyPermanent plans one
    // subject, so its own reader still refuses it.
    const FaceSupport support =
        check(kRepeatCardsImprint, QStringLiteral("SVar:DBA:DB$ CopyPermanent | Defined$ Imprinted & Remembered\n"));
    ASSERT_EQ(support.abilities.size(), 1);
    EXPECT_FALSE(support.abilities[0].supported);
    EXPECT_TRUE(reasonsOf(support).contains(QStringLiteral("defined:CopyPermanent")))
        << reasonsOf(support).toStdString();
}
