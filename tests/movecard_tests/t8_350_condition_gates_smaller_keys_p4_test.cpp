/** @file t8_350_condition_gates_smaller_keys_p4_test.cpp
 *  @brief T8-350 condition gates, smaller keys (part 4): Dragon Whelp's `ConditionActivationLimit$ GE4` on an
 *         EndOfTurn link counts this turn's activations of an ability that has no ActivationLimit$. Made-up cards.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_arrow.h"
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
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/change_targets.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is referenced by the server_remote library; each movecard test provides one definition.
RNG_Abstract *rng = nullptr;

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

/// A server with a card script library, as Servatrice has when game/forge_cardsfolder is set.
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
    {"whelp", "Name:Test Whelp\nManaCost:2 R R\nTypes:Creature Dragon\nPT:2/3\n"
              "A:AB$ Pump | Cost$ 0 | Defined$ Self | NumAtt$ +1 | SubAbility$ DBDelay\n"
              "SVar:DBDelay:DB$ EndOfTurn | Defined$ Self | AtEOT$ Sacrifice | ConditionActivationLimit$ GE4\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 4; ++i) {
        deck.addCard("Test Whelp", "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ConditionGatesSmallerKeysP4Test : public ::testing::Test
{
protected:
    LowestRng testRng;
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
        ASSERT_EQ(game->getActivePlayer(), players[0]->getPlayerId());
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from the library or hand to @p to (a zone name) outside any command.
    static Server_Card *place(Server_Player *player, const QString &name, const char *to)
    {
        for (const char *from : {ZoneNames::DECK, ZoneNames::HAND}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int index = 0; index < cards.size(); ++index) {
                if (cards[index]->getName() != name || from == to) {
                    continue;
                }
                const QList<Server_Card *> before = zone(player, to)->getCards();
                CardToMove move;
                move.set_card_id(index); // hidden zones address a card by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0), Response::RespOk);
                for (Server_Card *card : zone(player, to)->getCards()) {
                    if (!before.contains(card)) {
                        return card;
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

    Response::ResponseCode activateCmd(Server_Player *player, Server_Card *card, int index = 0)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_ActivateAbility::ext);
        cmd->set_card_id(card->getId());
        cmd->set_ability_index(index);
        return send(player, command);
    }

    Response::ResponseCode resolveCmd(Server_Player *player, Server_Card *card)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_ResolveCard::ext);
        cmd->set_card_id(card->getId());
        return send(player, command);
    }

    Response::ResponseCode arrowTo(Server_Player *from, Server_Card *source, Server_Player *to, Server_Card *target)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_CreateArrow::ext);
        cmd->set_start_player_id(from->getPlayerId());
        cmd->set_start_zone(ZoneNames::STACK);
        cmd->set_start_card_id(source->getId());
        cmd->set_target_player_id(to->getPlayerId());
        if (target) {
            cmd->set_target_zone(target->getZone()->getName().toStdString());
            cmd->set_target_card_id(target->getId());
        }
        return send(from, command);
    }

    static QList<Server_Arrow *> arrowsFrom(Server_Player *player, const Server_Card *card)
    {
        QList<Server_Arrow *> result;
        for (Server_Arrow *arrow : player->getArrows()) {
            if (arrow->getStartCard() == card) {
                result.append(arrow);
            }
        }
        return result;
    }

    /// The offered ability token of @p card on @p player's stack, or null.
    static Server_Card *offeredAbility(Server_Player *player)
    {
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->isOfferedAbility()) {
                return card;
            }
        }
        return nullptr;
    }

    /// Answers the open prompt with the option naming @p card on the battlefield (its first option), or with nothing
    /// when @p card is null.
    void answerPrompt(Server_Card *card)
    {
        ASSERT_NE(game->getPendingResolve(), nullptr);
        Command_PromptResponse answer;
        answer.set_prompt_id(game->getPendingResolve()->promptId);
        if (card) {
            const auto &options = game->getPendingResolve()->spec.options;
            for (int i = 0; i < options.size(); ++i) {
                if (options[i].cardId == card->getId()) {
                    answer.add_option(unsigned(i));
                    break;
                }
            }
        }
        GameEventStorage done;
        ASSERT_EQ(players[0]->cmdPromptResponse(answer, rc, done), Response::RespOk);
    }
};

} // namespace

// Dragon Whelp: the first three activations arm nothing; the fourth arms the end-step sacrifice.
TEST_F(ConditionGatesSmallerKeysP4Test, FourthActivationArmsTheSacrifice)
{
    startGame();
    Server_Card *whelp = place(players[0], "Test Whelp", ZoneNames::TABLE);
    ASSERT_NE(whelp, nullptr);
    for (int i = 1; i <= 4; ++i) {
        ASSERT_EQ(activateCmd(players[0], whelp), Response::RespOk) << "activation " << i;
        Server_Card *token = offeredAbility(players[0]);
        ASSERT_NE(token, nullptr) << "activation " << i;
        ASSERT_EQ(resolveCmd(players[0], token), Response::RespOk) << "activation " << i;
        EXPECT_EQ(game->getEndStepDuties().size(), i == 4 ? 1 : 0) << "after activation " << i;
    }
}
