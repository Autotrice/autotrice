/**
 * @file t6_trig_modes_keyword_actions_test.cpp
 * @brief The second pass of the keyword-action trigger modes (T6): GiveGift watches the player who gives the gift a
 *        spell promised at cast time (Jolly Gerbils). Made-up cards in Forge syntax.
 * @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_trigger_offers.h"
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
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library; the fixture points it at its test RNG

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
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    // Jolly Gerbils: the watcher's controller gave a gift, so ValidPlayer$ You.
    {"gift_watcher", "Name:Test Gift Watcher\nManaCost:2\nTypes:Creature Hamster Citizen\nPT:2/3\n"
                     "T:Mode$ GiveGift | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigDraw\n"
                     "SVar:TrigDraw:DB$ Draw\n"},
    // A gift spell: the gift is promised at cast time and given during the resolve.
    {"gift_spell", "Name:Test Gift Spell\nManaCost:1 U\nTypes:Sorcery\nK:Gift\n"
                   "SVar:GiftAbility:DB$ Draw | Defined$ Promised | NumCards$ 1\n"
                   "A:SP$ Draw | NumCards$ 1\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Test Gift Watcher", "main");
    deck.addCard("Test Gift Spell", "main");
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class TrigModesKeywordActionsTest : public ::testing::Test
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

    /// Moves the first card called @p name from the library or hand to @p to (a zone name) outside any command.
    static Server_Card *place(Server_Player *player, const QString &name, const char *to)
    {
        for (const char *from : {ZoneNames::DECK, ZoneNames::HAND}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int index = 0; index < cards.size(); ++index) {
                if (cards[index]->getName() != name || qstrcmp(from, to) == 0) {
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

    /// The offered triggers only (not an activated ability token).
    static QList<Server_Card *> triggerOffers(Server_Player *player)
    {
        QList<Server_Card *> result;
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger() && !card->isOfferedAbility()) {
                result.append(card);
            }
        }
        return result;
    }

    static QStringList offerNames(Server_Player *player)
    {
        QStringList names;
        for (const Server_Card *offer : triggerOffers(player)) {
            names << offer->getName();
        }
        return names;
    }
};

// Jolly Gerbils: the player who gave the gift gets the offer.
TEST_F(TrigModesKeywordActionsTest, GiveGiftOffersTheWatcherThatGave)
{
    startGame();
    place(players[0], "Test Gift Watcher", ZoneNames::TABLE);
    GameEventStorage ges;
    game->notePlayerEvent(rules::TriggerSpec::Event::GiveGift, players[0]->getPlayerId());
    game->offerZoneBatches(ges); // the filtered path a command's events take
    EXPECT_EQ(offerNames(players[0]), QStringList{"Test Gift Watcher"});
}

// The gift is given while the spell resolves, and that is where the mode's event is raised: a spell on the stack
// with a promised gift offers the watcher's trigger when it resolves.
TEST_F(TrigModesKeywordActionsTest, ResolvingAGiftSpellOffersGiveGift)
{
    startGame();
    place(players[0], "Test Gift Watcher", ZoneNames::TABLE);
    Server_Card *gift = place(players[0], "Test Gift Spell", ZoneNames::STACK);
    ASSERT_NE(gift, nullptr);
    gift->setGiftPromisedTo(players[1]->getPlayerId()); // what casting with a promise records
    const int promisedHand = zone(players[1], ZoneNames::HAND)->getCards().size();
    GameCommand command;
    command.MutableExtension(Command_ResolveCard::ext)->set_card_id(gift->getId());
    ASSERT_EQ(send(players[0], command), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr) << "the resolve finished, so its triggers are offered";
    EXPECT_FALSE(game->hasPendingTriggerEvents()) << "the event was noted but never offered";
    EXPECT_EQ(zone(players[1], ZoneNames::HAND)->getCards().size(), promisedHand + 1)
        << "the promised opponent got the gift";
    EXPECT_EQ(offerNames(players[0]), QStringList{"Test Gift Watcher"});
}

// ValidPlayer$ You is about who gave it: another player's watcher sees nothing.
TEST_F(TrigModesKeywordActionsTest, GiveGiftSkipsAnotherPlayersWatcher)
{
    startGame();
    place(players[1], "Test Gift Watcher", ZoneNames::TABLE);
    GameEventStorage ges;
    game->notePlayerEvent(rules::TriggerSpec::Event::GiveGift, players[0]->getPlayerId());
    game->offerTriggers(ges);
    EXPECT_TRUE(triggerOffers(players[0]).isEmpty());
    EXPECT_TRUE(triggerOffers(players[1]).isEmpty());
}

// The offer is a normal trigger: resolving it runs the Execute$ chain (draw a card).
TEST_F(TrigModesKeywordActionsTest, ResolvingTheGiftOfferDraws)
{
    startGame();
    place(players[0], "Test Gift Watcher", ZoneNames::TABLE);
    GameEventStorage ges;
    game->notePlayerEvent(rules::TriggerSpec::Event::GiveGift, players[0]->getPlayerId());
    game->offerTriggers(ges);
    const QList<Server_Card *> offers = triggerOffers(players[0]);
    ASSERT_EQ(offers.size(), 1);
    const int hand = zone(players[0], ZoneNames::HAND)->getCards().size();
    Command_ResolveCard cmd;
    cmd.set_card_id(offers[0]->getId());
    GameEventStorage resolveGes;
    ASSERT_EQ(players[0]->cmdResolveCard(cmd, rc, resolveGes), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), hand + 1);
    // The draw is one undoable resolve.
    Command_UndoResolve undo;
    GameEventStorage undoGes;
    ASSERT_EQ(players[0]->cmdUndoResolve(undo, rc, undoGes), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), hand);
}

// With automation off nothing is noted, so nothing is offered.
TEST_F(TrigModesKeywordActionsTest, GiveGiftIsNotOfferedWithoutAutomation)
{
    startGame(false);
    place(players[0], "Test Gift Watcher", ZoneNames::TABLE);
    GameEventStorage ges;
    game->notePlayerEvent(rules::TriggerSpec::Event::GiveGift, players[0]->getPlayerId());
    game->offerTriggers(ges);
    EXPECT_TRUE(triggerOffers(players[0]).isEmpty());
}

// A resolve's held events are filtered by offeredByAutomation: GiveGift must be one it offers.
TEST_F(TrigModesKeywordActionsTest, GiveGiftIsOfferedByAutomation)
{
    TriggerEvent event;
    event.kind = rules::TriggerSpec::Event::GiveGift;
    EXPECT_TRUE(offeredByAutomation(event));
}

} // namespace
