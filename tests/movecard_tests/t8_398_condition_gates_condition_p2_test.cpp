/** @file t8_398_condition_gates_condition_p2_test.cpp
 *  @brief Condition gates (part 2): the `Bargain` cast flag (asked of the caster, read by `Condition$ Bargain` and
 *         `Count$Bargained`) and `Condition$ Evolve` (the entering creature against the host).
 *         Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_prompt.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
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

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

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
    {"bargain", "Name:Test Bargain\nManaCost:1 B\nTypes:Sorcery\nK:Bargain\n"
                "A:SP$ GainLife | LifeAmount$ 1 | SubAbility$ DBBonus\n"
                "SVar:DBBonus:DB$ GainLife | LifeAmount$ 4 | Condition$ Bargain\n"},
    {"counted", "Name:Test Counted\nManaCost:1 B\nTypes:Sorcery\nK:Bargain\nA:SP$ GainLife | LifeAmount$ X\n"
                "SVar:X:Count$Bargained.5.2\n"},
    {"host", "Name:Test Host\nManaCost:1 G\nTypes:Creature Beast\nPT:2/2\n"
             "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Creature.YouCtrl+Other | "
             "Condition$ Evolve | TriggerZones$ Battlefield | Execute$ TrigPutCounter\n"
             "SVar:TrigPutCounter:DB$ PutCounter | CounterType$ P1P1\n"},
    {"big", "Name:Test Big\nManaCost:2 G\nTypes:Creature Bear\nPT:3/3\n"},
    {"small", "Name:Test Small\nManaCost:G\nTypes:Creature Mouse\nPT:1/1\n"},
    {"watcher", "Name:Test Watcher\nManaCost:G\nTypes:Creature Elf\nPT:1/1\n"
                "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Creature.YouCtrl+Other | "
                "TriggerZones$ Battlefield | Execute$ TrigGainLife\n"
                "SVar:TrigGainLife:DB$ GainLife | LifeAmount$ 1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 30; ++i) {
        deck.addCard(i % 5 == 0   ? "Test Bargain"
                     : i % 5 == 1 ? "Test Host"
                     : i % 5 == 2 ? "Test Big"
                     : i % 5 == 3 ? "Test Counted"
                                  : "Test Watcher",
                     "main");
        if (i % 2 == 0) {
            deck.addCard("Test Small", "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

class T8_398ConditionGatesTest : public ::testing::Test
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

    Server_Card *put(Server_Player *player, const QString &name, const char *to = ZoneNames::TABLE)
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
                    ges.sendToGame(game);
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
        ResponseContainer rc(0);
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    /// A real `Command_MoveCard` from @p from to @p to, so the move's events offer the triggers they cause.
    Response::ResponseCode moveCmd(Server_Player *player, Server_Card *card, const char *from, const char *to)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(from);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(to);
        cmd->set_x(0);
        cmd->set_y(0);
        return send(player, command);
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    /// Answers the open "Was the ... cost paid?" prompt with option @p index; negative cancels it.
    void answer(Server_Player *player, int index)
    {
        const PendingResolve *prompt = game->getPendingResolve();
        ASSERT_NE(prompt, nullptr);
        Command_PromptResponse cmd;
        cmd.set_prompt_id(prompt->promptId);
        if (index < 0) {
            cmd.set_cancel(true);
        } else {
            cmd.add_option(index);
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->cmdPromptResponse(cmd, rc, ges), Response::RespOk);
    }

    /// The offer a card's trigger put on its controller's stack, or nullptr.
    static Server_Card *offerFrom(Server_Player *player, const Server_Card *source)
    {
        for (Server_Card *offer : zone(player, ZoneNames::STACK)->getCards()) {
            if (offer->isOfferedTrigger() && offer->getOfferedTriggerSource() == source) {
                return offer;
            }
        }
        return nullptr;
    }

    static int offerCount(Server_Player *player, const Server_Card *source)
    {
        int n = 0;
        for (Server_Card *offer : zone(player, ZoneNames::STACK)->getCards()) {
            n += offer->isOfferedTrigger() && offer->getOfferedTriggerSource() == source ? 1 : 0;
        }
        return n;
    }

    static int countersOf(const Server_Card *card, const char *type)
    {
        const int id = card->counterIdForType(QString::fromLatin1(type));
        return id >= 0 ? card->getCounter(id) : 0;
    }
};

int lifeOf(Server_Player *player)
{
    return player->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
}

TEST_F(T8_398ConditionGatesTest, BargainIsAskedAndGatesTheLink)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *spell = put(p, "Test Bargain", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr); // "Was the bargain cost paid?"
    EXPECT_EQ(lifeOf(p), 40);                      // nothing happens before the answer
    answer(p, 0);                                  // paid: the gated link runs too
    EXPECT_EQ(lifeOf(p), 45);
    ASSERT_EQ(undoResolve(p), Response::RespOk);
    EXPECT_EQ(lifeOf(p), 40);
    EXPECT_TRUE(zone(p, ZoneNames::STACK)->getCards().contains(spell));

    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    answer(p, 1); // not paid: only the ungated link runs
    EXPECT_EQ(lifeOf(p), 41);
}

TEST_F(T8_398ConditionGatesTest, BargainedCountReadsTheAnswer)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *spell = put(p, "Test Counted", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    answer(p, 0); // paid: Count$Bargained.5.2 is 5
    EXPECT_EQ(lifeOf(p), 45);
    ASSERT_EQ(undoResolve(p), Response::RespOk);
    EXPECT_EQ(lifeOf(p), 40);
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    answer(p, 1); // not paid: 2
    EXPECT_EQ(lifeOf(p), 42);
}

TEST_F(T8_398ConditionGatesTest, EvolveOffersOnlyForABiggerCreature)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *watcher = put(p, "Test Watcher");
    ASSERT_NE(watcher, nullptr);
    ASSERT_EQ(moveCmd(p, put(p, "Test Small", ZoneNames::HAND), ZoneNames::HAND, ZoneNames::TABLE), Response::RespOk);
    EXPECT_EQ(offerCount(p, watcher), 1) << "a plain enters trigger fires";
    Server_Card *host = put(p, "Test Host");
    ASSERT_NE(host, nullptr);
    // 1/1: no greater power or toughness.
    ASSERT_EQ(moveCmd(p, put(p, "Test Small", ZoneNames::HAND), ZoneNames::HAND, ZoneNames::TABLE), Response::RespOk);
    EXPECT_EQ(offerCount(p, host), 0);
    // 3/3: greater power and toughness.
    ASSERT_EQ(moveCmd(p, put(p, "Test Big", ZoneNames::HAND), ZoneNames::HAND, ZoneNames::TABLE), Response::RespOk);
    ASSERT_EQ(offerCount(p, host), 1);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, offerFrom(p, host), ges), Response::RespOk);
    EXPECT_EQ(countersOf(host, "P1P1"), 1);
}

} // namespace
