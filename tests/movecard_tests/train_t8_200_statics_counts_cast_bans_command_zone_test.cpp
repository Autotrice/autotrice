/** @file train_t8_200_statics_counts_cast_bans_command_zone_test.cpp
 *  @brief Xantid Swarm's attack trigger (`RememberObjects$ TriggeredDefendingPlayer` + a `CantBeCast` static) bans the
 *         defending player's casts through the server, and only theirs. Made-up Swarm script.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (this test is in grouped-tests.cmake).

namespace
{

class QuietRng : public RNG_Abstract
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
            if (event.HasExtension(Event_GameLogNotice::ext) &&
                event.GetExtension(Event_GameLogNotice::ext).notice_type() == Event_GameLogNotice::CAST_RESTRICTED) {
                ++castNotices;
            }
        }
    }
    int castNotices = 0;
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
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"swarm", "Name:Test Swarm\nManaCost:G\nTypes:Creature Insect\nPT:0/1\n"
              "T:Mode$ Attacks | ValidCard$ Card.Self | Execute$ TrigEffect | TriggerDescription$ Whenever this "
              "attacks, defending player can't cast spells this turn.\n"
              "SVar:TrigEffect:DB$ Effect | RememberObjects$ TriggeredDefendingPlayer | StaticAbilities$ STCantCast\n"
              "SVar:STCantCast:Mode$ CantBeCast | ValidCard$ Card | Caster$ Player.IsRemembered | Description$ x\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 28; ++i) {
        deck.addCard("Test Bear", "main");
    }
    deck.addCard("Test Swarm", "main");
    deck.addCard("Test Swarm", "main");
    return deck.writeToString_Native().toStdString();
}

class XantidSwarmCastBanTest : public ::testing::Test
{
protected:
    QuietRng testRng;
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

    void startGame(bool commander = false, bool automate = true)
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
                          .commanderRules = commander,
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
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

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

    Response::ResponseCode play(Server_Player *player, const char *fromZone, Server_Card *card)
    {
        GameCommand command;
        auto *move = command.MutableExtension(Command_MoveCard::ext);
        move->set_start_player_id(player->getPlayerId());
        move->set_start_zone(fromZone);
        move->set_target_player_id(player->getPlayerId());
        move->set_target_zone(ZoneNames::STACK);
        move->set_x(0);
        move->set_y(0);
        move->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        const auto response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        return player->cmdUndoResolve(cmd, rc, ges);
    }
};

/// Attacks player @p defender with the Swarm and resolves the attack trigger the declaration offers.
#define ATTACK_AND_RESOLVE(attacker, defenderId)                                                                       \
    do {                                                                                                               \
        Command_DeclareAttacker declare;                                                                               \
        declare.set_card_id((attacker)->getId());                                                                      \
        declare.set_defender_player_id(defenderId);                                                                    \
        declare.set_defender_card_id(-1);                                                                              \
        ResponseContainer rc(0);                                                                                       \
        GameEventStorage ges;                                                                                          \
        ASSERT_EQ(attackerPlayer->cmdDeclareAttacker(declare, rc, ges), Response::RespOk);                             \
        ges.sendToGame(game);                                                                                          \
        Command_ConfirmCombat confirm;                                                                                 \
        confirm.set_step(Command_ConfirmCombat::ATTACKERS);                                                            \
        GameEventStorage confirmGes;                                                                                   \
        ASSERT_EQ(attackerPlayer->cmdConfirmCombat(confirm, rc, confirmGes), Response::RespOk);                        \
        confirmGes.sendToGame(game);                                                                                   \
        Server_Card *offer = nullptr;                                                                                  \
        for (Server_Card * card : zone(attackerPlayer, ZoneNames::STACK)->getCards()) {                                \
            if (card->isOfferedTrigger()) {                                                                            \
                offer = card;                                                                                          \
            }                                                                                                          \
        }                                                                                                              \
        ASSERT_NE(offer, nullptr);                                                                                     \
        GameEventStorage resolveGes;                                                                                   \
        ASSERT_EQ(resolve(attackerPlayer, offer, resolveGes), Response::RespOk);                                       \
    } while (false)

TEST_F(XantidSwarmCastBanTest, TheDefendingPlayersCastsAreRefusedButTheAttackersAreNot)
{
    startGame();
    Server_Player *attackerPlayer = players[game->getActivePlayer()];
    Server_Player *defender = players[(game->getActivePlayer() + 1) % 3];
    Server_Player *bystander = players[(game->getActivePlayer() + 2) % 3];
    Server_Card *swarm = put(attackerPlayer, "Test Swarm");
    ASSERT_NE(swarm, nullptr);
    game->setActivePhase(5); // declare attackers
    ATTACK_AND_RESOLVE(swarm, defender->getPlayerId());

    Server_Card *defenderBear = put(defender, "Test Bear", ZoneNames::HAND);
    Server_Card *attackerBear = put(attackerPlayer, "Test Bear", ZoneNames::HAND);
    Server_Card *bystanderBear = put(bystander, "Test Bear", ZoneNames::HAND);
    ASSERT_NE(defenderBear, nullptr);
    ASSERT_NE(attackerBear, nullptr);
    ASSERT_NE(bystanderBear, nullptr);

    EXPECT_EQ(play(defender, ZoneNames::HAND, defenderBear), Response::RespOk); // a manual move is never blocked
    EXPECT_EQ(uis[defender->getPlayerId()]->castNotices, 1) << "the attacked player's cast is flagged as refused";
    Command_PayCost pay;
    pay.set_card_id(defenderBear->getId());
    GameEventStorage ges;
    ResponseContainer rc(0);
    EXPECT_EQ(defender->cmdPayCost(pay, rc, ges), Response::RespContextError);

    // The refusal notice goes to the whole table, so judge each later cast by the count it adds.
    const int noticesBefore = uis[attackerPlayer->getPlayerId()]->castNotices;
    EXPECT_EQ(play(attackerPlayer, ZoneNames::HAND, attackerBear), Response::RespOk);
    EXPECT_EQ(play(bystander, ZoneNames::HAND, bystanderBear), Response::RespOk);
    EXPECT_EQ(uis[attackerPlayer->getPlayerId()]->castNotices, noticesBefore)
        << "neither the attacker nor the bystander is refused";
}

TEST_F(XantidSwarmCastBanTest, NoBanBeforeTheSwarmAttacks)
{
    startGame();
    Server_Player *attackerPlayer = players[game->getActivePlayer()];
    Server_Player *defender = players[(game->getActivePlayer() + 1) % 3];
    Server_Card *defenderBear = put(defender, "Test Bear", ZoneNames::HAND);
    ASSERT_NE(defenderBear, nullptr);
    EXPECT_EQ(play(defender, ZoneNames::HAND, defenderBear), Response::RespOk);
    EXPECT_EQ(uis[defender->getPlayerId()]->castNotices, 0);
    EXPECT_NE(attackerPlayer, defender);
}

} // namespace
