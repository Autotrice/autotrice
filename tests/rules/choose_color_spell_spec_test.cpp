// ChooseColor on instants and sorceries: the support check reads which later links may read the chosen colour.
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/choose_spec.h>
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

QStringList readerReasons(const char *choose, const char *svars)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ") + QString::fromLatin1(choose) +
                         QLatin1Char('\n') + QString::fromLatin1(svars);
    const CardFace face = CardScript::parse(text).faces[0];
    return chosenTypeSpellReaderReasons(ScriptAbility::parse(QStringLiteral("SP$ ") + QString::fromLatin1(choose)),
                                        &face.svars);
}
} // namespace

TEST(ChooseColorSpellSpecTest, MassMovePumpAndProtectionMayReadTheChosenColour)
{
    for (const char *reader :
         {"ChangeZoneAll | ChangeType$ Creature.ChosenColor | Origin$ Battlefield | Destination$ Hand",
          "PumpAll | ValidCards$ Creature.ChosenColor | NumAtt$ +1 | NumDef$ +1",
          "ProtectionAll | ValidCards$ Creature.YouCtrl | Gains$ ChosenColor",
          "DestroyAll | ValidCards$ Creature.ChosenColor"}) {
        const QByteArray svar = QByteArray("SVar:DBNext:DB$ ") + reader;
        EXPECT_TRUE(readerReasons("ChooseColor | Defined$ You | SubAbility$ DBNext", svar.constData()).isEmpty())
            << reader;
    }
}

TEST(ChooseColorSpellSpecTest, AnAmountThatCountsTheChosenColourIsRead)
{
    EXPECT_TRUE(
        readerReasons("ChooseColor | Defined$ You | SubAbility$ DBNext",
                      "SVar:DBNext:DB$ GainLife | LifeAmount$ X\nSVar:X:Count$Valid Creature.ChosenColor/Times.2")
            .isEmpty());
    EXPECT_TRUE(readerReasons("ChooseColor | Defined$ You | SubAbility$ DBNext",
                              "SVar:DBNext:DB$ Draw | NumCards$ X\nSVar:X:Count$Valid Creature.ChosenColor")
                    .isEmpty());
}

TEST(ChooseColorSpellSpecTest, ALinkTheServerCannotHandTheColourToIsFlagged)
{
    EXPECT_FALSE(readerReasons("ChooseColor | Defined$ You | SubAbility$ DBNext",
                               "SVar:DBNext:DB$ Counter | TargetType$ Spell | Valid$ Card.ChosenColor")
                     .isEmpty());
    EXPECT_FALSE(readerReasons("ChooseColor | Defined$ You | SubAbility$ DBNext",
                               "SVar:DBNext:DB$ Draw | NumCards$ X\nSVar:X:Count$Devotion.Chosen")
                     .isEmpty());
}

TEST(ChooseColorSpellSpecTest, TheSupportCheckFollowsTheReaders)
{
    EXPECT_TRUE(supported("ChooseColor | Defined$ You | SubAbility$ DBNext",
                          "SVar:DBNext:DB$ ChangeZoneAll | ChangeType$ Creature.ChosenColor | Origin$ Battlefield | "
                          "Destination$ Hand"));
    EXPECT_TRUE(supported("ChooseColor | Defined$ You | SubAbility$ DBNext",
                          "SVar:DBNext:DB$ DestroyAll | ValidCards$ Creature.ChosenColor"));
    EXPECT_FALSE(supported("ChooseColor | Defined$ You | SubAbility$ DBNext",
                           "SVar:DBNext:DB$ Play | Valid$ Card.ChosenColor | Amount$ 1"));
}

TEST(ChooseColorSpellSpecTest, OutOfScopeShapesStayRefused)
{
    EXPECT_FALSE(supported("ChooseColor | Defined$ You | TwoColors$ True | SubAbility$ DBNext",
                           "SVar:DBNext:DB$ DestroyAll | ValidCards$ Creature.ChosenColor"));
    EXPECT_FALSE(supported("ChooseColor | Defined$ You | ColorsFrom$ Defined | SubAbility$ DBNext",
                           "SVar:DBNext:DB$ DestroyAll | ValidCards$ Creature.ChosenColor"));
    EXPECT_FALSE(supported("ChooseColor | Defined$ Opponent | SubAbility$ DBNext",
                           "SVar:DBNext:DB$ DestroyAll | ValidCards$ Creature.ChosenColor"));
}

TEST(ChooseColorSpellSpecTest, AChooseTypeChainReadsTheMassDestroyAndStaysRefusedForOthers)
{
    // J8: DestroyAll reads a chosen type (Extinction, Kindred Dominance) as well as a colour.
    EXPECT_TRUE(readerReasons("ChooseType | Defined$ You | Type$ Creature | SubAbility$ DBNext",
                              "SVar:DBNext:DB$ DestroyAll | ValidCards$ Creature.IsNotChosenType")
                    .isEmpty());
    EXPECT_TRUE(readerReasons("ChooseType | Defined$ You | Type$ Creature | SubAbility$ DBNext",
                              "SVar:DBNext:DB$ DestroyAll | ValidCards$ Creature.ChosenType")
                    .isEmpty());
    // A link that still can't be handed the type stays refused.
    EXPECT_FALSE(readerReasons("ChooseType | Defined$ You | Type$ Creature | SubAbility$ DBNext",
                               "SVar:DBNext:DB$ Play | Valid$ Card.ChosenType | Amount$ 1")
                     .isEmpty());
}

TEST(ChooseColorSpellSpecTest, DigDigUntilDiscardAndAnimateReadTheChoice)
{
    // Q3a: dig / dig-until / discard pick / animate build their facts through applySpellChosenType.
    EXPECT_TRUE(supported("ChooseType | Defined$ You | Type$ Creature | SubAbility$ DBDig",
                          "SVar:DBDig:DB$ Dig | DigNum$ 4 | ChangeNum$ All | ChangeValid$ Creature.ChosenType | "
                          "DestinationZone$ Hand"));
    EXPECT_TRUE(supported("ChooseType | Defined$ You | Type$ Creature | SubAbility$ DBDig",
                          "SVar:DBDig:DB$ DigUntil | Valid$ Creature.ChosenType | ValidDescription$ creature | "
                          "FoundDestination$ Hand | RevealedDestination$ Graveyard"));
    EXPECT_TRUE(supported("NameCard | Defined$ You | ValidCards$ Card.nonLand | SubAbility$ DBDig",
                          "SVar:DBDig:DB$ DigUntil | Valid$ Card.NamedCard | ValidDescription$ card | "
                          "FoundDestination$ Hand | RevealedDestination$ Graveyard"));
    EXPECT_TRUE(supported("NameCard | Defined$ You | ValidCards$ Card.nonLand | SubAbility$ DBD",
                          "SVar:DBD:DB$ Discard | ValidTgts$ Player | Mode$ RevealYouChoose | "
                          "DiscardValid$ Card.NamedCard | NumCards$ 1"));
    EXPECT_TRUE(supported("NameCard | Defined$ You | ValidCards$ Card.nonLand | SubAbility$ DBD",
                          "SVar:DBD:DB$ Draw | NumCards$ X\nSVar:X:Count$Valid Card.YouCtrl+NamedCard"));
    EXPECT_TRUE(supported("ChooseColor | Defined$ You | SubAbility$ DBA",
                          "SVar:DBA:DB$ Animate | ValidTgts$ Creature | Colors$ ChosenColor | Duration$ Permanent"));
    EXPECT_TRUE(supported("ChooseType | Defined$ You | Type$ Creature | SubAbility$ DBA",
                          "SVar:DBA:DB$ Animate | ValidTgts$ Creature | Types$ ChosenType"));
}

TEST(ChooseColorSpellSpecTest, ADestroyAllZoneIsTheBattlefieldOnly)
{
    EXPECT_TRUE(supported("ChooseType | Defined$ You | Type$ Creature | SubAbility$ DBNext",
                          "SVar:DBNext:DB$ DestroyAll | ValidCards$ Creature.IsNotChosenType | Zone$ Battlefield"));
    EXPECT_FALSE(supported("ChooseType | Defined$ You | Type$ Creature | SubAbility$ DBNext",
                           "SVar:DBNext:DB$ DestroyAll | ValidCards$ Creature.IsNotChosenType | Zone$ Graveyard"));
}
