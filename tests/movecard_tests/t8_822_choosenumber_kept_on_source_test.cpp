/** @file t8_822_choosenumber_kept_on_source_test.cpp
 *  @brief t8-822: a chain-ending ChooseNumber read by a characteristic-defining static (the Shapeshifter shape) is
 *         kept on the source permanent. Scripts are made-up cards in Forge syntax.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_pt_statics.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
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
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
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
    {"shape", "Name:Test Shape\nManaCost:6\nTypes:Artifact Creature Shapeshifter\nPT:*/7-*\n"
              "SVar:TrigNumber:DB$ ChooseNumber | Defined$ You | Min$ 0 | Max$ 7 | AILogic$ Min\n"
              "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigNumber | "
              "TriggerDescription$ x\n"
              "S:Mode$ Continuous | CharacteristicDefining$ True | SetPower$ X | SetToughness$ Y | Description$ x\n"
              "SVar:X:Count$ChosenNumber\nSVar:Y:Number$7/Minus.X\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 4; ++i) {
        deck.addCard("Test Shape", "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ShapeshifterTest : public ::testing::Test
{
protected:
    QuietRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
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
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    /// A card from the library or hand to @p to, outside any command (so nothing triggers off it).
    Server_Card *place(Server_Player *p, const QString &name, const char *to)
    {
        return put(p, name, to);
    }

    Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        ResponseContainer rc(0);
        GameEventStorage ges;
        const Response::ResponseCode code = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return code;
    }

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

    Response::ResponseCode resolveCmd(Server_Player *player, Server_Card *card)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card->getId());
        return send(player, command);
    }

    Response::ResponseCode answer(const QList<int> &picks)
    {
        const PendingResolve *pending = game->getPendingResolve();
        Command_PromptResponse response;
        response.set_prompt_id(pending->promptId);
        for (int pick : picks) {
            response.add_option(pick);
        }
        auto *responder = qobject_cast<Server_Player *>(game->getPlayers().value(pending->responderId));
        GameCommand command;
        command.MutableExtension(Command_PromptResponse::ext)->CopyFrom(response);
        return send(responder, command);
    }

    /// Answers a number prompt (PickAmounts) with @p amount for its one option.
    Response::ResponseCode answerAmount(int amount)
    {
        const PendingResolve *pending = game->getPendingResolve();
        Command_PromptResponse response;
        response.set_prompt_id(pending->promptId);
        response.add_amount(amount);
        auto *responder = qobject_cast<Server_Player *>(game->getPlayers().value(pending->responderId));
        GameCommand command;
        command.MutableExtension(Command_PromptResponse::ext)->CopyFrom(response);
        return send(responder, command);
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

    Response::ResponseCode cancelPrompt()
    {
        Command_PromptResponse response;
        response.set_prompt_id(game->getPendingResolve()->promptId);
        response.set_cancel(true);
        GameEventStorage ges;
        ResponseContainer rc(0);
        return players[0]->cmdPromptResponse(response, rc, ges);
    }

    Response::ResponseCode undo()
    {
        GameEventStorage ges;
        return undoResolve(players[0], ges);
    }

    /// Player 0 moves @p name from hand to the battlefield by hand, so the enters hook asks for the number.
    Server_Card *enter(const QString &name)
    {
        Server_Card *card = place(players[0], name, ZoneNames::HAND);
        EXPECT_EQ(moveCmd(players[0], card, ZoneNames::HAND, ZoneNames::TABLE), Response::RespOk);
        return zone(players[0], ZoneNames::TABLE)->getCard(card->getId());
    }

    /// @p player casts @p name (hand to stack); returns how many triggers player 0 is newly offered.
    int cast(Server_Player *player, const QString &name)
    {
        const int before = offers(players[0]).size();
        Server_Card *card = place(player, name, ZoneNames::HAND);
        EXPECT_EQ(moveCmd(player, card, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
        return offers(players[0]).size() - before;
    }
};
} // namespace

TEST_F(ShapeshifterTest, UpkeepChoiceReplacesTheEnteringOneAndUndoGivesItBack)
{
    startGame();
    Server_Card *shape = enter(QStringLiteral("Test Shape"));
    ASSERT_NE(shape, nullptr);
    // The entering choice of a face with a second ChooseNumber stays manual, so the number named on entering is set
    // by hand here, as the player would.
    shape->setChosenNumber(2, false);
    GameEventStorage first;
    recomputePtStatics(game, server.library, first);
    EXPECT_EQ(shape->getPT(), QStringLiteral("2/5"));

    game->setActivePlayer(players[0]->getPlayerId());
    game->setActivePhase(1); // upkeep
    const QList<Server_Card *> offered = offers(players[0]);
    ASSERT_EQ(offered.size(), 1) << "no upkeep trigger offered";
    ASSERT_EQ(resolveCmd(players[0], offered.first()), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(answer({5}), Response::RespOk);
    EXPECT_EQ(shape->getChosenNumber(), std::optional<int>(5));
    GameEventStorage second;
    recomputePtStatics(game, server.library, second);
    EXPECT_EQ(shape->getPT(), QStringLiteral("5/2"));

    ASSERT_EQ(undo(), Response::RespOk);
    EXPECT_EQ(shape->getChosenNumber(), std::optional<int>(2));
    GameEventStorage third;
    recomputePtStatics(game, server.library, third);
    EXPECT_EQ(shape->getPT(), QStringLiteral("2/5"));
}

TEST_F(ShapeshifterTest, ThePermanentLeavingBeforeTheTriggerResolvesKeepsNothing)
{
    startGame();
    Server_Card *shape = enter(QStringLiteral("Test Shape"));
    ASSERT_NE(shape, nullptr);
    // The entering choice of a face with a second ChooseNumber stays manual, so the number named on entering is set
    // by hand here, as the player would.
    shape->setChosenNumber(2, false);
    game->setActivePlayer(players[0]->getPlayerId());
    game->setActivePhase(1);
    const QList<Server_Card *> offered = offers(players[0]);
    ASSERT_EQ(offered.size(), 1) << "no upkeep trigger offered";
    ASSERT_EQ(moveCmd(players[0], shape, ZoneNames::TABLE, ZoneNames::GRAVE), Response::RespOk);
    const QList<Server_Card *> stillOffered = offers(players[0]);
    if (!stillOffered.isEmpty()) {
        resolveCmd(players[0], stillOffered.first()); // may be refused: the source is gone
    }
    EXPECT_EQ(game->getPendingResolve(), nullptr) << "nobody is asked for a number the source can't keep";
    for (const Server_Card *c : zone(players[0], ZoneNames::GRAVE)->getCards()) {
        EXPECT_FALSE(c->getChosenNumber().has_value());
    }
    for (const Server_Card *c : zone(players[0], ZoneNames::TABLE)->getCards()) {
        EXPECT_FALSE(c->getChosenNumber().has_value());
    }
}
