/** @file t8_969_power_surge_live_test.cpp
 *  @brief T8-969: Power Surge counts the untapped lands its victim controlled as their turn began (before untap).
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_gap_recorder.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_roll_die.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

class FixedSeqRng : public RNG_Abstract
{
public:
    unsigned int nextRoll = 1;
    unsigned int rand(int min, int max) override
    {
        if (nextRoll < static_cast<unsigned int>(min)) {
            return static_cast<unsigned int>(min);
        }
        if (nextRoll > static_cast<unsigned int>(max)) {
            return static_cast<unsigned int>(max);
        }
        return nextRoll;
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
    {"power_surge",
     "Name:Power Surge\n"
     "ManaCost:R R\n"
     "Types:Enchantment\n"
     "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ Player | TriggerZones$ Battlefield | Execute$ TrigDamage | "
     "TriggerDescription$ At the beginning of each player's upkeep, CARDNAME deals X damage to that player, where X is "
     "the number of untapped lands they controlled at the beginning of this turn.\n"
     "SVar:TrigDamage:DB$ DealDamage | Defined$ TriggeredPlayer | NumDmg$ X\n"
     "SVar:X:TriggeredPlayer$NumPowerSurgeLands\n"
     "S:Mode$ Continuous | Affected$ Land | AddSVar$ AITap\n"
     "SVar:AITap:SVar:AITapDown:True\n"
     "AI:RemoveDeck:Random\n"
     "Oracle:At the beginning of each player's upkeep, Power Surge deals X damage to that player, where X is the "
     "number of untapped lands they controlled at the beginning of this turn.\n"},
    {"plains", "Name:Plains\nManaCost:no cost\nTypes:Basic Land Plains\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
};
std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Power Surge", "main");
    for (int i = 0; i < 12; ++i) {
        deck.addCard("Plains", "main");
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class PowerSurgeTest : public ::testing::Test
{
protected:
    FixedSeqRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};
    ResponseContainer rc{0};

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

    Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        GameEventStorage ges;
        passAsJudge(command, ges);
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode phaseCmd(Server_Player *player, int phase)
    {
        GameCommand command;
        command.MutableExtension(Command_SetActivePhase::ext)->set_phase(phase);
        return send(player, command);
    }

    Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card ? card->getId() : 12345);
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        GameCommand command;
        command.MutableExtension(Command_UndoResolve::ext);
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode arrowCmd(Server_Player *from,
                                    Server_Card *source,
                                    Server_Player *to,
                                    Server_Card *target,
                                    const char *targetZone = ZoneNames::TABLE)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_CreateArrow::ext);
        cmd->set_start_player_id(from->getPlayerId());
        cmd->set_start_zone(ZoneNames::STACK);
        cmd->set_start_card_id(source->getId());
        cmd->set_target_player_id(to->getPlayerId());
        cmd->set_target_zone(targetZone);
        cmd->set_target_card_id(target->getId());
        return send(from, command);
    }

    void answerPrompt(Server_Player *player, int option)
    {
        const PendingResolve *pending = game->getPendingResolve();
        ASSERT_NE(pending, nullptr);
        EXPECT_EQ(pending->responderId, player->getPlayerId());
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_PromptResponse::ext);
        cmd->set_prompt_id(pending->promptId);
        cmd->add_option(option);
        ASSERT_EQ(send(player, command), Response::RespOk);
    }

    static QList<Server_Card *> offers(Server_Player *player)
    {
        QList<Server_Card *> result;
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                result.append(card);
            }
        }
        return result;
    }

    static int ageOf(const Server_Card *card)
    {
        const int id = card->counterIdForType(QStringLiteral("AGE"));
        return id >= 0 ? card->getCounter(id) : 0;
    }

    static void floatMana(Server_Player *player, QChar letter, int amount)
    {
        const int id = ManaTapper::counterIdFor(player, letter);
        ASSERT_GE(id, 0);
        EXPECT_TRUE(player->getCounters().value(id)->setCount(amount));
    }

    static int pool(Server_Player *player, QChar letter)
    {
        return player->getCounters().value(ManaTapper::counterIdFor(player, letter))->getCount();
    }

    int life(Server_Player *p) const
    {
        return p->getCounters().value(0)->getCount();
    }
    void nextTurn(Server_Player *p)
    {
        EXPECT_EQ(phaseCmd(p, 10), Response::RespOk);
        GameCommand next;
        next.MutableExtension(Command_NextTurn::ext);
        EXPECT_EQ(send(p, next), Response::RespOk);
    }
    // Resolves whatever is on the stack for the active player.
    void resolveStack(Server_Player *p)
    {
        for (int guard = 0; guard < 5; ++guard) {
            const QList<Server_Card *> cards = zone(p, ZoneNames::STACK)->getCards();
            if (cards.isEmpty()) {
                const QList<Server_Card *> other = zone(players[0], ZoneNames::STACK)->getCards();
                if (other.isEmpty()) {
                    return;
                }
                GameEventStorage ges;
                resolve(players[0], other.first(), ges);
                continue;
            }
            GameEventStorage ges;
            resolve(p, cards.first(), ges);
        }
    }
    // Player 1 has 3 untapped and 2 tapped lands; Power Surge belongs to player 0.
    std::vector<Server_Card *> setup()
    {
        startGame();
        put(players[0], "Power Surge");
        std::vector<Server_Card *> lands;
        for (int i = 0; i < 5; ++i) {
            lands.push_back(put(players[1], "Plains"));
        }
        lands[3]->setTapped(true);
        lands[4]->setTapped(true);
        return lands;
    }
};

TEST_F(PowerSurgeTest, CountsLandsUntappedBeforeTheUntapStep)
{
    setup();
    const int before = life(players[1]);
    nextTurn(players[0]);
    ASSERT_EQ(game->getActivePlayer(), players[1]->getPlayerId());
    EXPECT_EQ(game->getTurnHistory()->untappedLandsAtTurnStart.value(players[1]->getPlayerId()), 3);
    resolveStack(players[1]);
    EXPECT_EQ(life(players[1]), before - 3);
}

TEST_F(PowerSurgeTest, PhasedOutLandsAreNotCounted)
{
    auto lands = setup();
    lands[0]->setPhasedOut(true);
    nextTurn(players[0]);
    EXPECT_EQ(game->getTurnHistory()->untappedLandsAtTurnStart.value(players[1]->getPlayerId()), 2);
}

TEST_F(PowerSurgeTest, NonLandPermanentsAreNotCounted)
{
    setup();
    put(players[1], "Test Bear");
    nextTurn(players[0]);
    EXPECT_EQ(game->getTurnHistory()->untappedLandsAtTurnStart.value(players[1]->getPlayerId()), 3);
}

} // namespace
