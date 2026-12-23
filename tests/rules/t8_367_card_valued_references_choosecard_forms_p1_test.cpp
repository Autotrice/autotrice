// T8-367 (part 1): card-valued references on ChooseCard. The pool a link chooses from, who chooses it and how many
// cards are read from the same forms the other card effects use: DefinedCards$ through DefinedSpec (a graveyard pool of
// the targeted cards, the cards exiled with the source), Defined$ through PlayerSpec (a parent link's targeted player),
// ControlledByPlayer$ Left/Right for the chooser's neighbour, and Amount$ expressions the server evaluates at resolve.
// Scripts are made-up cards written in Forge's syntax.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/choose_spec.h>
#include <libcockatrice/rules/defined_spec.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{

bool supported(const char *ability, const char *extra = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ") + QString::fromLatin1(ability) +
                         QLatin1Char('\n') + QString::fromLatin1(extra);
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return s.abilities.size() == 1 && s.abilities[0].supported;
}

ChooseCardSpec specOf(const char *line, const QMap<QString, QString> *svars = nullptr)
{
    return ChooseCardSpec::parse(ScriptAbility::parse(QString::fromLatin1(line)), svars);
}

QStringList reasonsOf(const char *line, const QMap<QString, QString> *svars = nullptr)
{
    return specOf(line, svars).reasons;
}

} // namespace

// Deliver Unto Evil: an opponent picks two of the cards targeted in a graveyard.
TEST(T8_367ChooseCardFormsP1, TargetedGraveyardPoolWithAnAmountAndAChosenPlayerIsRead)
{
    const ChooseCardSpec spec = specOf("DB$ ChooseCard | DefinedCards$ Targeted | ChoiceZone$ Graveyard | Amount$ 2 | "
                                       "Mandatory$ True | Defined$ ChosenPlayer");
    EXPECT_TRUE(spec.reasons.isEmpty()) << spec.reasons.join(',').toStdString();
    EXPECT_EQ(spec.definedCards, QStringLiteral("Targeted"));
    EXPECT_TRUE(spec.graveyard) << "the pool is read in the graveyard";
    EXPECT_EQ(spec.amount, 2);
    EXPECT_TRUE(spec.mandatory);
    EXPECT_EQ(spec.chooserDefined, QStringLiteral("ChosenPlayer"));
}

TEST(T8_367ChooseCardFormsP1, TheDeliverChainIsSupportedWithItsChoosePlayer)
{
    const QString text =
        QStringLiteral("Name:Test Deliver\nManaCost:1 B\nTypes:Sorcery\n"
                       "A:SP$ Pump | ValidTgts$ Card.YouCtrl | TgtZone$ Graveyard | SubAbility$ DBChoosePlayer\n"
                       "SVar:DBChoosePlayer:DB$ ChoosePlayer | Choices$ Player.Opponent | SubAbility$ DBChoose\n"
                       "SVar:DBChoose:DB$ ChooseCard | DefinedCards$ Targeted | ChoiceZone$ Graveyard | Amount$ 2 | "
                       "Mandatory$ True | Defined$ ChosenPlayer | SubAbility$ DBReturn\n"
                       "SVar:DBReturn:DB$ ChangeZone | Defined$ Targeted | Origin$ Graveyard | Destination$ Hand\n");
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    ASSERT_FALSE(s.abilities.isEmpty());
    EXPECT_TRUE(s.abilities[0].supported) << s.abilities[0].reasons.join(',').toStdString();
}

// Grenzo's Rebuttal: each player picks from the permanents of the player to their left.
TEST(T8_367ChooseCardFormsP1, EachChooserReadsTheCardsOfTheirLeftOrRightNeighbour)
{
    const ChooseCardSpec left = specOf("DB$ ChooseCard | Defined$ Player | ChooseEach$ Artifact & Creature & Land | "
                                       "ControlledByPlayer$ Left | Mandatory$ True");
    EXPECT_TRUE(left.reasons.isEmpty()) << left.reasons.join(',').toStdString();
    EXPECT_EQ(left.controlledByRelative, QStringLiteral("Left"));
    EXPECT_FALSE(left.chooserCards) << "the pool is the neighbour's, not the chooser's";
    EXPECT_TRUE(supported("ChooseCard | Defined$ Player | ChooseEach$ Artifact & Creature & Land | "
                          "ControlledByPlayer$ Left | Mandatory$ True"));
    const ChooseCardSpec right = specOf("DB$ ChooseCard | Defined$ Player | Amount$ 7 | AtRandom$ True | "
                                        "ChoiceZone$ Library | ControlledByPlayer$ Right");
    EXPECT_EQ(right.controlledByRelative, QStringLiteral("Right"));
    EXPECT_FALSE(right.reasons.contains(QStringLiteral("choosecard:controlledby")));
}

TEST(T8_367ChooseCardFormsP1, OtherControlledByPlayersStayManual)
{
    EXPECT_TRUE(reasonsOf("DB$ ChooseCard | Defined$ Player | Choices$ Creature | ControlledByPlayer$ Remembered")
                    .contains(QStringLiteral("choosecard:controlledby")));
    EXPECT_TRUE(reasonsOf("DB$ ChooseCard | Defined$ Player | Choices$ Creature | ControlledByPlayer$ TriggeredPlayer")
                    .contains(QStringLiteral("choosecard:controlledby")));
}

// Split the Party: the amount is half the creatures the targeted player controls, worked out when it resolves.
TEST(T8_367ChooseCardFormsP1, AnAmountReadingTheTargetedPlayerIsKeptForTheResolve)
{
    const QMap<QString, QString> svars{{QStringLiteral("X"), QStringLiteral("TargetedPlayer$CreaturesInPlay/HalfUp")}};
    const ChooseCardSpec spec =
        specOf("DB$ ChooseCard | Choices$ Creature.TargetedPlayerCtrl | Mandatory$ True | Amount$ X", &svars);
    EXPECT_TRUE(spec.reasons.isEmpty()) << spec.reasons.join(',').toStdString();
    EXPECT_EQ(spec.amountExpr, QStringLiteral("X"));
    // The chain has a target (the player), so the count is worked out from it when the choice resolves.
    const QString text = QStringLiteral("Name:Test Party\nManaCost:1\nTypes:Sorcery\n"
                                        "A:SP$ Pump | ValidTgts$ Player | SubAbility$ DBChoose\n"
                                        "SVar:DBChoose:DB$ ChooseCard | Choices$ Creature.TargetedPlayerCtrl | "
                                        "Mandatory$ True | Amount$ X\n"
                                        "SVar:X:TargetedPlayer$CreaturesInPlay/HalfUp\n");
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    ASSERT_FALSE(s.abilities.isEmpty());
    EXPECT_FALSE(s.abilities[0].reasons.contains(QStringLiteral("choosecard:amount")))
        << s.abilities[0].reasons.join(',').toStdString();
    EXPECT_FALSE(s.abilities[0].reasons.contains(QStringLiteral("expr:ChooseCard.Amount")))
        << s.abilities[0].reasons.join(',').toStdString();
}

TEST(T8_367ChooseCardFormsP1, AnAmountReadingTheParentTargetStaysManual)
{
    const QMap<QString, QString> svars{{QStringLiteral("X"), QStringLiteral("ParentTargeted$CardPower")}};
    EXPECT_TRUE(reasonsOf("DB$ ChooseCard | Choices$ Creature | Amount$ X", &svars)
                    .contains(QStringLiteral("choosecard:amount")));
}

// Juxtapose: the parent link targeted the player, who then chooses among their own artifacts.
TEST(T8_367ChooseCardFormsP1, AParentTargetChooserNamesTheChainsTargetedPlayer)
{
    const ChooseCardSpec spec = specOf("DB$ ChooseCard | Defined$ ParentTarget | Choices$ Artifact | "
                                       "ControlledByPlayer$ Chooser | Mandatory$ True");
    EXPECT_TRUE(spec.reasons.isEmpty()) << spec.reasons.join(',').toStdString();
    EXPECT_EQ(spec.chooserDefined, QStringLiteral("ParentTarget"));
    EXPECT_TRUE(spec.chooserCards);
}

// Cosmium Catalyst: a random card of those exiled with the source.
TEST(T8_367ChooseCardFormsP1, ExiledWithPoolReadsTheSourcesExileRecord)
{
    const ChooseCardSpec spec =
        specOf("AB$ ChooseCard | DefinedCards$ ExiledWith | ChoiceZone$ Exile | AtRandom$ True");
    EXPECT_TRUE(spec.reasons.isEmpty()) << spec.reasons.join(',').toStdString();
    EXPECT_EQ(spec.definedCards, QStringLiteral("ExiledWith"));
    EXPECT_TRUE(spec.exile);
    EXPECT_TRUE(spec.random);
    EXPECT_TRUE(DefinedSpec::parse(QStringLiteral("ExiledWith")).reasons(QStringLiteral("ChooseCard"), false).isEmpty())
        << "the shared Defined reader reads the form for ChooseCard too";
    EXPECT_TRUE(supported("ChooseCard | DefinedCards$ ExiledWith | ChoiceZone$ Exile | AtRandom$ True"));
}

TEST(T8_367ChooseCardFormsP1, OtherDefinedCardsPoolsStillStayManual)
{
    EXPECT_TRUE(reasonsOf("DB$ ChooseCard | DefinedCards$ RememberedLKI | Mandatory$ True")
                    .contains(QStringLiteral("choosecard:definedcards.RememberedLKI")));
    EXPECT_TRUE(reasonsOf("DB$ ChooseCard | DefinedCards$ TriggeredSources")
                    .contains(QStringLiteral("choosecard:definedcards.TriggeredSources")));
    // ExiledWith is read in exile, not from the battlefield or a graveyard
    EXPECT_TRUE(reasonsOf("DB$ ChooseCard | DefinedCards$ ExiledWith | ChoiceZone$ Graveyard")
                    .contains(QStringLiteral("choosecard:definedcards-shape")));
    // a graveyard pool is for the targeted cards, not for a wildcard selector
    EXPECT_TRUE(reasonsOf("DB$ ChooseCard | Choices$ Creature | ChoiceZone$ Graveyard | Mandatory$ True").isEmpty());
}
