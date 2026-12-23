/** @file player_target_forms_test.cpp
 *  @brief PLAYER-TARGET-FORMS: more player spellings in `Defined$`, `ValidTgts$`, `Choices$` and `ValidTarget$`.
 *  @ingroup Tests
 */

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/player_spec.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/target_spec.h>

using rules::PlayerSpec;
using rules::TargetSpec;

namespace
{
QStringList check(const char *text)
{
    return rules::checkAbilityLink(rules::ScriptAbility::parse(text), false, nullptr, {}, false);
}
} // namespace

TEST(PlayerTargetFormsTest, PlayerEnchantedByIsTheEnchantedPlayer)
{
    EXPECT_EQ(PlayerSpec::parse("Player.EnchantedBy").kind, PlayerSpec::Kind::EnchantedPlayer);
    // t5a-defplayer-selector-forms: Player.<property> reads the property after the base, so this is the players
    // controlling a permanent enchanted by the source.
    EXPECT_EQ(PlayerSpec::parse("Player.controlsPermanent.EnchantedBy").kind, PlayerSpec::Kind::ControlsPermanent);
    EXPECT_EQ(check("DB$ Mill | Defined$ Player.EnchantedBy | NumCards$ 2"), QStringList{});
}

TEST(PlayerTargetFormsTest, PlayerOtherIsASupportedDefinedPlayer)
{
    EXPECT_EQ(check("DB$ Draw | Defined$ Player.Other | NumCards$ 1"), QStringList{});
    EXPECT_EQ(check("DB$ LoseLife | Defined$ Player.Other | LifeAmount$ 1"), QStringList{});
}

TEST(PlayerTargetFormsTest, PlayerOtherTargetsOpponents)
{
    const TargetSpec spec = TargetSpec::parse("Player.Other");
    EXPECT_TRUE(spec.isSupported());
    EXPECT_EQ(spec.players, TargetSpec::OpponentsOnly);
    EXPECT_FALSE(spec.activeOnly);
}

TEST(PlayerTargetFormsTest, OpponentWhoseTurnItIs)
{
    const TargetSpec spec = TargetSpec::parse("Player.Opponent+Active");
    EXPECT_TRUE(spec.isSupported());
    EXPECT_EQ(spec.players, TargetSpec::OpponentsOnly);
    EXPECT_TRUE(spec.activeOnly);
    // A broader player term in the same list lifts the restriction.
    EXPECT_FALSE(TargetSpec::parse("Player.Opponent+Active,Player").activeOnly);
    EXPECT_FALSE(TargetSpec::parse("Opponent,Player.Opponent+Active").activeOnly);
}

TEST(PlayerTargetFormsTest, OtherPlayerQualifiersStayUnsupported)
{
    for (const char *form : {"Player.wasDealtDamageThisTurn", "Opponent.IsCorrupted"}) {
        EXPECT_FALSE(TargetSpec::parse(form).isSupported()) << form;
    }
    // `Player.!CardOwner` is a target restriction the picker enforces (Crown of Doom).
    EXPECT_TRUE(TargetSpec::parse("Player.!CardOwner").isSupported());
    EXPECT_TRUE(TargetSpec::parse("Player.!CardOwner").notCardOwner);
}

TEST(PlayerTargetFormsTest, ChoosePlayerAcceptsEverySpellingOfOpponents)
{
    for (const char *choices : {"Opponent", "Player.Opponent", "Player.Other", "Player"}) {
        const QByteArray text = QByteArray("DB$ ChoosePlayer | Defined$ You | Choices$ ") + choices;
        EXPECT_EQ(check(text.constData()), QStringList{}) << choices;
    }
    // `Player.Active` names the player whose turn it is, which the chooser already resolves.
    EXPECT_EQ(check("DB$ ChoosePlayer | Defined$ You | Choices$ Player.Active"), QStringList{});
}

// S1a2: `TargetingPlayer$` names who picks the target; `TargetingPlayerControls$ True` limits the pick to what that
// player controls. The rules side accepts the forms the server can read and refuses the rest.
TEST(PlayerTargetFormsTest, TargetingPlayerOpponentIsReadOnTheTargetedApis)
{
    for (const char *line : {"DB$ Destroy | ValidTgts$ Creature | TargetingPlayer$ Player.Opponent",
                             "DB$ Destroy | ValidTgts$ Creature | TargetingPlayer$ Opponent",
                             "DB$ DealDamage | ValidTgts$ Any | NumDmg$ 1 | TargetingPlayer$ Player.Opponent",
                             "DB$ TargetOnly | ValidTgts$ Creature | TargetingPlayer$ Player.Opponent",
                             "DB$ PutCounter | ValidTgts$ Creature | CounterType$ P1P1 | CounterNum$ 1 | "
                             "TargetingPlayer$ Player.Opponent",
                             "DB$ Tap | ValidTgts$ Creature | TargetingPlayer$ Player.Opponent | "
                             "TargetingPlayerControls$ True",
                             "SP$ GainControl | ValidTgts$ Creature | TargetingPlayer$ Player.Opponent | "
                             "TargetingPlayerControls$ True"}) {
        EXPECT_TRUE(check(line).isEmpty()) << "error: " << line << " => " << check(line).join(',').toStdString();
    }
}

TEST(PlayerTargetFormsTest, TargetingPlayerNeedsATargetAndAReadableChooser)
{
    // No ValidTgts$: nothing to choose.
    EXPECT_EQ(check("DB$ Destroy | Defined$ Self | TargetingPlayer$ Player.Opponent"),
              QStringList{"param:Destroy.TargetingPlayer"});
    // A chooser no one can resolve.
    EXPECT_EQ(check("DB$ Destroy | ValidTgts$ Creature | TargetingPlayer$ Player.Frobnicated"),
              QStringList{"param:Destroy.TargetingPlayer"});
    // automated by #1934: the shared target reader reads any defined player as the chooser, so the controller
    // (the default chooser anyway) is accepted too.
    EXPECT_EQ(check("DB$ Destroy | ValidTgts$ Creature | TargetingPlayer$ You"), QStringList{});
    // A trigger's player is only known inside a trigger.
    EXPECT_EQ(check("DB$ Destroy | ValidTgts$ Creature | TargetingPlayer$ TriggeredPlayer"),
              QStringList{"param:Destroy.TargetingPlayer"});
    // The controls limit means nothing without a chooser.
    EXPECT_EQ(check("DB$ Destroy | ValidTgts$ Creature | TargetingPlayerControls$ True"),
              QStringList{"param:Destroy.TargetingPlayerControls"});
    EXPECT_EQ(check("DB$ Destroy | ValidTgts$ Creature | TargetingPlayer$ Player.Opponent | "
                    "TargetingPlayerControls$ False"),
              QStringList{"param:Destroy.TargetingPlayerControls"});
}

TEST(PlayerTargetFormsTest, TargetingPlayerIsReadOnAnyTargetedApiOnly)
{
    // automated by #1934: the shared pick prompt reads TargetingPlayer$ for every targeted API, Draw included.
    EXPECT_EQ(check("DB$ Draw | ValidTgts$ Player | TargetingPlayer$ Player.Opponent | NumCards$ 1"), QStringList{});
    // With no target of its own there is nothing to pick: still refused.
    EXPECT_TRUE(check("DB$ Draw | Defined$ You | TargetingPlayer$ Player.Opponent | NumCards$ 1")
                    .contains(QStringLiteral("param:Draw.TargetingPlayer")));
}

TEST(PlayerTargetFormsTest, TriggeredChooserIsReadInsideATrigger)
{
    const auto supported = [](const char *text) {
        const rules::FaceSupport s = rules::checkSupport(rules::CardScript::parse(QString::fromLatin1(text)).faces[0]);
        for (const auto &a : s.abilities) {
            if (a.source.startsWith("T:")) {
                return a.supported;
            }
        }
        return false;
    };
    EXPECT_TRUE(supported("Name:Test\nManaCost:1\nTypes:Enchantment\n"
                          "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ Player | TriggerZones$ Battlefield | "
                          "Execute$ TrigDestroy\n"
                          "SVar:TrigDestroy:DB$ Destroy | ValidTgts$ Creature | TargetingPlayer$ TriggeredPlayer\n"));
}

// Defined$ missing on a player-targeted GainControl: Forge acts on the effect's own permanent.
TEST(PlayerTargetFormsTest, PlayerTargetGainControlWithoutDefinedReadsSelf)
{
    EXPECT_EQ(check("DB$ GainControl | ValidTgts$ Opponent"), QStringList{});
    EXPECT_EQ(check("DB$ GainControl | ValidTgts$ Player | TgtPrompt$ Select target player"), QStringList{});
    // A written new controller still contradicts a player target.
    EXPECT_TRUE(check("DB$ GainControl | ValidTgts$ Opponent | NewController$ You")
                    .contains("shape:playerTargetWithNewController"))
        << "error: " << check("DB$ GainControl | ValidTgts$ Opponent | NewController$ You").join(',').toStdString();
}

TEST(PlayerTargetFormsTest, PlayerTargetMassTakeStillRead)
{
    EXPECT_EQ(check("DB$ GainControl | ValidTgts$ Player | AllValid$ Creature.TargetedPlayerCtrl | NewController$ You"),
              QStringList{});
    // #2344 (fix for #2306) hands a mass take to the targeted player when NewController$ names it.
    EXPECT_EQ(check("DB$ GainControl | ValidTgts$ Opponent | AllValid$ Permanent.StrictlyOther+YouCtrl | "
                    "NewController$ TargetedPlayer"),
              QStringList{});
    // A new controller that names several players is still refused.
    EXPECT_FALSE(check("DB$ GainControl | ValidTgts$ Opponent | AllValid$ Permanent.StrictlyOther+YouCtrl | "
                       "NewController$ Player.Opponent")
                     .isEmpty());
}
