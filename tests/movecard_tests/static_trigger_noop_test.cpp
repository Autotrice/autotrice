/** @file static_trigger_noop_test.cpp
 *  @brief W22-5 slice 1: a `Static$ True` "forget the card that left exile" trigger is a no-op. A card carrying it
 *         plays as it does without it: no offer, the exile record still ends the return, and undo is one unit.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_effect_statics.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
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
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"jailer",
     "Name:Test Jailer\nManaCost:1 W\nTypes:Creature Human\nPT:2/2\n"
     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigExile\n"
     "SVar:TrigExile:DB$ ChangeZone | Origin$ Battlefield | Destination$ Exile | ValidTgts$ Creature.OppCtrl\n"
     "T:Mode$ ChangesZone | Origin$ Exile | Destination$ Any | Static$ True | "
     "ValidCard$ Card.IsRemembered+ExiledWithSource | Execute$ DBForget\n"
     "SVar:DBForget:DB$ Bookkeeping | ForgetObjects$ TriggeredCard\n"
     "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Any | ValidCard$ Card.Self | Execute$ TrigReturn\n"
     "SVar:TrigReturn:DB$ ChangeZone | Defined$ ExiledWith | Origin$ Exile | Destination$ Battlefield\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 4; ++i) {
        deck.addCard("Test Jailer", "main");
            }
    for (int i = 0; i < 34; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class StaticTriggerNoopTest : public ::testing::Test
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
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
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

    void startGame()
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
                          .automateCardEffects = true};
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
    }

    /// Moves the first card called @p name from the library to @p zone.
    static Server_Card *put(Server_Player *player, const QString &name, const char *zone)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *to = player->getZones().value(zone);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, to, 0, 0), Response::RespOk);
                return to->getCards().last();
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, const Server_Card *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(target->getZone()->getName().toStdString());
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    /// Casts @p spell at @p target: puts it on the stack with an arrow and resolves it.
    Response::ResponseCode castAt(Server_Player *caster, const QString &spell, Server_Card *target)
    {
        Server_Card *onStack = put(caster, spell, ZoneNames::STACK);
        (void)arrow(caster, onStack, target); // an arrow to a face-down card is refused: the resolve then has no target
        return resolve(caster, onStack);
    }

    /// Enters a card from hand onto the battlefield by a move, as a client would, and returns it.
    Server_Card *enter(Server_Player *player, const QString &name)
    {
        Server_Card *card = put(player, name, ZoneNames::HAND);
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(ZoneNames::HAND);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        cmd->set_x(0);
        cmd->set_y(0);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
        return player->getZones().value(ZoneNames::TABLE)->getCard(card->getId());
    }

    static Server_Card *offerOn(Server_Player *player)
    {
        for (Server_Card *card : player->getZones().value(ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                return card;
            }
        }
        return nullptr;
    }

    /// Enters a Jailer and resolves its exile at @p target. Returns the Jailer.
    Server_Card *jail(Server_Card *target)
    {
        Server_Card *jailer = enter(players[0], "Test Jailer");
        Server_Card *offer = offerOn(players[0]);
        EXPECT_NE(offer, nullptr);
        if (!offer) {
            return jailer;
        }
        EXPECT_EQ(arrow(players[0], offer, target), Response::RespOk);
        EXPECT_EQ(resolve(players[0], offer), Response::RespOk);
        return jailer;
    }

    static void die(Server_Player *player, const Server_Card *card)
    {
        GameCommand command;
        auto *move = command.MutableExtension(Command_MoveCard::ext);
        move->set_start_player_id(player->getPlayerId());
        move->set_start_zone(ZoneNames::TABLE);
        move->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        move->set_target_player_id(player->getPlayerId());
        move->set_target_zone(ZoneNames::GRAVE);
        move->set_x(0);
        move->set_y(0);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
    }

    int count(int player, const char *zone) const
    {
        return players[player]->getZones().value(zone)->getCards().size();
    }
};



} // namespace

TEST_F(StaticTriggerNoopTest, TheCardIsSupportedWithTheForgetLineIgnored)
{
    rules::CardScript script = rules::CardScript::parse(QString::fromUtf8(kScripts[1][1]));
    const rules::FaceSupport support = rules::checkSupport(script.faces[0]);
    for (const auto &ability : support.abilities) {
        EXPECT_TRUE(ability.supported) << ability.source.toStdString() << ": "
                                       << ability.reasons.join(", ").toStdString();
    }
}

TEST_F(StaticTriggerNoopTest, NoOfferIsMade)
{
    startGame();
    jail(put(players[1], "Test Bear", ZoneNames::TABLE));
    ASSERT_EQ(count(1, ZoneNames::EXILE), 1);
    Server_Card *bear = players[1]->getZones().value(ZoneNames::EXILE)->getCards().first();
    // The exiled card leaves exile by a command, as a client would send it: the static line makes no offer.
    GameCommand command;
    auto *move = command.MutableExtension(Command_MoveCard::ext);
    move->set_start_player_id(players[1]->getPlayerId());
    move->set_start_zone(ZoneNames::EXILE);
    move->mutable_cards_to_move()->add_card()->set_card_id(bear->getId());
    move->set_target_player_id(players[1]->getPlayerId());
    move->set_target_zone(ZoneNames::HAND);
    move->set_x(0);
    move->set_y(0);
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[1]->processGameCommand(command, rc, ges), Response::RespOk);
    EXPECT_EQ(count(1, ZoneNames::EXILE), 0);
    EXPECT_EQ(offerOn(players[0]), nullptr);
    EXPECT_EQ(offerOn(players[1]), nullptr);
    EXPECT_EQ(offerOn(players[2]), nullptr);
}

TEST_F(StaticTriggerNoopTest, ForgottenCardIsNotReturnedAfterLeavingExile)
{
    startGame();
    Server_Card *jailer = jail(put(players[1], "Test Bear", ZoneNames::TABLE));
    Server_CardZone *exile = players[1]->getZones().value(ZoneNames::EXILE);
    ASSERT_EQ(exile->getCards().size(), 1);
    CardToMove move;
    move.set_card_id(exile->getCards().first()->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[1]->moveCard(ges, exile, {&move}, players[1]->getZones().value(ZoneNames::HAND), 0, 0),
              Response::RespOk);
    const int handBefore = count(1, ZoneNames::HAND);
    // The source then leaves: the card is no longer in exile, so there is nothing to return.
    die(players[0], jailer);
    Server_Card *offer = offerOn(players[0]);
    if (offer) {
        (void)resolve(players[0], offer);
    }
    EXPECT_EQ(count(1, ZoneNames::TABLE), 0);
    EXPECT_EQ(count(1, ZoneNames::HAND), handBefore);
}

TEST_F(StaticTriggerNoopTest, TheCardStillReturnsWhenTheSourceLeavesAndThatUndoesAsOneUnit)
{
    startGame();
    Server_Card *jailer = jail(put(players[1], "Test Bear", ZoneNames::TABLE));
    ASSERT_EQ(count(1, ZoneNames::EXILE), 1);
    die(players[0], jailer);
    Server_Card *offer = offerOn(players[0]);
    ASSERT_NE(offer, nullptr);
    ASSERT_EQ(resolve(players[0], offer), Response::RespOk);
    EXPECT_EQ(count(1, ZoneNames::EXILE), 0);
    EXPECT_EQ(count(1, ZoneNames::TABLE), 1);
    EXPECT_EQ(offerOn(players[0]), nullptr);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(1, ZoneNames::EXILE), 1);
    EXPECT_EQ(count(1, ZoneNames::TABLE), 0);
}

TEST_F(StaticTriggerNoopTest, UndoOfTheExileIsOneUnitWithTheForgetLinePresent)
{
    startGame();
    jail(put(players[1], "Test Bear", ZoneNames::TABLE));
    ASSERT_EQ(count(1, ZoneNames::EXILE), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(1, ZoneNames::EXILE), 0);
    EXPECT_EQ(count(1, ZoneNames::TABLE), 1);
    EXPECT_EQ(game->getEffectStatics().size(), 0);
}
