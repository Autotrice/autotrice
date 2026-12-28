/** @file train_t5b_duration_tail_test.cpp
 *  @brief `Duration$ UntilEndOfCombatYourNextTurn` on an Effect that only grants play permissions (Brazen Cannonade):
 *         it lapses at the end of combat in the permitted player's next turn, with no read in between, and other
 *         statics, triggers and replacements may not use it.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_effect_statics.h"
#include "game/server_game.h"
#include "game/server_play_permissions.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effects/effect_static.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

class LowestRng : public RNG_Abstract
{
public:
    unsigned int rand(int min, int) override
    {
        return static_cast<unsigned int>(min);
    }
};

class QuietUserInterface : public Server_AbstractUserInterface
{
public:
    QuietUserInterface(Server *_server, const ServerInfo_User &_userInfo) : Server_AbstractUserInterface(_server)
    {
        setUserInfo(_userInfo);
    }
    int getLastCommandTime() const override
    {
        return 0;
    }
    bool addSaidMessageSize(int) override
    {
        return true;
    }
    void sendProtocolItem(const Response &) override
    {
    }
    void sendProtocolItem(const SessionEvent &) override
    {
    }
    void sendProtocolItem(const GameEventContainer &) override
    {
    }
    void sendProtocolItem(const RoomEvent &) override
    {
    }
};

class ScriptedServer : public FakeServer
{
public:
    rules::CardScriptLibrary library;
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return &library;
    }
};

const char *kScripts[][2] = {
    {"peek",
     "Name:Test Peek\nManaCost:1 R\nTypes:Instant\n"
     "A:SP$ Dig | DigNum$ 1 | ChangeNum$ All | DestinationZone$ Exile | RememberChanged$ True | SubAbility$ DBEffect\n"
     "SVar:DBEffect:DB$ Effect | StaticAbilities$ STPlay | RememberObjects$ Remembered | Duration$ "
     "UntilEndOfCombatYourNextTurn | SubAbility$ DBCleanup | ForgetOnMoved$ Exile\n"
     "SVar:STPlay:Mode$ Continuous | MayPlay$ True | Affected$ Card.IsRemembered | AffectedZone$ Exile\n"
     "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"},
    {"big", "Name:Test Big\nManaCost:1 G\nTypes:Instant\n"
            "A:SP$ Effect | StaticAbilities$ Big | Duration$ UntilEndOfCombatYourNextTurn\n"
            "SVar:Big:Mode$ Continuous | Affected$ Creature.YouCtrl | AddPower$ 1 | AddToughness$ 1\n"},
    {"mixed",
     "Name:Test Mixed\nManaCost:1 R\nTypes:Instant\n"
     "A:SP$ Dig | DigNum$ 1 | ChangeNum$ All | DestinationZone$ Exile | RememberChanged$ True | SubAbility$ DBEffect\n"
     "SVar:DBEffect:DB$ Effect | StaticAbilities$ STPlay,Big | RememberObjects$ Remembered | Duration$ "
     "UntilEndOfCombatYourNextTurn | SubAbility$ DBCleanup\n"
     "SVar:STPlay:Mode$ Continuous | MayPlay$ True | Affected$ Card.IsRemembered | AffectedZone$ Exile\n"
     "SVar:Big:Mode$ Continuous | Affected$ Creature.YouCtrl | AddPower$ 1 | AddToughness$ 1\n"
     "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"},
    {"odd", "Name:Test Odd\nManaCost:1 W\nTypes:Sorcery\nA:SP$ Effect | Triggers$ Odd | Duration$ "
            "UntilEndOfCombatYourNextTurn\n"
            "SVar:Odd:Mode$ OddMode | ValidCard$ Creature.YouCtrl | TriggerZones$ Command | Execute$ "
            "Heal\nSVar:Heal:DB$ GainLife | Defined$ You | LifeAmount$ 2\n"},
    {"hush", "Name:Test Hush\nManaCost:1 W\nTypes:Instant\nA:SP$ Effect | ReplacementEffects$ Stop | Duration$ "
             "UntilEndOfCombatYourNextTurn\n"
             "SVar:Stop:Event$ DamageDone | Prevent$ True | ActiveZones$ Command | ValidTarget$ Creature.YouCtrl | "
             "Description$ Prevent all damage to your creatures.\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 6; ++i) {
        deck.addCard("Test Peek", "main");
        deck.addCard("Test Big", "main");
        deck.addCard("Test Mixed", "main");
        deck.addCard("Test Odd", "main");
        deck.addCard("Test Hush", "main");
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class DurationTailTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
        }
        for (int i = 0; i < 2; ++i) {
            users[i].set_name(std::string(1, char('A' + i)));
            users[i].set_user_level(ServerInfo_User::IsRegistered);
            uis[i] = new QuietUserInterface(&server, users[i]);
        }
    }

    void TearDown() override
    {
        delete game;
        for (auto *ui : uis) {
            delete ui;
        }
        rng = nullptr;
    }

    void startGame()
    {
        GameConfig config{.creatorInfo = users[0],
                          .gameId = 1,
                          .description = QString(),
                          .password = QString(),
                          .maxPlayers = 2,
                          .gameTypes = QList<int>(),
                          .onlyBuddies = false,
                          .onlyRegistered = false,
                          .spectatorsAllowed = false,
                          .spectatorsNeedPassword = false,
                          .spectatorsCanTalk = false,
                          .spectatorsSeeEverything = false,
                          .startingLifeTotal = 40,
                          .shareDecklistsOnLoad = false,
                          .shufflePlayers = false,
                          .commanderRules = false,
                          .automateCardEffects = true};
        game = new Server_Game(config, &room);
        ResponseContainer rc(0);
        for (auto *ui : uis) {
            game->addPlayer(ui, rc, GameRoleInfo{}, false);
        }
        const auto all = game->getPlayers();
        for (int i = 0; i < 2; ++i) {
            players[i] = qobject_cast<Server_Player *>(all.value(i));
            ASSERT_NE(players[i], nullptr);
            Command_DeckSelect cmd;
            cmd.set_deck(makeDeck());
            GameEventStorage ges;
            ASSERT_EQ(players[i]->cmdDeckSelect(cmd, rc, ges), Response::RespOk);
            players[i]->setReadyStart(true);
        }
        QMetaObject::invokeMethod(game, "doStartGameIfReady", Qt::DirectConnection, Q_ARG(bool, false));
        ASSERT_TRUE(game->getGameStarted());
        keepAllOpeningHands(game);
    }

    /// Moves the first card called @p name from the library to @p zone.
    static Server_Card *put(Server_Player *player, const QString &name, const char *zone)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *to = player->getZones().value(zone);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                const QList<Server_Card *> before = to->getCards();
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, to, 0, 0), Response::RespOk);
                for (Server_Card *card : to->getCards()) {
                    if (!before.contains(card)) {
                        return card;
                    }
                }
                return to->getCards().last();
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static QString refusalOf(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext) &&
                event.GetExtension(Event_GameLogNotice::ext).notice_type() == Event_GameLogNotice::RESOLVE_REFUSED) {
                return QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
            }
        }
        return {};
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    QList<serverrules::PlayPermission> permissions(int playerId)
    {
        return serverrules::playPermissionsOf(game, server.library, playerId);
    }

    /// Player 0's turn, in @p phase, with nothing read yet.
    void startOnOwnTurn(int phase)
    {
        startGame();
        if (game->getActivePlayer() != 0) {
            game->setActivePlayer(0);
        }
        game->setActivePhase(phase);
    }

    /// Player 0 resolves a Test Peek: one card exiled and one permission for it.
    void cast()
    {
        GameEventStorage ges;
        ASSERT_EQ(resolve(players[0], put(players[0], "Test Peek", ZoneNames::STACK), ges), Response::RespOk)
            << refusalOf(ges).toStdString();
    }
};

static constexpr int kMain1 = 3;
static constexpr int kEndOfCombat = 8;
static constexpr int kMain2 = 9;
static constexpr int kEnd = 10;

TEST_F(DurationTailTest, GrantedBeforeCombatLapsesWhenThatCombatEnds)
{
    startOnOwnTurn(kMain1);
    cast();
    ASSERT_EQ(permissions(0).size(), 1);
    EXPECT_EQ(permissions(0)[0].duration, serverrules::PlayDuration::UntilEndOfCombatOfYourNextTurn);
    EXPECT_TRUE(permissions(1).isEmpty());
    game->setActivePhase(kEndOfCombat);
    EXPECT_EQ(permissions(0).size(), 1);
    game->setActivePhase(kMain2);
    EXPECT_TRUE(permissions(0).isEmpty());
    EXPECT_TRUE(game->getPlayBook().all().isEmpty());
}

TEST_F(DurationTailTest, GrantedAfterCombatLastsToTheNextTurnsCombat)
{
    startOnOwnTurn(kMain2); // Brazen Cannonade is made in the postcombat main phase
    cast();
    ASSERT_EQ(permissions(0).size(), 1);
    game->setActivePhase(kEnd);
    EXPECT_EQ(permissions(0).size(), 1);
    game->setActivePlayer(1);
    game->setActivePhase(kMain1);
    EXPECT_EQ(permissions(0).size(), 1);
    game->setActivePlayer(0);
    game->setActivePhase(kMain1);
    EXPECT_EQ(permissions(0).size(), 1);
    game->setActivePhase(kEndOfCombat);
    EXPECT_EQ(permissions(0).size(), 1);
    game->setActivePhase(kMain2);
    EXPECT_TRUE(permissions(0).isEmpty());
}

TEST_F(DurationTailTest, GrantedOnAnOpponentsTurnLastsToYourNextCombat)
{
    startGame();
    game->setActivePlayer(1);
    game->setActivePhase(kMain1);
    cast();
    ASSERT_EQ(permissions(0).size(), 1);
    game->setActivePhase(kEnd);
    EXPECT_EQ(permissions(0).size(), 1);
    game->setActivePlayer(0);
    game->setActivePhase(kMain1);
    EXPECT_EQ(permissions(0).size(), 1);
    game->setActivePhase(kMain2);
    EXPECT_TRUE(permissions(0).isEmpty());
}

TEST_F(DurationTailTest, UnreadAcrossTheTurnStillLapses)
{
    startOnOwnTurn(kMain1);
    cast();
    game->setActivePlayer(1); // the combat was never read
    game->setActivePlayer(0);
    game->setActivePhase(kMain1);
    EXPECT_TRUE(permissions(0).isEmpty());
}

TEST_F(DurationTailTest, ExtraTurnOfTheOpponentDelaysIt)
{
    startGame();
    game->setActivePlayer(1);
    game->setActivePhase(kMain1);
    game->addExtraTurns(1, 1);
    cast();
    ASSERT_EQ(permissions(0).size(), 1);
    game->nextTurn(); // the opponent's extra turn
    ASSERT_EQ(game->getActivePlayer(), 1);
    game->setActivePhase(kMain2);
    EXPECT_EQ(permissions(0).size(), 1);
    game->nextTurn();
    ASSERT_EQ(game->getActivePlayer(), 0);
    game->setActivePhase(kMain2);
    EXPECT_TRUE(permissions(0).isEmpty());
}

TEST_F(DurationTailTest, UndoTakesTheGrantBack)
{
    startOnOwnTurn(kMain1);
    cast();
    ASSERT_EQ(permissions(0).size(), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(permissions(0).isEmpty());
    EXPECT_TRUE(game->getPlayBook().all().isEmpty());
}

TEST_F(DurationTailTest, OnlyPlayPermissionsMayUseTheDuration)
{
    startGame();
    auto reasons = [&](const char *card) {
        const auto script = server.library.find(QString::fromUtf8(card)).script;
        EXPECT_NE(script, nullptr) << card;
        const rules::CardFace *face = &script->faces[0];
        QStringList all;
        for (const rules::ScriptAbility &ability : face->abilities) {
            if (ability.api == QLatin1String("Effect")) {
                all += rules::EffectStaticSpec::parse(ability, face->svars).reasons;
            }
        }
        for (const QString &key : face->svars.keys()) {
            const rules::ScriptAbility ability = rules::ScriptAbility::parse(face->svars.value(key));
            if (ability.api == QLatin1String("Effect")) {
                all += rules::EffectStaticSpec::parse(ability, face->svars).reasons;
            }
        }
        return all;
    };
    EXPECT_TRUE(reasons("Test Peek").isEmpty()) << reasons("Test Peek").join(",").toStdString();
    const QString expected = QStringLiteral("duration:UntilEndOfCombatYourNextTurn");
    EXPECT_TRUE(reasons("Test Big").contains(expected));
    EXPECT_TRUE(reasons("Test Mixed").contains(expected));
    EXPECT_TRUE(reasons("Test Odd").contains(expected));
    EXPECT_TRUE(reasons("Test Hush").contains(expected));
}

TEST_F(DurationTailTest, ARefusedEffectGrantsNothingAndChangesNothing)
{
    startOnOwnTurn(kMain1);
    Server_Card *big = put(players[0], "Test Big", ZoneNames::STACK);
    GameEventStorage ges;
    resolve(players[0], big, ges);
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
    EXPECT_TRUE(game->getPlayBook().all().isEmpty());
}

} // namespace
