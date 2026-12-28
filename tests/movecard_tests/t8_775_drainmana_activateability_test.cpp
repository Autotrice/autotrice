/** @file t8_775_drainmana_activateability_test.cpp
 *  @brief t8-775: ActivateAbility (`Type$ Land | ManaAbility$ True`) taps each of the target's lands for mana, and
 *         `DrainMana$ True` hands what they lost to the caster (Drain Power). One undo reverses all of it. Made-up
 *         scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_mana.h"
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
#include <libcockatrice/protocol/pb/command_inc_counter.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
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
    {"forest", "Name:Forest\nManaCost:no cost\nTypes:Basic Land Forest\n"},
    {"mountain", "Name:Mountain\nManaCost:no cost\nTypes:Basic Land Mountain\n"},
    {"drain", "Name:Test Drain\nManaCost:U U\nTypes:Sorcery\n"
              "A:SP$ ActivateAbility | ValidTgts$ Player | Type$ Land | ManaAbility$ True | SubAbility$ DBDrain\n"
              "SVar:DBDrain:DB$ DrainMana | Defined$ Targeted | DrainMana$ True\n"},
    // Only the first link of Drain Power's shape: the lands tap, the mana stays.
    {"tapall", "Name:Test Tap All\nManaCost:U\nTypes:Sorcery\n"
               "A:SP$ ActivateAbility | ValidTgts$ Player | Type$ Land | ManaAbility$ True\n"},
    {"plain", "Name:Test Plain Drain\nManaCost:U\nTypes:Sorcery\n"
              "A:SP$ DrainMana | Defined$ Targeted | ValidTgts$ Player | DrainMana$ True\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Drain", "Test Tap All", "Test Plain Drain"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 4; ++i) {
        deck.addCard("Forest", "main");
        deck.addCard("Mountain", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T8775DrainManaActivateAbilityTest : public ::testing::Test
{
protected:
    QuietRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};
    ResponseContainer rc{0};
    QString lastNotice; ///< the refusal reason of the last resolve, for a failing assertion's message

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

    void startGame(bool automate = true)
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
                          .commanderRules = false,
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

    /// Moves the first card called @p name from the hand or library to @p to (a zone name) outside any command.
    static Server_Card *place(Server_Player *player, const QString &name, const char *to)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int index = 0; index < cards.size(); ++index) {
                if (cards[index]->getName() != name || from == to) {
                    continue;
                }
                const QList<Server_Card *> before = zone(player, to)->getCards();
                CardToMove move;
                move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? index : cards[index]->getId());
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0), Response::RespOk);
                for (Server_Card *moved : zone(player, to)->getCards()) {
                    if (!before.contains(moved)) {
                        return moved;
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
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode
    moveCmd(Server_Player *player, const QList<Server_Card *> &cards, const char *from, const char *to)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(from);
        for (const Server_Card *card : cards) {
            cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        }
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(to);
        cmd->set_x(0);
        cmd->set_y(0);
        return send(player, command);
    }

    Response::ResponseCode arrowTo(Server_Player *from, Server_Card *source, Server_Player *to)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_CreateArrow::ext);
        cmd->set_start_player_id(from->getPlayerId());
        cmd->set_start_zone(ZoneNames::STACK);
        cmd->set_start_card_id(source->getId());
        cmd->set_target_player_id(to->getPlayerId());
        return send(from, command);
    }

    Response::ResponseCode resolveCmd(Server_Player *player, Server_Card *card)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_ResolveCard::ext);
        cmd->set_card_id(card->getId());
        GameEventStorage ges;
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        lastNotice.clear();
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                lastNotice = QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
            }
        }
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode undoCmd(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_UndoResolve::ext);
        return send(player, command);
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

    Response::ResponseCode incCounter(Server_Player *player, const QString &name, int delta)
    {
        for (const Server_Counter *c : player->getCounters()) {
            if (c->getName() == name) {
                GameCommand command;
                auto *cmd = command.MutableExtension(Command_IncCounter::ext);
                cmd->set_counter_id(c->getId());
                cmd->set_delta(delta);
                return send(player, command);
            }
        }
        ADD_FAILURE() << "no counter " << name.toStdString();
        return Response::RespNameNotFound;
    }

    static int pool(Server_Player *player, const QString &counterName)
    {
        for (const Server_Counter *c : player->getCounters()) {
            if (c->getName() == counterName) {
                return c->getCount();
            }
        }
        return 0;
    }

    static int totalPool(Server_Player *player)
    {
        int sum = 0;
        for (const char *name : {"w", "u", "b", "r", "g", "x"}) {
            sum += pool(player, QString::fromLatin1(name));
        }
        return sum;
    }

    static int counters(const Server_Card *card)
    {
        return card->getCounters().value(const_cast<Server_Card *>(card)->counterIdForType(QStringLiteral("P1P1")), 0);
    }

    static int life(Server_Player *player)
    {
        return player->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
    }
};

/// Casts @p name from players[0]'s hand at players[1] and resolves it.
#define CAST_AT_P1(name, card)                                                                                         \
    Server_Card *card = place(players[0], name, ZoneNames::HAND);                                                      \
    ASSERT_NE(card, nullptr);                                                                                          \
    ASSERT_EQ(moveCmd(players[0], {card}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);                       \
    ASSERT_EQ(arrowTo(players[0], card, players[1]), Response::RespOk)

/// Drain Power: the target's lands tap, the mana they made is lost, and the caster adds it.
TEST_F(T8775DrainManaActivateAbilityTest, DrainPowerMovesTheTargetsLandManaToTheCaster)
{
    startGame();
    Server_Card *forest = place(players[1], "Forest", ZoneNames::TABLE);
    Server_Card *mountain = place(players[1], "Mountain", ZoneNames::TABLE);
    ASSERT_NE(forest, nullptr);
    ASSERT_NE(mountain, nullptr);
    ASSERT_EQ(incCounter(players[1], "w", 1), Response::RespOk); // already floating: lost too
    CAST_AT_P1("Test Drain", spell);
    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk) << lastNotice.toStdString();
    EXPECT_TRUE(forest->getTapped());
    EXPECT_TRUE(mountain->getTapped());
    EXPECT_EQ(totalPool(players[1]), 0);
    EXPECT_EQ(pool(players[0], "g"), 1);
    EXPECT_EQ(pool(players[0], "r"), 1);
    EXPECT_EQ(pool(players[0], "w"), 1);
}

/// One undo untaps the lands, takes the mana from the caster and gives it back to the target.
TEST_F(T8775DrainManaActivateAbilityTest, OneUndoRestoresLandsAndBothPools)
{
    startGame();
    Server_Card *forest = place(players[1], "Forest", ZoneNames::TABLE);
    ASSERT_NE(forest, nullptr);
    ASSERT_EQ(incCounter(players[1], "w", 1), Response::RespOk);
    CAST_AT_P1("Test Drain", spell);
    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk) << lastNotice.toStdString();
    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    EXPECT_FALSE(forest->getTapped());
    EXPECT_EQ(totalPool(players[0]), 0);
    EXPECT_EQ(pool(players[1], "w"), 1);
    EXPECT_EQ(pool(players[1], "g"), 0);
}

/// The ActivateAbility link alone leaves the mana floating in the target's pool.
TEST_F(T8775DrainManaActivateAbilityTest, ActivateAloneLeavesTheManaWithTheTarget)
{
    startGame();
    Server_Card *forest = place(players[1], "Forest", ZoneNames::TABLE);
    ASSERT_NE(forest, nullptr);
    CAST_AT_P1("Test Tap All", spell);
    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk) << lastNotice.toStdString();
    EXPECT_TRUE(forest->getTapped());
    EXPECT_EQ(pool(players[1], "g"), 1);
    EXPECT_EQ(totalPool(players[0]), 0);
}

/// An already tapped land is not activated.
TEST_F(T8775DrainManaActivateAbilityTest, TappedLandsMakeNothing)
{
    startGame();
    Server_Card *forest = place(players[1], "Forest", ZoneNames::TABLE);
    ASSERT_NE(forest, nullptr);
    forest->setTapped(true);
    CAST_AT_P1("Test Drain", spell);
    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk) << lastNotice.toStdString();
    EXPECT_EQ(totalPool(players[0]), 0);
}

/// DrainMana$ True alone: the target's floating mana becomes the caster's.
TEST_F(T8775DrainManaActivateAbilityTest, DrainManaTrueGivesTheCasterTheMana)
{
    startGame();
    ASSERT_EQ(incCounter(players[1], "u", 2), Response::RespOk);
    CAST_AT_P1("Test Plain Drain", spell);
    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk) << lastNotice.toStdString();
    EXPECT_EQ(totalPool(players[1]), 0);
    EXPECT_EQ(pool(players[0], "u"), 2);
    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    EXPECT_EQ(pool(players[1], "u"), 2);
    EXPECT_EQ(totalPool(players[0]), 0);
}

/// Drain Power aimed at its own caster: the mana is lost and added right back, so the pool is unchanged.
TEST_F(T8775DrainManaActivateAbilityTest, DrainingYourselfKeepsYourPool)
{
    startGame();
    ASSERT_EQ(incCounter(players[0], "u", 2), Response::RespOk);
    Server_Card *spell = place(players[0], "Test Plain Drain", ZoneNames::HAND);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(moveCmd(players[0], {spell}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowTo(players[0], spell, players[0]), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk) << lastNotice.toStdString();
    EXPECT_EQ(pool(players[0], "u"), 2);
}

/// Mana the standalone ActivateAbility made and the target then spent can't be taken back: undo is refused before
/// anything changes, so the lands stay tapped and the spell stays resolved.
TEST_F(T8775DrainManaActivateAbilityTest, UndoIsRefusedWholeWhenTheActivatedManaWasSpent)
{
    startGame();
    Server_Card *forest = place(players[1], "Forest", ZoneNames::TABLE);
    ASSERT_NE(forest, nullptr);
    CAST_AT_P1("Test Tap All", spell);
    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk) << lastNotice.toStdString();
    ASSERT_EQ(pool(players[1], "g"), 1);
    ASSERT_EQ(incCounter(players[1], "g", -1), Response::RespOk);
    undoCmd(players[0]);
    EXPECT_TRUE(forest->getTapped());
    EXPECT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 0);
}

/// Two lands tapped by one resolve: spending one of their mana makes the whole undo refused, not just the second tap.
TEST_F(T8775DrainManaActivateAbilityTest, UndoIsRefusedWhenOnlyOneOfTwoTapsIsStillInThePool)
{
    startGame();
    Server_Card *forest1 = place(players[1], "Forest", ZoneNames::TABLE);
    Server_Card *forest2 = place(players[1], "Forest", ZoneNames::TABLE);
    ASSERT_NE(forest1, nullptr);
    ASSERT_NE(forest2, nullptr);
    CAST_AT_P1("Test Tap All", spell);
    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk) << lastNotice.toStdString();
    ASSERT_EQ(pool(players[1], "g"), 2);
    ASSERT_EQ(incCounter(players[1], "g", -1), Response::RespOk);
    undoCmd(players[0]);
    EXPECT_TRUE(forest1->getTapped());
    EXPECT_TRUE(forest2->getTapped());
    EXPECT_EQ(pool(players[1], "g"), 1);
    EXPECT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 0);
}

} // namespace
