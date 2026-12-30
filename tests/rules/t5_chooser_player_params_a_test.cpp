// CHOOSER-PLAYER-PARAMS-A: who makes the pick.
// - Dig `Choser$`: the caster, the targeted player, one opponent, or the player the link already names.
// - ChoosePlayer / GenericChoice `Secretly$ True`: the choice is hidden from the other players. The server's prompt
//   is already private to the chooser, so a one-player choice changes nothing; several choosers stay manual.
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList reasons(const QString &ability, const QString &extra = {})
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1 U\nTypes:Sorcery\nA:%1\n%2").arg(ability, extra);
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return s.abilities.size() == 1 ? s.abilities[0].reasons : QStringList{QStringLiteral("no ability")};
}

bool supported(const QString &ability, const QString &extra = {})
{
    return reasons(ability, extra).isEmpty();
}

const QString kDigChoser = QStringLiteral("param:Dig.Choser");
} // namespace

TEST(ChooserPlayerParamsA, DigChoserYouIsTheCaster)
{
    EXPECT_TRUE(supported(QStringLiteral("SP$ Dig | DigNum$ 2 | ChangeNum$ 1 | Choser$ You | DestinationZone$ "
                                         "Graveyard")));
}

TEST(ChooserPlayerParamsA, DigChoserOpponentIsOneOpponent)
{
    // The server asks the caster which opponent when there are several, and that opponent makes the pick.
    EXPECT_TRUE(supported(QStringLiteral("SP$ Dig | DigNum$ 3 | ChangeNum$ 1 | Choser$ Opponent | "
                                         "DestinationZone$ Exile | DestinationZone2$ Hand")));
    EXPECT_TRUE(supported(QStringLiteral("SP$ Dig | DigNum$ 3 | ChangeNum$ 1 | Choser$ Player.Opponent | "
                                         "DestinationZone$ Graveyard")));
    EXPECT_TRUE(supported(QStringLiteral("SP$ Dig | DigNum$ 3 | ChangeNum$ 1 | Choser$ Player.Other | "
                                         "DestinationZone$ Graveyard")));
    EXPECT_TRUE(reasons(QStringLiteral("SP$ Dig | DigNum$ 3 | ChangeNum$ 1 | Choser$ Opponent.withMoreLandsThanYou | "
                                       "DestinationZone$ Graveyard"))
                    .contains(kDigChoser));
}

TEST(ChooserPlayerParamsA, DigChoserTargetedNeedsAValidPlayerTarget)
{
    EXPECT_TRUE(supported(QStringLiteral("SP$ Dig | ValidTgts$ Player | DigNum$ 3 | ChangeNum$ 1 | Choser$ "
                                         "Targeted | DestinationZone$ Library | LibraryPosition$ 0 | "
                                         "DestinationZone2$ Exile")));
    EXPECT_TRUE(reasons(QStringLiteral("SP$ Dig | DigNum$ 3 | Choser$ Targeted | DestinationZone$ Graveyard"))
                    .contains(kDigChoser));
    // A card target can't be the chooser.
    EXPECT_TRUE(
        reasons(QStringLiteral("SP$ Dig | ValidTgts$ Creature | DigNum$ 3 | Choser$ Targeted")).contains(kDigChoser));
}

TEST(ChooserPlayerParamsA, DigChoserOfThePlayerAnEarlierChoosePlayerPicked)
{
    EXPECT_TRUE(supported(QStringLiteral("SP$ ChoosePlayer | Defined$ You | Choices$ Opponent | SubAbility$ DBDig"),
                          QStringLiteral("SVar:DBDig:DB$ Dig | DigNum$ 2 | ChangeNum$ 1 | Choser$ ChosenPlayer | "
                                         "DestinationZone$ Exile")));
    // Without that earlier link the chosen player is nobody.
    EXPECT_TRUE(reasons(QStringLiteral("SP$ Dig | DigNum$ 2 | Choser$ ChosenPlayer")).contains(kDigChoser));
}

TEST(ChooserPlayerParamsA, DigChoserTriggeredPlayerStaysManualWithoutItsTrigger)
{
    EXPECT_TRUE(reasons(QStringLiteral("SP$ Dig | DigNum$ 2 | Choser$ TriggeredPlayer")).contains(kDigChoser));
}

TEST(ChooserPlayerParamsA, ChoosePlayerSecretlyIsSupported)
{
    EXPECT_TRUE(supported(QStringLiteral("SP$ ChoosePlayer | Defined$ You | Choices$ Opponent | Secretly$ True")));
}

TEST(ChooserPlayerParamsA, GenericChoiceSecretlyIsSupportedForTheCaster)
{
    EXPECT_TRUE(supported(QStringLiteral("SP$ GenericChoice | Defined$ You | Choices$ A,B | Secretly$ True"),
                          QStringLiteral("SVar:A:DB$ Draw | NumCards$ 1\nSVar:B:DB$ Draw | NumCards$ 2")));
}

TEST(ChooserPlayerParamsA, GenericChoiceSecretlyStaysManualForSeveralChoosers)
{
    // Every opponent chooses secretly and the choices are revealed together: the server resolves them one at a time.
    EXPECT_TRUE(reasons(QStringLiteral("SP$ GenericChoice | Defined$ Opponent | Choices$ A,B | Secretly$ True"),
                        QStringLiteral("SVar:A:DB$ Draw | NumCards$ 1\nSVar:B:DB$ Draw | NumCards$ 2"))
                    .contains(QStringLiteral("param:GenericChoice.Secretly")));
}

TEST(ChooserPlayerParamsA, ProtectionChoserControllerIsSupported)
{
    // The protected permanent's controller picks the colour.
    EXPECT_TRUE(supported(QStringLiteral(
        "SP$ Protection | ValidTgts$ Creature | Gains$ Choice | Choices$ AnyColor | Choser$ Controller")));
    EXPECT_TRUE(reasons(QStringLiteral("SP$ Protection | ValidTgts$ Creature | Gains$ Choice | Choices$ AnyColor | "
                                       "Choser$ Opponent"))
                    .contains(QStringLiteral("param:Protection.Choser")));
}

TEST(ChooserPlayerParamsA, ChooseNumberSecretlyIsSupportedForTheCaster)
{
    // The caster alone picks, and the server's prompt is private to them; several choosers stay manual.
    EXPECT_TRUE(supported(QStringLiteral("SP$ ChooseNumber | Min$ 1 | Max$ 3 | Secretly$ True | SubAbility$ DB"),
                          QStringLiteral("SVar:DB:DB$ Draw | NumCards$ Count$ChosenNumber")));
    EXPECT_TRUE(reasons(QStringLiteral("SP$ ChooseNumber | Defined$ Player | Min$ 1 | Max$ 3 | Secretly$ True"))
                    .contains(QStringLiteral("param:ChooseNumber.Secretly")));
}
