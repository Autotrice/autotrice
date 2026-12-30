/** @file train_t8_109_combat_static_whose_gate_or_selector_the_test.cpp
 *  @brief CantAttack and CantBlock selectors IsGoaded and ControlledBy Opponent.castSpellThisTurn. Scripts are made-up
 *  cards in Forge syntax.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat_restrictions.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <QList>
#include <QProcessEnvironment>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_declare_blocker.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_set_designation.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_combat_changed.pb.h>
#include <libcockatrice/protocol/pb/event_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/event_game_joined.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_game_state_changed.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/untap_other_static.h>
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
    void sendProtocolItem(const GameEventContainer &container) override
    {
        for (const GameEvent &event : container.event_list()) {
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                notices.append(event.GetExtension(Event_GameLogNotice::ext).notice_type());
            }
        }
    }
    QList<int> notices;
    void sendProtocolItem(const RoomEvent &) override
    {
    }
};

/// A server with a card script library, as Servatrice has when game/forge_cardsfolder is set.
class ScriptedServer : public FakeServer
{
public:
    rules::CardScriptLibrary library;
    bool hasLibrary = true;
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return hasLibrary ? &library : nullptr;
    }
};

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1\nTypes:Creature Bear\nPT:2/2\n"},
    {"giant", "Name:Test Giant\nManaCost:1\nTypes:Creature Giant\nPT:4/4\n"},
    {"island", "Name:Island\nManaCost:1\nTypes:Basic Land Island\n"},
    {"forest", "Name:Forest\nManaCost:1\nTypes:Basic Land Forest\n"},
    {"arbiter", "Name:Test Arbiter\nManaCost:1\nTypes:Creature Angel\nPT:5/6\nS:Mode$ CantAttack | ValidCard$ "
                "Creature.ControlledBy Opponent.castSpellThisTurn\n"},
    {"quasit", "Name:Test Quasit\nManaCost:1\nTypes:Creature Demon\nPT:3/2\nS:Mode$ CantBlock | ValidCard$ "
               "Creature.IsGoaded+OppCtrl\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Giant", "Test Arbiter", "Test Quasit"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 4; ++i) {
        deck.addCard("Test Bear", "main");
        deck.addCard("Island", "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class CombatGateSelectorTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        for (int i = 0; i < 3; ++i) {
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

    void startGame(bool automate = true, bool commanderRules = false)
    {
        GameConfig config{.creatorInfo = users[0],
                          .gameId = 1,
                          .description = QString(),
                          .password = QString(),
                          .maxPlayers = 3,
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
                          .commanderRules = commanderRules,
                          .automateCardEffects = automate};
        game = new Server_Game(config, &room);
        ResponseContainer rc(0);
        for (auto *ui : uis) {
            game->addPlayer(ui, rc, GameRoleInfo{}, false);
        }
        const auto all = game->getPlayers();
        for (int i = 0; i < 3; ++i) {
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
        ASSERT_EQ(game->getActivePlayer(), 0);
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from hand or library to the battlefield.
    static Server_Card *put(Server_Player *player, const QString &name, const char *to = ZoneNames::TABLE)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() == name) {
                    const QList<Server_Card *> before = zone(player, to)->getCards();
                    CardToMove move;
                    move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0),
                              Response::RespOk);
                    for (Server_Card *moved : zone(player, to)->getCards()) {
                        if (!before.contains(moved)) {
                            return moved;
                        }
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static CombatAttack attack(const Server_Card *attacker,
                               int attackerPlayer,
                               int defender,
                               QList<QPair<int, const Server_Card *>> blockers = {})
    {
        CombatAttack result;
        result.attackerPlayerId = attackerPlayer;
        result.attackerCardId = attacker->getId();
        result.defenderPlayerId = defender;
        for (const auto &[player, card] : blockers) {
            result.blockers.append({player, card->getId()});
        }
        return result;
    }

    QList<CombatIssue> issues(const QList<CombatAttack> &attacks, bool blockersDeclared = false)
    {
        return combatRestrictionIssues(game, server.library, attacks, blockersDeclared);
    }
    /// A client casts the card @p card from its hand.
    Response::ResponseCode cast(Server_Player *player, Server_Card *card)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(ZoneNames::HAND);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(ZoneNames::STACK);
        cmd->set_x(0);
        cmd->set_y(0);
        ResponseContainer rc(0);
        GameEventStorage ges;
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    void goad(const Server_Card *card, int owner, int goader)
    {
        EndOfTurnBuff buff;
        buff.targetPlayerId = owner;
        buff.targetCardId = card->getId();
        buff.goadedBy = goader;
        game->addEotBuffs({buff});
    }
};

} // namespace

TEST_F(CombatGateSelectorTest, OpponentWhoCastASpellCantAttack)
{
    startGame();
    put(players[0], "Test Arbiter");
    Server_Card *bear = put(players[1], "Test Bear");
    Server_Card *other = put(players[2], "Test Bear");
    EXPECT_TRUE(issues({attack(bear, 1, 0)}).isEmpty());
    // Cast a spell from player 1's hand: only player 1's creatures are barred.
    Server_Card *spell = put(players[1], "Test Bear", ZoneNames::HAND);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(cast(players[1], spell), Response::RespOk);
    const auto result = issues({attack(bear, 1, 0), attack(other, 2, 0)});
    ASSERT_EQ(result.size(), 1);
    EXPECT_EQ(result[0].cardId, bear->getId());
}

TEST_F(CombatGateSelectorTest, ControllersOwnCreaturesAreNotBarredByTheirOwnSpells)
{
    startGame();
    Server_Card *arbiter = put(players[0], "Test Arbiter");
    ASSERT_NE(arbiter, nullptr);
    Server_Card *giant = put(players[0], "Test Giant");
    Server_Card *spell = put(players[0], "Test Bear", ZoneNames::HAND);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(cast(players[0], spell), Response::RespOk);
    EXPECT_TRUE(issues({attack(giant, 0, 1)}).isEmpty());
}

TEST_F(CombatGateSelectorTest, GoadedCreaturesOfOpponentsCantBlock)
{
    startGame();
    put(players[0], "Test Quasit");
    Server_Card *attacker = put(players[0], "Test Giant");
    Server_Card *goaded = put(players[1], "Test Bear");
    Server_Card *free = put(players[1], "Test Bear");
    EXPECT_TRUE(issues({attack(attacker, 0, 1, {{1, goaded}, {1, free}})}).isEmpty());
    goad(goaded, 1, 0);
    const auto result = issues({attack(attacker, 0, 1, {{1, goaded}, {1, free}})});
    ASSERT_EQ(result.size(), 1);
    EXPECT_EQ(result[0].cardId, goaded->getId());
}
