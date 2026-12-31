/** @file token_undo_order_test.cpp
 *  @brief #4741: undoing paused token-making resolves one after the other, when a later one made an earlier one's
 * token a copy.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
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

#include <QFile>
#include <QProcessEnvironment>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/game_event.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/replacement_spec.h>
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
    void sendProtocolItem(const GameEventContainer &item) override
    {
        for (const GameEvent &event : item.event_list()) {
            sent.append(event);
        }
    }
    QList<GameEvent> sent; ///< every game event this client received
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
    {"beast",
     "Name:Test Beast\nManaCost:2 G\nTypes:Sorcery\nA:SP$ Token | TokenScript$ g_1_1_saproling | TokenOwner$ You | "
     "RememberTokens$ True | SubAbility$ P\nSVar:P:DB$ PutCounter | Defined$ Remembered | "
     "CounterType$ Vigilance,Reach,Trample | CounterNum$ 1 | SubAbility$ C\nSVar:C:DB$ Cleanup | "
     "ClearRemembered$ True\n"},
    {"soldier",
     "Name:Test Soldier\nManaCost:2 W\nTypes:Sorcery\nA:SP$ Token | TokenScript$ g_1_1_saproling | TokenOwner$ You | "
     "RememberTokens$ True | SubAbility$ A\nSVar:A:DB$ Attach | Optional$ True | Choices$ Equipment.YouCtrl | "
     "ChoiceTitle$ Choose an Equipment | Defined$ Remembered | SubAbility$ C\nSVar:C:DB$ Cleanup | "
     "ClearRemembered$ True\n"},
    {"engineer", "Name:Test Engineer\nManaCost:2 U\nTypes:Sorcery\nA:SP$ Token | TokenScript$ g_1_1_saproling | "
                 "SubAbility$ D\nSVar:D:DB$ Clone | Choices$ Card.token+YouCtrl | ChoiceTitle$ Choose a token | "
                 "ChoiceOptional$ True | ExcludeChosen$ True | CloneTarget$ Valid Card.token+YouCtrl\n"},
    {"brudiclad",
     "Name:Test Brudiclad\nManaCost:4 U R\nTypes:Sorcery\nA:SP$ Token | TokenScript$ g_1_1_saproling | "
     "SubAbility$ DBClone\nSVar:DBClone:DB$ Clone | Choices$ Card.token+YouCtrl | ChoiceTitle$ You may choose a token "
     "you control | ChoiceOptional$ True | ExcludeChosen$ True | CloneTarget$ Valid Card.token+YouCtrl\n"},
    {"mint", "Name:Test Mint\nManaCost:1\nTypes:Sorcery\nA:SP$ Token | TokenScript$ c_a_treasure_sac\n"},
    {"blade", "Name:Test Blade\nManaCost:1\nTypes:Artifact Equipment\nK:Equip:1\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
};
static ServerInfo_Prompt promptOf(const GameEventStorage &ges)
{
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_PromptRequest::ext) &&
            !item->getRecipients().testFlag(GameEventStorageItem::SendToOthers)) {
            return event.GetExtension(Event_PromptRequest::ext).prompt();
        }
    }
    return {};
}

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Beast", "Test Soldier", "Test Engineer", "Test Engineer", "Test Brudiclad",
                             "Test Brudiclad", "Test Brudiclad", "Test Mint", "Test Mint", "Test Blade"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class TokenUndoOrderTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};

    void SetUp() override
    {
        rng = &testRng;
        server.library.addTokenScript("c_a_treasure_sac",
                                      "Name:Treasure Token\nManaCost:no cost\nTypes:Artifact Treasure\n");
        server.library.addTokenScript("g_1_1_saproling",
                                      "Name:Saproling Token\nManaCost:no cost\nTypes:Creature Saproling\nPT:1/1\n");
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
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

    static int tokenCount(Server_Player *player, const char *script = "c_a_clue_draw")
    {
        int n = 0;
        for (const Server_Card *card : player->getZones().value(ZoneNames::TABLE)->getCards()) {
            n += card->getTokenScript() == QLatin1String(script) ? 1 : 0;
        }
        return n;
    }

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, Server_Card *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(player->getPlayerId());
        cmd.set_start_zone(spell->getZone()->getName().toStdString());
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(target->getZone()->getName().toStdString());
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    static Server_Card *only(Server_Player *player)
    {
        const QList<Server_Card *> cards = player->getZones().value(ZoneNames::TABLE)->getCards();
        return cards.isEmpty() ? nullptr : cards.last();
    }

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

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode
    answer(Server_Player *player, unsigned promptId, std::initializer_list<unsigned> options, GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(promptId);
        for (unsigned o : options) {
            cmd.add_option(o);
        }
        ResponseContainer rc(0);
        return player->cmdPromptResponse(cmd, rc, ges);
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
};

} // namespace

namespace
{
int tokensOnTable(Server_Player *player)
{
    int n = 0;
    for (const Server_Card *card : player->getZones().value(ZoneNames::TABLE)->getCards()) {
        n += card->getDestroyOnZoneChange() ? 1 : 0;
    }
    return n;
}
} // namespace

/// Answers the question the paused resolve holds with option @p index; false when none is open.
static bool answerOpen(Server_Game *game, Server_Player *player, int index)
{
    const PendingResolve *pending = game->getPendingResolve();
    if (!pending) {
        return false;
    }
    GameCommand command;
    auto *cmd = command.MutableExtension(Command_PromptResponse::ext);
    cmd->set_prompt_id(pending->promptId);
    cmd->add_option(index);
    ResponseContainer rc(0);
    GameEventStorage ges;
    const auto code = player->processGameCommand(command, rc, ges);
    return code == Response::RespOk;
}

/// Resolves the next @p name from the library and answers its token choice with option @p index.
#define RESOLVE_AND_CHOOSE(name, index)                                                                                \
    do {                                                                                                               \
        Server_Card *spell = put(players[0], name, ZoneNames::STACK);                                                  \
        GameEventStorage ges;                                                                                          \
        ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);                                                  \
        ASSERT_NE(game->getPendingResolve(), nullptr);                                                                 \
        ASSERT_TRUE(                                                                                                   \
            answerOpen(game, players[0], (index) < 0 ? game->getPendingResolve()->spec.options.size() - 1 : (index))); \
        ASSERT_EQ(game->getPendingResolve(), nullptr);                                                                 \
    } while (0)

#define UNDO_ALL(count)                                                                                                \
    do {                                                                                                               \
        for (int undone = 0; undone < (count); ++undone) {                                                             \
            ASSERT_EQ(undoResolve(players[0]), Response::RespOk) << "undo " << undone;                                 \
        }                                                                                                              \
        EXPECT_EQ(tokensOnTable(players[0]), 0);                                                                       \
        EXPECT_EQ(players[0]->getZones().value(ZoneNames::STACK)->getCards().size(), (count));                         \
    } while (0)

TEST_F(TokenUndoOrderTest, TwoResolvesWhereTheSecondMakesTheFirstTokenACopy)
{
    startGame();
    RESOLVE_AND_CHOOSE("Test Engineer", 0);
    // The chosen token is the new one; every other token (the older one) becomes its copy.
    RESOLVE_AND_CHOOSE("Test Engineer", 1);
    int copies = 0;
    for (const Server_Card *card : players[0]->getZones().value(ZoneNames::TABLE)->getCards()) {
        copies += card->getCopyOf().isEmpty() ? 0 : 1;
    }
    ASSERT_EQ(copies, 1);
    UNDO_ALL(2);
}

TEST_F(TokenUndoOrderTest, TwoResolvesWhereTheSecondTokenCopiesTheFirst)
{
    startGame();
    RESOLVE_AND_CHOOSE("Test Engineer", 0);
    RESOLVE_AND_CHOOSE("Test Engineer", 0);
    UNDO_ALL(2);
}

TEST_F(TokenUndoOrderTest, ThreeBrudiladResolvesUndoneInOrder)
{
    startGame();
    RESOLVE_AND_CHOOSE("Test Brudiclad", 0);
    RESOLVE_AND_CHOOSE("Test Brudiclad", 1);
    RESOLVE_AND_CHOOSE("Test Brudiclad", 0);
    ASSERT_EQ(tokensOnTable(players[0]), 3);
    UNDO_ALL(3);
}

// Runs the resolve as a client's command does, so the paused resolve holds what triggered.
static Response::ResponseCode resolveByCommand(Server_Player *player, const Server_Card *card)
{
    GameCommand command;
    command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card->getId());
    ResponseContainer rc(0);
    GameEventStorage ges;
    return player->processGameCommand(command, rc, ges);
}

static Response::ResponseCode undoByCommand(Server_Player *player)
{
    GameCommand command;
    command.MutableExtension(Command_UndoResolve::ext);
    ResponseContainer rc(0);
    GameEventStorage ges;
    return player->processGameCommand(command, rc, ges);
}

TEST_F(TokenUndoOrderTest, ByCommandAResolveThenOneThatCopiesItsNonCopyToken)
{
    startGame();
    ASSERT_EQ(resolveByCommand(players[0], put(players[0], "Test Mint", ZoneNames::STACK)), Response::RespOk);
    Server_Card *treasure = only(players[0]);
    ASSERT_NE(treasure, nullptr);
    ASSERT_EQ(resolveByCommand(players[0], put(players[0], "Test Engineer", ZoneNames::STACK)), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    int option = -1;
    for (int i = 0; i < game->getPendingResolve()->spec.options.size(); ++i) {
        option = game->getPendingResolve()->spec.options[i].cardId == treasure->getId() ? i : option;
    }
    ASSERT_GE(option, 0);
    ASSERT_TRUE(answerOpen(game, players[0], option));
    ASSERT_EQ(tokensOnTable(players[0]), 2);
    for (int undone = 0; undone < 2; ++undone) {
        ASSERT_EQ(undoByCommand(players[0]), Response::RespOk) << "undo " << undone;
    }
    EXPECT_EQ(tokensOnTable(players[0]), 0);
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::STACK)->getCards().size(), 2);
}
