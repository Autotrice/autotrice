/** @file mana_effect_rider_test.cpp
 *  @brief Magus Lucea Kane: AB$ Mana SubAbility copy rider: Magus Lucea Kane: AB$ Mana SubAbility copy rider
 *         Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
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
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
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
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"magus", "Name:Test Magus\nManaCost:1 G\nTypes:Creature Elf\nPT:1/1\n"
              "A:AB$ Mana | Cost$ T | Produced$ C | Amount$ 2 | SubAbility$ DBEffect\n"
              "SVar:DBEffect:DB$ Effect | Triggers$ CopyCast\n"
              "SVar:CopyCast:Mode$ SpellAbilityCast | ValidActivatingPlayer$ You | ValidSA$ Activated,Spell | "
              "OneOff$ True | Execute$ CopyIt | HasXManaCost$ True\n"
              "SVar:CopyIt:DB$ CopySpellAbility | Defined$ TriggeredSpellAbility | MayChooseTarget$ True\n"},
    {"xbolt", "Name:Test XBolt\nManaCost:X R\nTypes:Instant\n"
              "A:SP$ DealDamage | ValidTgts$ Any | NumDmg$ X\nSVar:X:Count$xPaid\n"},
    {"bolt", "Name:Test Bolt\nManaCost:R\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Any | NumDmg$ 3\n"},
    {"xrelic", "Name:Test XRelic\nManaCost:2\nTypes:Artifact\n"
               "A:AB$ GainLife | Cost$ X | LifeAmount$ 2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Magus", "Test XBolt", "Test XBolt", "Test Bolt", "Test XRelic"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 25; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ManaEffectRiderTest : public ::testing::Test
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

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        ResponseContainer rc(0);
        resolveFromUnder(player, cmd.card_id(), ges);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    Response::ResponseCode resolveCmd(Server_Player *player, Server_Card *card)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card->getId());
        return send(player, command);
    }

    Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        ResponseContainer rc(0);
        GameEventStorage ges;
        resolveFromUnder(player, command, ges);
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode moveToStack(Server_Player *player, Server_Card *card)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(card->getZone()->getName().toStdString());
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(ZoneNames::STACK);
        cmd->set_x(0);
        cmd->set_y(0);
        return send(player, command);
    }

    Response::ResponseCode tapForMana(Server_Player *player, Server_Card *card)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_TapForMana::ext);
        cmd->set_card_id(card->getId());
        cmd->set_ability_index(0);
        return send(player, command);
    }

    Response::ResponseCode activate(Server_Player *player, Server_Card *card)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_ActivateAbility::ext);
        cmd->set_card_id(card->getId());
        cmd->set_ability_index(0);
        return send(player, command);
    }

    static int pool(Server_Player *player, const QString &name)
    {
        for (const Server_Counter *c : player->getCounters()) {
            if (c->getName() == name) {
                return c->getCount();
            }
        }
        return -1;
    }

    static int life(Server_Player *player)
    {
        return player->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
    }

    static QList<Server_Card *> offers(Server_Player *player)
    {
        QList<Server_Card *> result;
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger() && !card->isOfferedAbility()) {
                result.append(card);
            }
        }
        return result;
    }

    static QList<Server_Card *> copiesOn(Server_Player *player)
    {
        QList<Server_Card *> result;
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->getDestroyOnZoneChange() && !card->isOfferedTrigger() && !card->isOfferedAbility()) {
                result.append(card);
            }
        }
        return result;
    }

    Server_Card *offeredAbility(Server_Player *player)
    {
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->isOfferedAbility()) {
                return card;
            }
        }
        return nullptr;
    }

    /// The Magus on the table, tapped for its mana.
    Server_Card *tapMagus()
    {
        Server_Card *magus = put(players[0], "Test Magus");
        EXPECT_NE(magus, nullptr);
        if (magus) {
            magus->setSummoningSick(false);
            EXPECT_EQ(tapForMana(players[0], magus), Response::RespOk);
        }
        return magus;
    }
};

TEST_F(ManaEffectRiderTest, TapAddsTheManaAndTheNextXSpellIsCopied)
{
    startGame();
    tapMagus();
    EXPECT_EQ(pool(players[0], "x"), 2);
    Server_Card *xbolt = put(players[0], "Test XBolt", ZoneNames::HAND);
    ASSERT_NE(xbolt, nullptr);
    ASSERT_EQ(moveToStack(players[0], xbolt), Response::RespOk);
    xbolt->setXPaid(3);
    ASSERT_EQ(offers(players[0]).size(), 1) << "the effect's trigger is offered when the X spell is cast";
    ASSERT_EQ(resolveCmd(players[0], offers(players[0]).first()), Response::RespOk);
    const QList<Server_Card *> copies = copiesOn(players[0]);
    ASSERT_EQ(copies.size(), 1);
    EXPECT_EQ(copies.first()->getName(), "Test XBolt");
    EXPECT_EQ(copies.first()->getXPaid(), 3) << "the copy has the same X";
}

TEST_F(ManaEffectRiderTest, OnlyTheNextXSpellIsCopied)
{
    startGame();
    tapMagus();
    Server_Card *first = put(players[0], "Test XBolt", ZoneNames::HAND);
    ASSERT_EQ(moveToStack(players[0], first), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0]).first()), Response::RespOk);
    Server_Card *second = put(players[0], "Test XBolt", ZoneNames::HAND);
    ASSERT_NE(second, nullptr);
    ASSERT_EQ(moveToStack(players[0], second), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "the effect was used up by the first X spell";
}

TEST_F(ManaEffectRiderTest, SpellWithoutXNeitherTriggersNorUsesTheEffectUp)
{
    startGame();
    tapMagus();
    Server_Card *bolt = put(players[0], "Test Bolt", ZoneNames::HAND);
    ASSERT_EQ(moveToStack(players[0], bolt), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty());
    Server_Card *xbolt = put(players[0], "Test XBolt", ZoneNames::HAND);
    ASSERT_EQ(moveToStack(players[0], xbolt), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 1) << "the plain spell left the effect for the next X spell";
}

TEST_F(ManaEffectRiderTest, OpponentsXSpellIsNotCopied)
{
    startGame();
    tapMagus();
    Server_Card *xbolt = put(players[1], "Test XBolt", ZoneNames::HAND);
    ASSERT_EQ(moveToStack(players[1], xbolt), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty());
    EXPECT_TRUE(offers(players[1]).isEmpty());
}

TEST_F(ManaEffectRiderTest, XAbilityIsCopied)
{
    startGame();
    Server_Card *relic = put(players[0], "Test XRelic");
    ASSERT_NE(relic, nullptr);
    tapMagus();
    ASSERT_EQ(activate(players[0], relic), Response::RespOk);
    ASSERT_NE(offeredAbility(players[0]), nullptr);
    ASSERT_EQ(offers(players[0]).size(), 1) << "an ability with {X} in its cost sets the effect off";
    ASSERT_EQ(resolveCmd(players[0], offers(players[0]).first()), Response::RespOk);
    const int before = life(players[0]);
    // Pick the ability and its copy first: resolving one moves it off the stack, so iterating the live zone list
    // while resolving skips or reads past cards.
    QList<Server_Card *> toResolve;
    for (Server_Card *card : zone(players[0], ZoneNames::STACK)->getCards()) {
        if (card->isOfferedAbility() || (card->getDestroyOnZoneChange() && !card->isOfferedTrigger())) {
            toResolve.append(card);
        }
    }
    ASSERT_EQ(toResolve.size(), 2) << "the ability and its copy";
    for (Server_Card *card : toResolve) {
        EXPECT_EQ(resolveCmd(players[0], card), Response::RespOk);
    }
    EXPECT_EQ(life(players[0]), before + 4) << "the ability and its copy each gain 2";
}

TEST_F(ManaEffectRiderTest, UndoingTheTapRemovesTheEffect)
{
    startGame();
    Server_Card *magus = tapMagus();
    ASSERT_NE(magus, nullptr);
    Command_UndoMana undo;
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdUndoMana(undo, rc, ges), Response::RespOk);
    EXPECT_EQ(pool(players[0], "x"), 0);
    Server_Card *xbolt = put(players[0], "Test XBolt", ZoneNames::HAND);
    ASSERT_EQ(moveToStack(players[0], xbolt), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "the undone tap left no effect behind";
}

TEST_F(ManaEffectRiderTest, AutomationOffLeavesItManual)
{
    startGame(false, false);
    Server_Card *magus = put(players[0], "Test Magus");
    ASSERT_NE(magus, nullptr);
    tapForMana(players[0], magus);
    Server_Card *xbolt = put(players[0], "Test XBolt", ZoneNames::HAND);
    ASSERT_EQ(moveToStack(players[0], xbolt), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty());
}

} // namespace
