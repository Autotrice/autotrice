/** @file tap_anynumber_explore_test.cpp
 *  @brief W23-TAP-ANYNUMBER-EXPLORE: "tap any number of untapped lands" (Tap with CardChoices$ / AnyNumber$ /
 *         ChoiceAmount$ / RememberTapped$) and the targeted Explore support check.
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
    {"tapper", "Name:Test Tapper\nManaCost:2 U\nTypes:Instant\n"
               "A:SP$ Tap | CardChoices$ Land.YouCtrl+untapped | AnyNumber$ True | "
               "ChoiceAmount$ Count$Valid Land.YouCtrl+untapped | RememberTapped$ True\n"},
    {"island", "Name:Test Island\nManaCost:no cost\nTypes:Basic Land Island\n"},
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Test Tapper", "main");
    for (int i = 0; i < 12; ++i) {
        deck.addCard("Test Island", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class TapAnyNumberTest : public ::testing::Test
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

    static Event_PromptRequest requestOf(const GameEventStorage &ges)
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

    static Response::ResponseCode
    answer(Server_Player *player, unsigned promptId, std::initializer_list<unsigned> options)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(promptId);
        for (unsigned o : options) {
            cmd.add_option(o);
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdPromptResponse(cmd, rc, ges);
    }

    Server_Card *island(Server_Player *player)
    {
        return put(player, "Test Island", ZoneNames::TABLE);
    }
};

} // namespace

TEST_F(TapAnyNumberTest, SupportCheck)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    const auto reasons = [](const char *text) { return checkAbilityLink(ScriptAbility::parse(text)); };
    EXPECT_EQ(reasons("DB$ Tap | CardChoices$ Creature.YouCtrl+untapped | AnyNumber$ True | "
                      "ChoiceAmount$ Count$Valid Creature.YouCtrl+untapped | RememberTapped$ True"),
              QStringList{});
    EXPECT_EQ(reasons("DB$ Tap | CardChoices$ Land.YouCtrl+untapped | AnyNumber$ True | ChoiceAmount$ 3"), QStringList{});
    EXPECT_FALSE(reasons("DB$ Tap | CardChoices$ Land.YouCtrl+untapped | ChoiceAmount$ 3").isEmpty());
    EXPECT_FALSE(reasons("DB$ Tap | CardChoices$ Land.YouCtrl | AnyNumber$ True | ChoiceAmount$ Count$Valid Land").isEmpty());
    EXPECT_FALSE(reasons("DB$ Tap | CardChoices$ Land.YouCtrl | AnyNumber$ True | Tapper$ RememberedPlayer").isEmpty());
    // Explore: one targeted creature; a player is no creature.
    EXPECT_EQ(reasons("DB$ Explore | ValidTgts$ Creature.YouCtrl | TgtPrompt$ Select target creature you control"),
              QStringList{});
    EXPECT_FALSE(reasons("DB$ Explore | ValidTgts$ Player").isEmpty());
}

TEST_F(TapAnyNumberTest, PicksAnyNumberAndUndo)
{
    startGame();
    Server_Card *a = island(players[0]);
    Server_Card *b = island(players[0]);
    Server_Card *c = island(players[0]);
    island(players[1]); // not offered: YouCtrl
    Server_Card *tapper = put(players[0], "Test Tapper", ZoneNames::STACK);
    GameEventStorage asked;
    ASSERT_EQ(resolve(players[0], tapper, asked), Response::RespOk);
    const Event_PromptRequest prompt = requestOf(asked);
    ASSERT_EQ(prompt.prompt().options_size(), 3);
    ASSERT_EQ(answer(players[0], prompt.prompt().prompt_id(), {0, 2}), Response::RespOk);
    EXPECT_TRUE(a->getTapped());
    EXPECT_FALSE(b->getTapped());
    EXPECT_TRUE(c->getTapped());
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_FALSE(a->getTapped());
    EXPECT_FALSE(c->getTapped());
}

TEST_F(TapAnyNumberTest, MayPickNone)
{
    startGame();
    Server_Card *a = island(players[0]);
    Server_Card *tapper = put(players[0], "Test Tapper", ZoneNames::STACK);
    GameEventStorage asked;
    ASSERT_EQ(resolve(players[0], tapper, asked), Response::RespOk);
    ASSERT_EQ(answer(players[0], requestOf(asked).prompt().prompt_id(), {}), Response::RespOk);
    EXPECT_FALSE(a->getTapped());
    EXPECT_EQ(count(players[0], ZoneNames::STACK, "Test Tapper"), 0);
}
