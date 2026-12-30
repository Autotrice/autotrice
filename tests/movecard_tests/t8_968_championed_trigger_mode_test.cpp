/** @file t8_968_championed_trigger_mode_test.cpp
 *  @brief t8-968: Mode$ Championed (Mistbind Clique). The cards are made-up scripts.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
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

#include <QFile>
#include <QProcessEnvironment>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/game_event.pb.h>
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
    {"clique", "Name:Test Clique\nManaCost:3 U\nTypes:Creature Faerie Wizard\nPT:4/4\nK:Champion:Faerie\n"
               "T:Mode$ Championed | ValidCard$ Faerie | ValidSource$ Card.Self | TriggerZones$ Battlefield | "
               "Execute$ TrigTapAll | TriggerDescription$ Tap lands.\n"
               "SVar:TrigTapAll:DB$ TapAll | ValidTgts$ Player | ValidCards$ Land\n"},
    {"faerie", "Name:Test Faerie\nManaCost:1 U\nTypes:Creature Faerie\nPT:1/1\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"forest", "Name:Test Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 8; ++i) {
        for (const char *name : {"Test Clique", "Test Faerie", "Test Bear", "Test Forest"}) {
            deck.addCard(name, "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

Event_PromptRequest requestOf(const GameEventStorage &ges)
{
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_PromptRequest::ext) &&
            !item->getRecipients().testFlag(GameEventStorageItem::SendToOthers)) {
            return event.GetExtension(Event_PromptRequest::ext);
        }
    }
    return {};
}

class ChampionedTest : public ::testing::Test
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

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, Server_ArrowTarget *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        if (const auto *card = dynamic_cast<Server_Card *>(target)) {
            cmd.set_target_player_id(card->getZone()->getPlayer()->getPlayerId());
            cmd.set_target_zone(card->getZone()->getName().toStdString());
            cmd.set_target_card_id(card->getId());
        } else {
            cmd.set_target_player_id(dynamic_cast<Server_Player *>(target)->getPlayerId());
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    static int count(Server_Player *player, const char *zone, const QString &name)
    {
        int n = 0;
        for (const Server_Card *card : player->getZones().value(zone)->getCards()) {
            n += card->getName() == name ? 1 : 0;
        }
        return n;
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

    static Server_Card *find(Server_Player *player, const char *zone, const QString &name)
    {
        for (Server_Card *card : player->getZones().value(zone)->getCards()) {
            if (card->getName() == name) {
                return card;
            }
        }
        return nullptr;
    }

    /// The player's offered trigger on its stack.
    static Server_Card *triggerOffer(Server_Player *watcher)
    {
        for (Server_Card *card : watcher->getZones().value(ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger() && !card->isOfferedAbility()) {
                return card;
            }
        }
        return nullptr;
    }

    /// Resolves @p offer, answering each question: "Yes" to a may, else the option for @p cardId.
    void resolveAnswering(Server_Player *player, Server_Card *offer, int cardId)
    {
        ResponseContainer rc(0);
        GameCommand resolveCommand;
        resolveCommand.MutableExtension(Command_ResolveCard::ext)->set_card_id(offer->getId());
        GameEventStorage asked;
        ASSERT_EQ(player->processGameCommand(resolveCommand, rc, asked), Response::RespOk);
        asked.sendToGame(game);
        Event_PromptRequest request = requestOf(asked);
        for (int step = 0; step < 4 && request.has_prompt(); ++step) {
            int answer = -1;
            for (int i = 0; i < request.prompt().options_size(); ++i) {
                if (request.prompt().options(i).card_id() == cardId) {
                    answer = i;
                }
            }
            if (answer < 0 && request.prompt().options(0).label() == "Yes") {
                answer = 0;
            }
            ASSERT_GE(answer, 0) << "card " << cardId << " not offered";
            GameCommand replyCommand;
            auto *reply = replyCommand.MutableExtension(Command_PromptResponse::ext);
            reply->set_prompt_id(request.prompt().prompt_id());
            reply->add_option(answer);
            GameEventStorage done;
            ASSERT_EQ(player->processGameCommand(replyCommand, rc, done), Response::RespOk);
            done.sendToGame(game);
            request = requestOf(done);
        }
    }

    /// The Clique enters the way a client moves it from hand to the battlefield, so its enters trigger is offered.
    Server_Card *enterClique()
    {
        Server_Card *clique = put(players[0], "Test Clique", ZoneNames::HAND);
        EXPECT_NE(clique, nullptr);
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(players[0]->getPlayerId());
        cmd->set_start_zone(ZoneNames::HAND);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(clique->getId());
        cmd->set_target_player_id(players[0]->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        cmd->set_x(0);
        cmd->set_y(0);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(players[0]->processGameCommand(command, rc, ges), Response::RespOk);
        ges.sendToGame(game);
        return clique;
    }
};

} // namespace

TEST_F(ChampionedTest, ExilingAFaerieOffersTheTriggerAndTapsTheTargetsLands)
{
    startGame();
    Server_Card *faerie = put(players[0], "Test Faerie", ZoneNames::TABLE);
    Server_Card *forest = put(players[1], "Test Forest", ZoneNames::TABLE);
    ASSERT_NE(faerie, nullptr);
    ASSERT_NE(forest, nullptr);
    ASSERT_FALSE(forest->getTapped());
    enterClique();
    Server_Card *champion = triggerOffer(players[0]);
    ASSERT_NE(champion, nullptr) << "the Champion enters trigger is offered";
    resolveAnswering(players[0], champion, faerie->getId());
    EXPECT_EQ(count(players[0], ZoneNames::EXILE, "Test Faerie"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Clique"), 1);
    Server_Card *tap = triggerOffer(players[0]);
    ASSERT_NE(tap, nullptr) << "Mode$ Championed offers the tap trigger";
    ASSERT_EQ(arrow(players[0], tap, players[1]), Response::RespOk);
    resolveAnswering(players[0], tap, -1);
    EXPECT_TRUE(forest->getTapped());
}

TEST_F(ChampionedTest, NoOtherFaerieSacrificesTheCliqueAndFiresNothing)
{
    startGame();
    put(players[0], "Test Bear", ZoneNames::TABLE); // not a Faerie: not a legal champion
    enterClique();
    Server_Card *champion = triggerOffer(players[0]);
    ASSERT_NE(champion, nullptr);
    resolveAnswering(players[0], champion, -1);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Clique"), 0);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::EXILE, "Test Bear"), 0);
    int offers = 0;
    for (const Server_Card *card : players[0]->getZones().value(ZoneNames::STACK)->getCards()) {
        offers += card->isOfferedTrigger() ? 1 : 0;
    }
    EXPECT_EQ(offers, 1) << "only the leaves trigger of the sacrificed Clique: nothing was championed";
}

TEST_F(ChampionedTest, TheCliqueLeavingReturnsTheFaerie)
{
    startGame();
    Server_Card *faerie = put(players[0], "Test Faerie", ZoneNames::TABLE);
    Server_Card *clique = enterClique();
    resolveAnswering(players[0], triggerOffer(players[0]), faerie->getId());
    // Drop the Championed offer, then send the Clique away.
    Server_Card *tap = triggerOffer(players[0]);
    ASSERT_NE(tap, nullptr);
    Server_CardZone *stack = players[0]->getZones().value(ZoneNames::STACK);
    GameCommand command;
    auto *cmd = command.MutableExtension(Command_MoveCard::ext);
    cmd->set_start_player_id(players[0]->getPlayerId());
    cmd->set_start_zone(ZoneNames::TABLE);
    cmd->mutable_cards_to_move()->add_card()->set_card_id(clique->getId());
    cmd->set_target_player_id(players[0]->getPlayerId());
    cmd->set_target_zone(ZoneNames::GRAVE);
    cmd->set_x(0);
    cmd->set_y(0);
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->processGameCommand(command, rc, ges), Response::RespOk);
    ges.sendToGame(game);
    Server_Card *ret = nullptr;
    for (Server_Card *card : stack->getCards()) {
        if (card->isOfferedTrigger() && card != tap) {
            ret = card;
        }
    }
    ASSERT_NE(ret, nullptr) << "the leaves trigger is offered";
    resolveAnswering(players[0], ret, -1);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Faerie"), 1);
}
