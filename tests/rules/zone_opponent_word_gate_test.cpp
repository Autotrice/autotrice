/** @file zone_opponent_word_gate_test.cpp
 *  @brief review-G1 follow-up (#4386): the ChangeZone rules gates read "every opponent" (`DefinedPlayer$` across the
 *         battlefield) and "an opponent chooses" (`Chooser$`) through PlayerSpec::isOpponentsOnly, so every opponent
 *         word the predicate knows (`Opponent`, `Player.Opponent`, `Player.Other`) is judged alike. A property on an
 *         opponent base names some opponents only and stays refused.
 *  @ingroup Tests
 */

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/player_spec.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
const QStringList kOpponentWords = {QStringLiteral("Opponent"), QStringLiteral("Player.Opponent"),
                                    QStringLiteral("Player.Other")};

/// The support reasons for @p line with every `{who}` replaced by @p who.
QStringList reasons(QString line, const QString &who)
{
    return checkAbilityLink(ScriptAbility::parse(line.replace(QStringLiteral("{who}"), who)));
}

// T8-308 s1 / t8-942: each acting player picks across the battlefield and hand (Descent into Madness, Nicol Bolas).
const char *kAcross = "DB$ ChangeZone | Origin$ Battlefield,Hand | Destination$ Exile | DefinedPlayer$ {who} | "
                      "ChangeType$ Card | ChangeNum$ 1 | Mandatory$ True";
} // namespace

TEST(ZoneOpponentWordGate, AcrossBattlefieldReadsEveryOpponentWord)
{
    for (const QString &who : kOpponentWords) {
        ASSERT_TRUE(PlayerSpec::parse(who).isOpponentsOnly()) << who.toStdString();
        EXPECT_EQ(reasons(kAcross, who), QStringList{}) << who.toStdString();
    }
    for (const char *who : {"You", "Player"}) {
        EXPECT_EQ(reasons(kAcross, who), QStringList{}) << who;
    }
}

TEST(ZoneOpponentWordGate, AcrossBattlefieldRefusesSomeOpponentsAndOtherPlayers)
{
    for (const char *who : {"Opponent.withMoreLandsThanYou", "TriggeredPlayer", "Targeted", "ChosenPlayer",
                            "Player.Opponent & You", "Opponents"}) {
        EXPECT_TRUE(reasons(kAcross, who).contains(QStringLiteral("param:ChangeZone.DefinedPlayer"))) << who;
    }
}

TEST(ZoneOpponentWordGate, AnOpponentChooserIsEveryOpponentWord)
{
    // Each line is read with `Chooser$ Opponent` (B2, #2956, ZONE-EXILE-PICK); the other opponent words read alike.
    const char *lines[] = {
        // a pick from the caster's hand (chooserReasons, not a search)
        "DB$ ChangeZone | Origin$ Hand | Destination$ Exile | Chooser$ {who}",
        // an opponent searches the caster's library (chooserReasons for a search)
        "DB$ ChangeZone | Origin$ Library | Destination$ Exile | ChangeType$ Card | ChangeNum$ 1 | DefinedPlayer$ You | "
        "Chooser$ {who} | Shuffle$ True",
        // an opponent picks from the caster's exile (chooserNamesOnePlayer)
        "DB$ ChangeZone | Origin$ Exile | Destination$ Hand | ChangeType$ Card.YouOwn | ChangeNum$ 1 | Hidden$ True | "
        "Chooser$ {who}",
        // an opponent picks the host (Attach, chooserNamesOnePlayer)
        "DB$ Attach | Choices$ Creature | Chooser$ {who}",
    };
    for (const char *line : lines) {
        for (const QString &who : kOpponentWords) {
            EXPECT_EQ(reasons(line, who), QStringList{}) << line << " / " << who.toStdString();
        }
    }
    // chooserReasons: some opponents (a property on the base) are not one opponent the caster can name. The
    // chooserNamesOnePlayer readers take such a form when the server resolves it to exactly one player.
    for (const char *line : {lines[0], lines[1]}) {
        EXPECT_TRUE(reasons(line, QStringLiteral("Opponent.withMoreLandsThanYou"))
                        .contains(QStringLiteral("param:ChangeZone.Chooser")))
            << line;
    }
}

TEST(ZoneOpponentWordGate, ChooserNamesOnePlayerReadsEveryOpponentWord)
{
    for (const QString &who : kOpponentWords) {
        EXPECT_TRUE(chooserNamesOnePlayer(who)) << who.toStdString();
    }
    for (const char *who : {"Player", "Opponents", ""}) {
        EXPECT_FALSE(chooserNamesOnePlayer(QString::fromLatin1(who))) << who;
    }
}
