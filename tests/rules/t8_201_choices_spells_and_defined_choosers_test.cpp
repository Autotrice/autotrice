// t8-201: choices: spells and defined choosers. A RepeatEach pass over players lets its player make a ChooseType or
// ChooseNumber choice (`Defined$ Player.IsRemembered`, written as `RepeatEachPlayer[:<id>]` in the chain), and a
// spell's chosen type is read by a Bookkeeping `RememberAll$ <type>.ChosenType`. Scripts are made-up cards written
// in Forge's syntax, shaped like Harsh Mercy's and Mind Bomb's.

#include <QMap>
#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/choose_spec.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
ScriptAbility link(const char *text)
{
    return ScriptAbility::parse(QString::fromLatin1(text));
}

QStringList linkReasons(const char *text, const QMap<QString, QString> *svars = nullptr)
{
    return checkAbilityLink(link(text), false, svars);
}

QString joined(const QStringList &reasons)
{
    return reasons.join(QLatin1Char(','));
}
} // namespace

// choose:defined for ChooseType: a RepeatEach pass over players is the one other-chooser form read. The check sees
// the bare `Player.IsRemembered` (the id is written into the chain only when a pass runs).
TEST(T8_201Choices, ChooseTypeByTheIterationPlayerIsRead)
{
    const ChooseSpec bare = ChooseSpec::parse(link("DB$ ChooseType | Defined$ Player.IsRemembered | Type$ Creature"));
    EXPECT_TRUE(bare.reasons.isEmpty()) << joined(bare.reasons).toStdString();
    EXPECT_TRUE(bare.chooserRemembered);
    EXPECT_EQ(bare.chooserId, -1);

    // The resolver rewrites the iteration player into the link as `RepeatEachPlayer:<id>`: that id answers.
    const ChooseSpec pass = ChooseSpec::parse(link("DB$ ChooseType | Defined$ RepeatEachPlayer:3 | Type$ Creature"));
    EXPECT_TRUE(pass.reasons.isEmpty()) << joined(pass.reasons).toStdString();
    EXPECT_TRUE(pass.chooserRemembered);
    EXPECT_EQ(pass.chooserId, 3);

    EXPECT_TRUE(linkReasons("DB$ ChooseType | Defined$ Player.IsRemembered | Type$ Creature").isEmpty());
    EXPECT_TRUE(linkReasons("DB$ ChooseType | Defined$ RepeatEachPlayer:3 | Type$ Creature").isEmpty());
}

// Every other named chooser still needs a prompt for someone else, and a colour or name choice is not widened: its
// value is stored differently and no card in this slice reads it that way.
TEST(T8_201Choices, ChooseTypeByOtherPlayersAndColourOrNameStaysManual)
{
    for (const char *defined : {"Opponent", "Targeted", "TriggeredPlayer", "Player"}) {
        EXPECT_TRUE(linkReasons(QStringLiteral("DB$ ChooseType | Defined$ %1 | Type$ Creature")
                                    .arg(QLatin1String(defined))
                                    .toLatin1()
                                    .constData())
                        .contains("choose:defined"))
            << defined;
    }
    EXPECT_TRUE(linkReasons("DB$ ChooseColor | Defined$ Player.IsRemembered").contains("choose:defined"));
    EXPECT_TRUE(linkReasons("DB$ NameCard | Defined$ Player.IsRemembered | ChooseFromList$ Forest,Island")
                    .contains("choose:defined"));
}

// choosenumber:defined for ChooseNumber: the RepeatEach pass player chooses the number. Bounds that read that
// chooser (`Max$ LifeTotal`) and the other player forms stay manual.
TEST(T8_201Choices, ChooseNumberByTheIterationPlayerIsRead)
{
    const ChooseNumberSpec bare =
        ChooseNumberSpec::parse(link("DB$ ChooseNumber | Defined$ Player.IsRemembered | Min$ 0 | Max$ 3"));
    EXPECT_TRUE(bare.reasons.isEmpty()) << joined(bare.reasons).toStdString();
    EXPECT_TRUE(bare.chooserRemembered);
    EXPECT_EQ(bare.chooserId, -1);

    const ChooseNumberSpec pass =
        ChooseNumberSpec::parse(link("DB$ ChooseNumber | Defined$ RepeatEachPlayer:4 | Min$ 0 | Max$ 3"));
    EXPECT_TRUE(pass.reasons.isEmpty()) << joined(pass.reasons).toStdString();
    EXPECT_EQ(pass.chooserId, 4);

    // The enchanted card's controller is read since #3086.
    EXPECT_TRUE(ChooseNumberSpec::parse(link("DB$ ChooseNumber | Defined$ EnchantedController | Min$ 0 | Max$ 3"))
                    .reasons.isEmpty());
    for (const char *defined : {"Opponent", "TargetedAndYou", "Remembered"}) {
        EXPECT_TRUE(ChooseNumberSpec::parse(link(QStringLiteral("DB$ ChooseNumber | Defined$ %1 | Min$ 0 | Max$ 3")
                                                     .arg(QLatin1String(defined))
                                                     .toLatin1()
                                                     .constData()))
                        .reasons.contains("choosenumber:defined"))
            << defined;
    }
    EXPECT_TRUE(ChooseNumberSpec::parse(link("DB$ ChooseNumber | Defined$ You | Min$ 1 | Max$ 3")).reasons.isEmpty());
}

// CHOOSE-TYPE-SPELLS: a Bookkeeping that remembers the board by the spell's chosen type is handed the choice, like
// the mass move and the mass destroy. A link that reads the type but has no handler for it still raises the reason.
TEST(T8_201Choices, BookkeepingRememberAllReadsTheSpellsChosenType)
{
    QMap<QString, QString> svars;
    svars.insert(QStringLiteral("DBRemember"), QStringLiteral("DB$ Bookkeeping | RememberAll$ Creature.ChosenType"));
    const ScriptAbility choose =
        link("DB$ ChooseType | Defined$ Player.IsRemembered | Type$ Creature | SubAbility$ DBRemember");
    EXPECT_TRUE(chosenTypeSpellReaderReasons(choose, &svars).isEmpty())
        << joined(chosenTypeSpellReaderReasons(choose, &svars)).toStdString();
    EXPECT_TRUE(linkReasons("DB$ Bookkeeping | RememberAll$ Creature.ChosenType", &svars).isEmpty());

    QMap<QString, QString> unread = svars;
    unread.insert(QStringLiteral("DBRemember"), QStringLiteral("DB$ Play | Valid$ Card.ChosenType | Amount$ 1"));
    EXPECT_TRUE(chosenTypeSpellReaderReasons(choose, &unread).contains("choose:spell-reader"));
}

// The Harsh Mercy shape: each player picks a creature type, the board is remembered by the chosen type and the
// creatures that are not remembered are destroyed. Every link of the loop is supported.
TEST(T8_201Choices, TheHarshMercyLoopIsSupported)
{
    QMap<QString, QString> svars;
    svars.insert(QStringLiteral("DBChooseType"),
                 QStringLiteral("DB$ ChooseType | Defined$ Player.IsRemembered | Type$ Creature | SubAbility$ "
                                "DBRemember"));
    svars.insert(QStringLiteral("DBRemember"), QStringLiteral("DB$ Bookkeeping | RememberAll$ Creature.ChosenType"));
    const QStringList reasons = linkReasons(
        "SP$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBChooseType | SubAbility$ DBDestroyAll", &svars);
    EXPECT_TRUE(reasons.isEmpty()) << joined(reasons).toStdString();
    EXPECT_TRUE(linkReasons("DB$ DestroyAll | ValidCards$ Creature.!IsRemembered | NoRegen$ True", &svars).isEmpty());
}

// The Mind Bomb shape: each player chooses how many cards to discard, discards them, and takes 3 minus that many
// damage. The size of the remembered set includes the iteration player, which the script takes off.
TEST(T8_201Choices, TheMindBombLoopIsSupported)
{
    QMap<QString, QString> svars;
    svars.insert(QStringLiteral("DBChoose"),
                 QStringLiteral("DB$ ChooseNumber | Defined$ Player.IsRemembered | Min$ 0 | Max$ 3 | SubAbility$ "
                                "DBDiscard"));
    svars.insert(QStringLiteral("DBDiscard"),
                 QStringLiteral("DB$ Discard | Defined$ Player.IsRemembered | NumCards$ X | Mode$ TgtChoose | "
                                "RememberDiscarded$ True | SubAbility$ DBDamage"));
    svars.insert(QStringLiteral("DBDamage"),
                 QStringLiteral("DB$ DealDamage | Defined$ Player.IsRemembered | NumDmg$ Z"));
    svars.insert(QStringLiteral("X"), QStringLiteral("Count$ChosenNumber"));
    svars.insert(QStringLiteral("Y"), QStringLiteral("Count$RememberedSize/Minus.1"));
    svars.insert(QStringLiteral("Z"), QStringLiteral("SVar$Y/NMinus.3"));
    const QStringList reasons =
        linkReasons("SP$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBChoose", &svars);
    EXPECT_TRUE(reasons.isEmpty()) << joined(reasons).toStdString();
}
