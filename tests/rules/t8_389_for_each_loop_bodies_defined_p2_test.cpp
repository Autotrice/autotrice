// T8-389 (part 2): a RepeatEach body reads the subject the pass supplies: `Defined$ Imprinted` under
// `UseImprinted$ True` (the iteration card), a combined `Imprinted & Remembered` (the iteration card and the real
// remembered set the pass leaves alone), and `Defined$ RememberedOwner` (the owner of the iteration card). Scripts
// are made-up cards.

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

TEST(T8_389ForEachLoopBodiesDefinedP2, PlayDefinedImprintedIsTheIterationCard)
{
    // The shape of Eye of the Storm: each remembered card is cast as a copy.
    const FaceSupport support =
        check(kRepeatCardsImprint, QStringLiteral("SVar:DBA:DB$ Play | Defined$ Imprinted | WithoutManaCost$ True | "
                                                  "ValidSA$ Spell | CopyCard$ True | Optional$ True\n"));
    ASSERT_EQ(support.abilities.size(), 1);
    EXPECT_TRUE(support.abilities[0].supported) << reasonsOf(support).toStdString();
}

TEST(T8_389ForEachLoopBodiesDefinedP2, FightDefinedImprintedAndRememberedAreTheFighters)
{
    // The shape of Ezuri's Predation: the iteration creature fights the token the previous link remembered.
    const FaceSupport support =
        check(QStringLiteral("RepeatEach | RepeatCards$ Creature.OppCtrl | ChooseOrder$ True | UseImprinted$ True | "
                             "RepeatSubAbility$ DBToken"),
              QStringLiteral("SVar:DBToken:DB$ Token | TokenScript$ g_4_4_phyrexian_beast | TokenOwner$ You | "
                             "RememberTokens$ True | SubAbility$ DBFight\n"
                             "SVar:DBFight:DB$ Fight | Defined$ Imprinted & Remembered\n"));
    ASSERT_EQ(support.abilities.size(), 1);
    EXPECT_TRUE(support.abilities[0].supported) << reasonsOf(support).toStdString();
}

TEST(T8_389ForEachLoopBodiesDefinedP2, LoseLifeDefinedRememberedOwnerIsTheIterationCardOwner)
{
    // The shape of Mohiam, Imperial Truthsayer: the owner of the iteration card loses life equal to its mana value.
    const FaceSupport support =
        check(QStringLiteral("RepeatEach | RepeatCards$ Card.IsRemembered | Zone$ Exile | RepeatSubAbility$ DBLose"),
              QStringLiteral("SVar:DBLose:DB$ LoseLife | LifeAmount$ X | Defined$ RememberedOwner\n"
                             "SVar:X:Remembered$CardManaCost\n"));
    ASSERT_EQ(support.abilities.size(), 1);
    EXPECT_TRUE(support.abilities[0].supported) << reasonsOf(support).toStdString();
}

TEST(T8_389ForEachLoopBodiesDefinedP2, PumpDefinedImprintedIsTheIterationCard)
{
    // The shape of Starlight Spectacular: each iteration card is pumped, the amount read from the real set.
    const FaceSupport support =
        check(kRepeatCardsImprint, QStringLiteral("SVar:DBA:DB$ Pump | Defined$ Imprinted | NumAtt$ +X | NumDef$ +X | "
                                                  "RememberPumped$ True\nSVar:X:Remembered$Amount\n"));
    ASSERT_EQ(support.abilities.size(), 1);
    EXPECT_TRUE(support.abilities[0].supported) << reasonsOf(support).toStdString();
}

TEST(T8_389ForEachLoopBodiesDefinedP2, PutCounterAndTapDefinedImprintedAreTheIterationCard)
{
    // The shape of Trap the Trespassers: stun counters on the iteration card, then tap it.
    const FaceSupport support =
        check(kRepeatCardsImprint, QStringLiteral("SVar:DBA:DB$ PutCounter | Defined$ Imprinted | CounterType$ STUN | "
                                                  "CounterNum$ 1 | SubAbility$ DBB\n"
                                                  "SVar:DBB:DB$ Tap | Defined$ Imprinted\n"));
    ASSERT_EQ(support.abilities.size(), 1);
    EXPECT_TRUE(support.abilities[0].supported) << reasonsOf(support).toStdString();
}
