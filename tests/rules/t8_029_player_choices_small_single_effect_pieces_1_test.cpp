// t8-029: Player choices, small single-effect pieces 1 of 2 (Choose- forms, Random picks, Choose-source
// forms). One test per coverage reason this slice is measured on: the form the server reads, or the exact
// reason that keeps it manual. Scripts are made-up cards unless the shape is a real card's.

#include <QMap>
#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/choose_spec.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList linkReasons(const char *link)
{
    return checkAbilityLink(ScriptAbility::parse(QString::fromLatin1(link)));
}

QStringList chooseReasons(const char *link, const QMap<QString, QString> *svars = nullptr)
{
    return ChooseSpec::parse(ScriptAbility::parse(QString::fromLatin1(link)), nullptr, svars).reasons;
}

QStringList numberReasons(const char *link)
{
    return ChooseNumberSpec::parse(ScriptAbility::parse(QString::fromLatin1(link)), nullptr).reasons;
}
} // namespace

// param:ChangeZoneAll.Random with Random$ True (Mine, Mine, Mine!): a move into a shuffled library is
// already in random order, so Random$ asks for nothing the server does not do.
TEST(T8_029PlayerChoices, ChangeZoneAllRandomIsReadWhenTheMoveShuffles)
{
    const QStringList shuffled =
        linkReasons("DB$ ChangeZoneAll | ChangeType$ Card | Origin$ Hand,Graveyard | Destination$ Library | "
                    "Shuffle$ True | UseAllOriginZones$ True | Random$ True");
    EXPECT_TRUE(shuffled.isEmpty()) << shuffled.join(",").toStdString();
    // Anywhere else Random$ could ask for a random subset or a random order the server does not draw.
    EXPECT_TRUE(linkReasons("DB$ ChangeZoneAll | ChangeType$ Card | Origin$ Graveyard | Destination$ Library | "
                            "Random$ True")
                    .contains("param:ChangeZoneAll.Random"));
    EXPECT_TRUE(linkReasons("DB$ ChangeZoneAll | ChangeType$ Card | Origin$ Battlefield | "
                            "Destination$ Graveyard | Random$ True")
                    .contains("param:ChangeZoneAll.Random"));
    EXPECT_TRUE(linkReasons("DB$ ChangeZoneAll | ChangeType$ Card | Origin$ Hand,Graveyard | "
                            "Destination$ Library | Shuffle$ True | Random$ Maybe")
                    .contains("param:ChangeZoneAll.Random"));
}

// param:DealDamage.Random with Random$ True (Faerie Dragon, Whimsy): one random creature and one random
// player are drawn from CardChoices$ / PlayerChoices$, a pick the damage handler does not make.
TEST(T8_029PlayerChoices, DealDamageRandomStaysManual)
{
    EXPECT_TRUE(linkReasons("DB$ DealDamage | NumDmg$ 3 | Random$ True | CardChoices$ Creature | "
                            "PlayerChoices$ Player")
                    .contains("param:DealDamage.Random"));
}

// choose:defined: another player making the type/colour/name choice (Conundrum Sphinx, Gollum, Scheming
// Guide, Hall of Gemstone, Sphinx Ambassador). The handler prompts the source's controller and stores the
// answer on the source. A RepeatEach pass player is read instead (t8-201): the prompt goes to them.
TEST(T8_029PlayerChoices, ChooseTypeByAnotherPlayerStaysManual)
{
    for (const char *defined : {"Opponent", "Targeted", "TriggeredPlayer"}) {
        const QString link =
            QStringLiteral("DB$ ChooseType | Type$ Creature | Defined$ %1").arg(QLatin1String(defined));
        EXPECT_TRUE(linkReasons(link.toLatin1().constData()).contains("choose:defined")) << defined;
    }
    EXPECT_TRUE(linkReasons("DB$ ChooseType | Type$ Creature | Defined$ Player.IsRemembered").isEmpty());
}

// choosenumber:defined (Alliance of Arms, Collective Voyage, Errant Minion, Expert-Level Safe, Goblin
// Game, ...): the number is chosen by the player Defined$ names, but the handler only prompts the caster.
// A RepeatEach pass player is read instead (t8-201): the prompt goes to them.
TEST(T8_029PlayerChoices, ChooseNumberByAnotherPlayerStaysManual)
{
    EXPECT_TRUE(numberReasons("DB$ ChooseNumber | Defined$ Player.IsRemembered | Min$ 0 | Max$ 5").isEmpty());
    EXPECT_TRUE(
        numberReasons("DB$ ChooseNumber | Defined$ Opponent | Min$ 1 | Max$ 3").contains("choosenumber:defined"));
    EXPECT_TRUE(
        numberReasons("DB$ ChooseNumber | Defined$ TargetedAndYou | Min$ 1 | Max$ 3").contains("choosenumber:defined"));
    EXPECT_TRUE(numberReasons("DB$ ChooseNumber | Defined$ You | Min$ 1 | Max$ 3").isEmpty());
    // t8-594: the enchanted permanent's controller is one player, found when the choice is made.
    EXPECT_TRUE(numberReasons("DB$ ChooseNumber | Defined$ EnchantedController | ChooseAnyNumber$ True").isEmpty());
}

// choose:name-excludechosen (Garth One-Eye, The Disciple of Nissa): the offered list must drop the names
// already chosen by this source, which the server does not keep.
TEST(T8_029PlayerChoices, NameCardExcludingEarlierNamesStaysManual)
{
    EXPECT_TRUE(chooseReasons("DB$ NameCard | Defined$ You | ChooseFromList$ Disenchant,Braingeyser | "
                              "ExcludeChosen$ True")
                    .contains("choose:name-excludechosen"));
}

// choose:name-validcards (Killer Cosplay, Svega, the Unconventional): a filter token beyond a plain type
// word, such as a mana-cost test against the equipped card.
TEST(T8_029PlayerChoices, NameCardFiltersBeyondPlainTypesStayManual)
{
    EXPECT_TRUE(chooseReasons("DB$ NameCard | Defined$ You | ValidCards$ Creature.ManaCost=Equipped")
                    .contains("choose:name-validcards"));
    EXPECT_TRUE(
        chooseReasons("DB$ NameCard | Defined$ You | ValidCards$ Card.cmcEQ3").contains("choose:name-validcards"));
}

// choosesource:choices (Protective Sphere): the source shares a colour with the mana spent on the
// activation, which the server records for spells but not for activated abilities.
TEST(T8_029PlayerChoices, ChooseSourceByActivationColorStaysManual)
{
    const ChooseSourceSpec spec = ChooseSourceSpec::parse(
        ScriptAbility::parse(QStringLiteral("DB$ ChooseSource | Choices$ Card.SharesColorWith ActivationColor")));
    EXPECT_TRUE(spec.reasons.contains("choosesource:choices"));
}

// choose:color-shape (Opulent Clomper): a random colour excluding the source's own colours is read; the server
// drops the source's colours from the options at resolve. Other colour sources stay manual.
TEST(T8_029PlayerChoices, ChooseColorExcludingTheSourcesColorsIsRead)
{
    const QMap<QString, QString> svars = {{"DBAnimate", "DB$ Animate | Colors$ ChosenColor"}};
    EXPECT_TRUE(chooseReasons("DB$ ChooseColor | Random$ True | ExcludeColorsFrom$ Valid Card.Self | "
                              "SubAbility$ DBAnimate",
                              &svars)
                    .isEmpty());
    EXPECT_TRUE(chooseReasons("DB$ ChooseColor | Random$ True | ExcludeColorsFrom$ Valid Permanent.YouCtrl | "
                              "SubAbility$ DBAnimate",
                              &svars)
                    .contains("choose:color-shape"));
}

// choose:type-shape (A Killer Among Us, Vision Charm): Secretly$, ChooseType2$ and the defined-zone type
// reads are extras the type handler does not store.
TEST(T8_029PlayerChoices, ChooseTypeExtrasStayManual)
{
    EXPECT_TRUE(chooseReasons("DB$ ChooseType | Type$ Creature | ValidTypes$ Human,Goblin | Secretly$ True")
                    .contains("choose:type-shape"));
    EXPECT_TRUE(chooseReasons("DB$ ChooseType | Type$ Basic Land | ChooseType2$ True").contains("choose:type-shape"));
    EXPECT_TRUE(
        chooseReasons("DB$ ChooseType | Type$ Creature | TypesFromDefined$ ExiledWith").contains("choose:type-shape"));
    EXPECT_TRUE(chooseReasons("DB$ ChooseType | Type$ Creature | MostPrevalentInDefinedZone$ RememberedPlayer_Library")
                    .contains("choose:type-shape"));
    EXPECT_TRUE(chooseReasons("DB$ ChooseType | Type$ Creature | ChooseNoted$ True").contains("choose:type-shape"));
}

// choose:type-CreatureInTargetedDeck (Aswan Jaguar): a creature type read from a targeted deck.
TEST(T8_029PlayerChoices, ChooseTypeFromATargetedDeckStaysManual)
{
    EXPECT_TRUE(chooseReasons("DB$ ChooseType | Type$ CreatureInTargetedDeck | ValidTgts$ Opponent")
                    .contains("choose:type-CreatureInTargetedDeck"));
}

// choose:spell-reader: a later link of the spell reads the chosen type/colour/name through a parameter the
// reader set does not hand it to (Look at Me I'm the DCI). The mass effects read it now, and an Effect keeps it.
TEST(T8_029PlayerChoices, ALaterSpellLinkThatCannotReadTheChoiceStaysManual)
{
    const QMap<QString, QString> gainControl = {
        {"DBGain", "DB$ GainControl | AllValid$ Creature.ChosenType | NewController$ You"}};
    EXPECT_TRUE(
        chosenTypeSpellReaderReasons(
            ScriptAbility::parse(QStringLiteral("SP$ ChooseType | Type$ Creature | SubAbility$ DBGain")), &gainControl)
            .isEmpty());
    const QMap<QString, QString> damageAll = {
        {"DBDmg", "DB$ DamageAll | NumDmg$ 2 | ValidCards$ Creature.ChosenColor"}};
    EXPECT_TRUE(chosenTypeSpellReaderReasons(
                    ScriptAbility::parse(QStringLiteral("SP$ ChooseColor | SubAbility$ DBDmg")), &damageAll)
                    .isEmpty());
    // The choice outlives the spell: an Effect keeps it for the lines it hosts (504).
    const QMap<QString, QString> effect = {
        {"DBEffect", "DB$ Effect | ReplacementEffects$ RPrevent"},
        {"RPrevent", "Event$ DamageDone | Prevent$ True | ActiveZones$ Command | ValidSource$ Card.ChosenColor"}};
    EXPECT_TRUE(chosenTypeSpellReaderReasons(
                    ScriptAbility::parse(QStringLiteral("SP$ ChooseColor | SubAbility$ DBEffect")), &effect)
                    .isEmpty());
}

// Standardize: AnimateAll takes `Types$ ChosenType` into its buff, so it is a reader like Animate.
TEST(T8_029PlayerChoices, AnimateAllReadsTheSpellsChosenType)
{
    const QMap<QString, QString> svars = {
        {"DBAnimateAll", "DB$ AnimateAll | ValidCards$ Creature | Types$ ChosenType | RemoveCreatureTypes$ True"}};
    EXPECT_TRUE(chosenTypeSpellReaderReasons(
                    ScriptAbility::parse(QStringLiteral(
                        "SP$ ChooseType | Type$ Creature | InvalidTypes$ Wall | SubAbility$ DBAnimateAll")),
                    &svars)
                    .isEmpty());
}

// A ChooseColor whose stored colours only an AnimateAll reads is read too (the same handler).
TEST(T8_029PlayerChoices, AnimateAllReadsTheSpellsChosenColors)
{
    const QMap<QString, QString> svars = {{"DBAnimate", "DB$ AnimateAll | ValidCards$ Creature | Colors$ ChosenColor"}};
    EXPECT_TRUE(ChooseSpec::parse(
                    ScriptAbility::parse(QStringLiteral("DB$ ChooseColor | OrColors$ True | SubAbility$ DBAnimate")),
                    nullptr, &svars)
                    .reasons.isEmpty());
}
