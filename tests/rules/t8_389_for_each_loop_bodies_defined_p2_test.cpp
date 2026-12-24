// T8-389 (part 2): a RepeatEach body reads the subject the pass supplies: `Defined$ Imprinted` under
// `UseImprinted$ True` (the iteration card) and `Defined$ RememberedOwner` (the owner of the iteration card). A
// combined `Imprinted & Remembered` stays manual: when the remembered cards are tokens made earlier in the same
// resolve, they do not exist yet while the chain is planned and the server refuses the read. Scripts are made-up
// cards.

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

TEST(T8_389ForEachLoopBodiesDefinedP2, FightOfRememberedTokenNeedsThePassesTokenLink)
{
    // The shape of Ezuri's Predation: the iteration creature fights the token the previous link remembered. Since
    // t8-607 the Fight step binds that token when it runs; without a Token link that remembers one token in the same
    // pass the form stays manual.
    const FaceSupport ok =
        check(QStringLiteral("RepeatEach | RepeatCards$ Creature.OppCtrl | ChooseOrder$ True | UseImprinted$ True | "
                             "RepeatSubAbility$ DBToken"),
              QStringLiteral("SVar:DBToken:DB$ Token | TokenScript$ g_4_4_phyrexian_beast | TokenOwner$ You | "
                             "RememberTokens$ True | SubAbility$ DBFight\n"
                             "SVar:DBFight:DB$ Fight | Defined$ Imprinted & Remembered\n"));
    ASSERT_EQ(ok.abilities.size(), 1);
    EXPECT_TRUE(ok.abilities[0].supported) << reasonsOf(ok).toStdString();
    const FaceSupport manual =
        check(QStringLiteral("RepeatEach | RepeatCards$ Creature.OppCtrl | ChooseOrder$ True | UseImprinted$ True | "
                             "RepeatSubAbility$ DBToken"),
              QStringLiteral("SVar:DBToken:DB$ Token | TokenScript$ g_4_4_phyrexian_beast | TokenOwner$ You | "
                             "SubAbility$ DBFight\n"
                             "SVar:DBFight:DB$ Fight | Defined$ Imprinted & Remembered\n"));
    ASSERT_EQ(manual.abilities.size(), 1);
    EXPECT_FALSE(manual.abilities[0].supported);
    EXPECT_TRUE(manual.abilities[0].reasons.contains(QStringLiteral("repeat:Fight.Defined")))
        << reasonsOf(manual).toStdString();
}

TEST(T8_389ForEachLoopBodiesDefinedP2, LoseLifeDefinedRememberedOwnerIsTheIterationCardOwner)
{
    // The shape of Mohiam, Imperial Truthsayer: the owner of the iteration card loses life equal to its mana value.
    const QString body = QStringLiteral("SVar:DBLose:DB$ LoseLife | LifeAmount$ X | Defined$ RememberedOwner\n"
                                        "SVar:X:Remembered$CardManaCost\n");
    const FaceSupport support =
        check(QStringLiteral("RepeatEach | RepeatCards$ Card.nonLand | Zone$ Exile | RepeatSubAbility$ DBLose"), body);
    ASSERT_EQ(support.abilities.size(), 1);
    EXPECT_TRUE(support.abilities[0].supported) << reasonsOf(support).toStdString();
    // #2586: Mohiam's own pool is the cards it just exiled, which the resolver can't pick out of exile before they are
    // there: that alone keeps it manual, not the body.
    const FaceSupport remembered = check(
        QStringLiteral("RepeatEach | RepeatCards$ Card.IsRemembered | Zone$ Exile | RepeatSubAbility$ DBLose"), body);
    ASSERT_EQ(remembered.abilities.size(), 1);
    EXPECT_FALSE(remembered.abilities[0].supported);
    EXPECT_EQ(remembered.abilities[0].reasons, QStringList{QStringLiteral("param:RepeatEach.RepeatCards:memory")});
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
