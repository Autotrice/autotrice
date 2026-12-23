// T8-368 (part 2): the ChooseCard forms whose pool, chooser or zone the shared readers now name: the card targets
// themselves as the choice (a lone one, or up to several on the battlefield), an explicit `Defined$ You` beside a
// card target, a player target with `Defined$ TargetedAndYou`, a hand read by its own chooser, a library read at
// random or through the cards an earlier link revealed, and the sideboard as an outside-the-game pool. Scripts are
// made-up cards written in Forge's syntax.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/choose_spec.h>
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

bool supportedLink(const char *line)
{
    return checkAbilityLink(ScriptAbility::parse(QString::fromLatin1(line))).isEmpty();
}

ChooseCardSpec specOf(const char *line)
{
    return ChooseCardSpec::parse(ScriptAbility::parse(QString::fromLatin1(line)));
}

QStringList reasonsOf(const char *line)
{
    return specOf(line).reasons;
}

bool has(const char *line, const char *reason)
{
    return reasonsOf(line).contains(QString::fromLatin1(reason));
}

} // namespace

// Hunted by The Family: "choose up to four target creatures you don't control" - the targets are the choice, and a
// target count is read once the pool is the targeted cards.
TEST(T8_368ChooseCardFormsP2, SeveralBattlefieldTargetsAreTheChoice)
{
    const ChooseCardSpec spec =
        specOf("SP$ ChooseCard | ValidTgts$ Creature.YouDontCtrl | TargetMin$ 0 | TargetMax$ 4");
    EXPECT_TRUE(spec.reasons.isEmpty()) << spec.reasons.join(',').toStdString();
    EXPECT_EQ(spec.definedCards, QStringLiteral("Targeted"));
    EXPECT_TRUE(spec.ownTargets);
    EXPECT_TRUE(spec.targetZoneChoice) << "nothing is asked again: the targeting already made the choice";
    EXPECT_EQ(spec.zones, QStringList{QStringLiteral("Battlefield")});
    EXPECT_TRUE(supported("ChooseCard | ValidTgts$ Creature.YouDontCtrl | TargetMin$ 0 | TargetMax$ 4"));
}

// Hazduhr the Abbot: `Defined$ You` is the default chooser, so it doesn't make the target anything else.
TEST(T8_368ChooseCardFormsP2, AnExplicitYouBesideACardTargetKeepsItTheChoice)
{
    const ChooseCardSpec spec =
        specOf("AB$ ChooseCard | Cost$ X T | ValidTgts$ Creature.White+YouCtrl | Mandatory$ True | Defined$ You");
    EXPECT_TRUE(spec.reasons.isEmpty()) << spec.reasons.join(',').toStdString();
    EXPECT_EQ(spec.definedCards, QStringLiteral("Targeted"));
    EXPECT_TRUE(spec.ownTargets);
    EXPECT_TRUE(spec.chooserDefined.isEmpty()) << "You is the caster: no other chooser";
    EXPECT_TRUE(supportedLink(
        "AB$ ChooseCard | Cost$ X T | ValidTgts$ Creature.White+YouCtrl | Mandatory$ True | Defined$ You"));
}

// Negan, the Cold-Blooded: you and the targeted opponent each secretly choose a creature that player controls.
TEST(T8_368ChooseCardFormsP2, APlayerTargetWithTargetedAndYouAsksBothPlayers)
{
    const ChooseCardSpec spec =
        specOf("DB$ ChooseCard | ValidTgts$ Opponent | Defined$ TargetedAndYou | Amount$ 1 | Mandatory$ True | "
               "Choices$ Creature.TargetedPlayerCtrl | Secretly$ True | Reveal$ True");
    EXPECT_TRUE(spec.reasons.isEmpty()) << spec.reasons.join(',').toStdString();
    EXPECT_EQ(spec.chooserDefined, QStringLiteral("TargetedAndYou"));
    EXPECT_FALSE(spec.targetedChooser) << "the named chooser forms are resolved by the shared player resolver";
    EXPECT_TRUE(
        supportedLink("DB$ ChooseCard | ValidTgts$ Opponent | Defined$ TargetedAndYou | Amount$ 1 | Mandatory$ True | "
                      "Choices$ Creature.TargetedPlayerCtrl | Secretly$ True | Reveal$ True"));
}

// Stronghold Gambit: each player chooses a card in their own hand (a RepeatEach pass writes the chooser in).
TEST(T8_368ChooseCardFormsP2, AHandReadByItsOwnChooserIsRead)
{
    const ChooseCardSpec spec =
        specOf("DB$ ChooseCard | Defined$ RepeatEachPlayer:2 | Choices$ Card.RememberedPlayerCtrl | "
               "ChoiceZone$ Hand | RememberChosen$ True | Mandatory$ True | "
               "ChoiceController$ RepeatEachPlayer:2");
    EXPECT_TRUE(spec.reasons.isEmpty()) << spec.reasons.join(',').toStdString();
    EXPECT_TRUE(spec.hand);
    EXPECT_EQ(spec.chooserId, 2);
    EXPECT_TRUE(spec.ofRememberedPlayer);
    // the support check sees the link before a pass writes the id in
    EXPECT_FALSE(has("DB$ ChooseCard | Defined$ RepeatEachPlayer | Choices$ Card.RememberedPlayerCtrl | "
                     "ChoiceZone$ Hand | ChoiceController$ RepeatEachPlayer",
                     "choosecard:zone.Hand"));
}

TEST(T8_368ChooseCardFormsP2, AnotherPlayersHandStaysHidden)
{
    EXPECT_TRUE(has("DB$ ChooseCard | Defined$ RepeatEachPlayer:2 | Choices$ Card.YouCtrl | ChoiceZone$ Hand | "
                    "ChoiceController$ RepeatEachPlayer:1",
                    "choosecard:zone.Hand"));
    // a hand with no named controller is the chooser's own
    EXPECT_FALSE(
        has("DB$ ChooseCard | Defined$ Player | Choices$ Card.YouOwn | ChoiceZone$ Hand", "choosecard:zone.Hand"));
}

// Clone Crafter / Juggle the Performance / Gilded Ambusher / Undercity Plunder: a random pick reveals nothing, so any
// library and any controller word is readable.
TEST(T8_368ChooseCardFormsP2, ARandomPickMayReadAnyLibrary)
{
    const ChooseCardSpec opponent =
        specOf("DB$ ChooseCard | Choices$ Creature.OppCtrl | ChoiceZone$ Library | AtRandom$ True");
    EXPECT_TRUE(opponent.reasons.isEmpty()) << opponent.reasons.join(',').toStdString();
    EXPECT_TRUE(opponent.library);
    const ChooseCardSpec neighbour = specOf("DB$ ChooseCard | Defined$ Player | Amount$ 7 | AtRandom$ True | "
                                            "ChoiceZone$ Library | ControlledByPlayer$ Right");
    EXPECT_FALSE(neighbour.reasons.contains(QStringLiteral("choosecard:zone.Library")));
    const ChooseCardSpec chooser = specOf("DB$ ChooseCard | Defined$ RepeatEachPlayer:1 | Choices$ Card.nonLand | "
                                          "ControlledByPlayer$ Chooser | ChoiceZone$ Library | AtRandom$ True");
    EXPECT_FALSE(chooser.reasons.contains(QStringLiteral("choosecard:zone.Library")));
}

// Atraxa, Grand Unifier / Portent of Calamity: the pool is the cards an earlier link revealed and imprinted.
TEST(T8_368ChooseCardFormsP2, AnImprintedLibraryPoolIsTheRevealedCards)
{
    const ChooseCardSpec spec = specOf(
        "DB$ ChooseCard | Choices$ Card.ChosenType+YouOwn+IsImprinted | ChoiceZone$ Library | RememberChosen$ True");
    EXPECT_TRUE(spec.reasons.isEmpty()) << spec.reasons.join(',').toStdString();
    EXPECT_TRUE(spec.library);
    EXPECT_FALSE(spec.fromRemembered);
}

TEST(T8_368ChooseCardFormsP2, APlainHiddenLibraryPoolStaysManual)
{
    EXPECT_TRUE(
        has("DB$ ChooseCard | Choices$ Creature | ChoiceZone$ Library | Mandatory$ True", "choosecard:zone.Library"));
    // an alternative outside the revealed set pools hidden cards too
    EXPECT_TRUE(
        has("DB$ ChooseCard | Choices$ Card.IsImprinted,Land | ChoiceZone$ Library", "choosecard:zone.Library"));
}

// Grizzled Huntmaster / Wizened Arbiter: a card you own from outside the game.
TEST(T8_368ChooseCardFormsP2, TheSideboardIsAnOutsideTheGamePool)
{
    const ChooseCardSpec spec = specOf("DB$ ChooseCard | Mandatory$ True | Defined$ You | Amount$ 1 | "
                                       "Choices$ Card.Creature+YouOwn | ChoiceZone$ Sideboard");
    EXPECT_TRUE(spec.reasons.isEmpty()) << spec.reasons.join(',').toStdString();
    EXPECT_TRUE(spec.zones.contains(QStringLiteral("Sideboard")));
    EXPECT_TRUE(supported("ChooseCard | Mandatory$ True | Defined$ You | Amount$ 1 | Choices$ Card.Creature+YouOwn | "
                          "ChoiceZone$ Sideboard"));
}

// Maelstrom Archangel Avatar (Vanguard, out of scope): `ChoiceZone$ None` names the copies a MakeCard made.
TEST(T8_368ChooseCardFormsP2, AChoiceZoneOfNoneIsNotAPoolYet)
{
    EXPECT_TRUE(has("DB$ ChooseCard | Mandatory$ True | Choices$ Card.IsRemembered | ChoiceZone$ None",
                    "choosecard:zone.None"));
}

TEST(T8_368ChooseCardFormsP2, AFaceWithoutTheNewKeysIsUnchanged)
{
    // the plain battlefield pick still reads
    EXPECT_TRUE(specOf("DB$ ChooseCard | Choices$ Creature | Mandatory$ True").reasons.isEmpty());
    // and a card target with a second, different chooser still stays manual
    EXPECT_TRUE(
        has("DB$ ChooseCard | ValidTgts$ Creature | Defined$ Player | Choices$ Creature", "choosecard:validtgts"));
}

TEST(T8_368ChooseCardFormsP2, ARandomLibraryPickIsSupported)
{
    const QString text = QStringLiteral("Name:Test Clone\nManaCost:1 U\nTypes:Sorcery\n"
                                        "A:SP$ ChooseCard | Choices$ Creature.OppCtrl | ChoiceZone$ Library | "
                                        "AtRandom$ True\n");
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    ASSERT_EQ(s.abilities.size(), 1);
    EXPECT_TRUE(s.abilities[0].supported) << s.abilities[0].reasons.join(',').toStdString();
}
