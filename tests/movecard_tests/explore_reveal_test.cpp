/** @file explore_reveal_test.cpp
 *  @brief Explore (CR 701.44) reveals the top card of the exploring controller's library to ALL players, not just
 *         the controller: the Event_GameLogNotice (LIBRARY_LOOKED) is sent with both recipient flags and names the
 *         actual revealed card (card_id/card_name), unlike a private library look. Issue #641.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/event_reveal_cards.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>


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
    {"explorer", "Name:Test Explorer\nManaCost:2 G\nTypes:Creature Scout\nPT:1/1\n"
                 "T:Mode$ Taps | ValidCard$ Card.Self | TriggerZones$ Battlefield | Execute$ TrigExplore\n"
                 "SVar:TrigExplore:DB$ Explore\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Test Explorer", "main");
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Test Bear", "main");
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ExploreRevealTest : public ::testing::Test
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

    /// Puts the first library card called @p name on top of the library.
    static void toTop(Server_Player *player, const QString &name)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i);
                GameEventStorage ges;
                ASSERT_EQ(player->moveCard(ges, deck, {&move}, deck, 0, 0), Response::RespOk);
                return;
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
    }

    /// Taps @p explorer by hand and returns the offered trigger token.
    static Server_Card *tapAndOffer(Server_Player *player, Server_Card *explorer)
    {
        GameCommand command;
        auto *tap = command.MutableExtension(Command_SetCardAttr::ext);
        tap->set_zone(ZoneNames::TABLE);
        tap->set_card_id(explorer->getId());
        tap->set_attribute(AttrTapped);
        tap->set_attr_value("1");
        ResponseContainer tapRc(0);
        GameEventStorage tapGes;
        EXPECT_EQ(player->processGameCommand(command, tapRc, tapGes), Response::RespOk);
        for (Server_Card *card : player->getZones().value(ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                return card;
            }
        }
        return nullptr;
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode answer(Server_Player *player,
                                         unsigned promptId,
                                         std::initializer_list<unsigned> options,
                                         GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(promptId);
        for (unsigned o : options) {
            cmd.add_option(o);
        }
        ResponseContainer rc(0);
        return player->cmdPromptResponse(cmd, rc, ges);
    }

    static Event_PromptRequest requestOf(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_PromptRequest::ext)) {
                return event.GetExtension(Event_PromptRequest::ext);
            }
        }
        return {};
    }

    /// The LIBRARY_LOOKED notice item in @p ges (the whole item, so the test can check its recipient flags too).
    static const GameEventStorageItem *noticeItemOf(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext) &&
                event.GetExtension(Event_GameLogNotice::ext).notice_type() == Event_GameLogNotice::LIBRARY_LOOKED) {
                return item;
            }
        }
        return nullptr;
    }

    /// The Event_RevealCards item in @p ges, if the reveal sent one.
    static const GameEventStorageItem *revealItemOf(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            if (item->getGameEvent().HasExtension(Event_RevealCards::ext)) {
                return item;
            }
        }
        return nullptr;
    }
};

} // namespace

TEST_F(ExploreRevealTest, LandRevealGoesToOpponentsNotJustTheController)
{
    startGame();
    Server_Card *explorer = put(players[0], "Test Explorer", ZoneNames::TABLE);
    toTop(players[0], "Forest");
    const int topId = players[0]->getZones().value(ZoneNames::DECK)->getCards().first()->getId();
    Server_Card *offer = tapAndOffer(players[0], explorer);
    ASSERT_NE(offer, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offer, ges), Response::RespOk);

    const GameEventStorageItem *notice = noticeItemOf(ges);
    ASSERT_NE(notice, nullptr) << "Explore logs a LIBRARY_LOOKED notice for the reveal";
    EXPECT_TRUE(notice->getRecipients().testFlag(GameEventStorageItem::SendToPrivate))
        << "the exploring controller sees the reveal";
    EXPECT_TRUE(notice->getRecipients().testFlag(GameEventStorageItem::SendToOthers))
        << "CR 701.44: opponents see the reveal too, unlike a private library look";
    const Event_GameLogNotice &payload = notice->getGameEvent().GetExtension(Event_GameLogNotice::ext);
    EXPECT_EQ(payload.card_id(), topId) << "the notice names the revealed card by id, not -1";
    EXPECT_EQ(payload.card_name(), "Forest") << "the notice names the actual revealed card, not the explorer";
}

TEST_F(ExploreRevealTest, LandRevealSendsAPublicRevealCardsEvent)
{
    startGame();
    Server_Card *explorer = put(players[0], "Test Explorer", ZoneNames::TABLE);
    toTop(players[0], "Forest");
    Server_Card *top = players[0]->getZones().value(ZoneNames::DECK)->getCards().first();
    const int topId = top->getId();
    Server_Card *offer = tapAndOffer(players[0], explorer);
    ASSERT_NE(offer, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offer, ges), Response::RespOk);

    const GameEventStorageItem *revealItem = revealItemOf(ges);
    ASSERT_NE(revealItem, nullptr) << "Explore sends Event_RevealCards, not only the private LIBRARY_LOOKED notice";
    EXPECT_TRUE(revealItem->getRecipients().testFlag(GameEventStorageItem::SendToOthers))
        << "CR 701.44a: opponents see the revealed card";
    const Event_RevealCards &reveal = revealItem->getGameEvent().GetExtension(Event_RevealCards::ext);
    EXPECT_EQ(reveal.zone_name(), ZoneNames::DECK);
    ASSERT_EQ(reveal.cards_size(), 1);
    EXPECT_EQ(reveal.cards(0).id(), topId) << "the reveal names the actual card";
    EXPECT_EQ(reveal.cards(0).name(), "Forest");
    ASSERT_GT(reveal.card_id_size(), 0);
    EXPECT_EQ(reveal.card_id(0), 0) << "the top of the library is addressed by position";
}

TEST_F(ExploreRevealTest, NonlandKeptOnTopIsRevealedToOpponentsWhenTheChoiceResolves)
{
    startGame();
    Server_Card *explorer = put(players[0], "Test Explorer", ZoneNames::TABLE);
    toTop(players[0], "Test Bear");
    const int topId = players[0]->getZones().value(ZoneNames::DECK)->getCards().first()->getId();
    Server_Card *offer = tapAndOffer(players[0], explorer);
    ASSERT_NE(offer, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offer, ges), Response::RespOk);
    const Event_PromptRequest request = requestOf(ges);
    ASSERT_EQ(request.prompt().options_size(), 2);
    // Nothing is revealed yet: the server only asks the controller what to do with the card it already knows is on
    // top. The reveal notice fires once the choice resolves.
    EXPECT_EQ(noticeItemOf(ges), nullptr);

    GameEventStorage done;
    ASSERT_EQ(answer(players[0], request.prompt().prompt_id(), {0}, done), Response::RespOk);

    const GameEventStorageItem *notice = noticeItemOf(done);
    ASSERT_NE(notice, nullptr);
    EXPECT_TRUE(notice->getRecipients().testFlag(GameEventStorageItem::SendToOthers))
        << "a kept nonland card was still revealed to everyone before the choice";
    const Event_GameLogNotice &payload = notice->getGameEvent().GetExtension(Event_GameLogNotice::ext);
    EXPECT_EQ(payload.card_id(), topId);
    EXPECT_EQ(payload.card_name(), "Test Bear");
}

TEST_F(ExploreRevealTest, EmptyLibraryNamesNoCardButStillNotifiesEveryone)
{
    startGame();
    Server_Card *explorer = put(players[0], "Test Explorer", ZoneNames::TABLE);
    Server_CardZone *deck = players[0]->getZones().value(ZoneNames::DECK);
    Server_CardZone *exile = players[0]->getZones().value(ZoneNames::EXILE);
    while (!deck->getCards().isEmpty()) {
        CardToMove move;
        move.set_card_id(0);
        GameEventStorage moveGes;
        ASSERT_EQ(players[0]->moveCard(moveGes, deck, {&move}, exile, 0, 0), Response::RespOk);
    }
    Server_Card *offer = tapAndOffer(players[0], explorer);
    ASSERT_NE(offer, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offer, ges), Response::RespOk);

    const GameEventStorageItem *notice = noticeItemOf(ges);
    ASSERT_NE(notice, nullptr);
    EXPECT_TRUE(notice->getRecipients().testFlag(GameEventStorageItem::SendToOthers));
    const Event_GameLogNotice &payload = notice->getGameEvent().GetExtension(Event_GameLogNotice::ext);
    EXPECT_EQ(payload.card_id(), -1) << "no card to reveal";
}
