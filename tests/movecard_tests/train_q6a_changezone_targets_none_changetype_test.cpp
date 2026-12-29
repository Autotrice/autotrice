/** @file train_q6a_changezone_targets_none_changetype_test.cpp
 *  @brief Q6a: untargeted `ChangeZone` picks that read `ChangeType$` across two zones, counters and `Optional$ You`
 *         on a pick, and a pick from the targeted player's hand or graveyard. Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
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
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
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
    {"zombie", "Name:Test Zombie\nManaCost:1 B\nTypes:Creature Zombie\nPT:1/1\n"},
    {"handpick", "Name:Test Hand Pick\nManaCost:1\nTypes:Sorcery\n"
                 "A:SP$ ChangeZone | Origin$ Hand | Destination$ Battlefield | ChangeType$ Creature | Hidden$ True\n"},
    {"gravepick", "Name:Test Grave Pick\nManaCost:1\nTypes:Sorcery\n"
                  "A:SP$ ChangeZone | Origin$ Graveyard | Destination$ Battlefield | ChangeType$ Creature | "
                  "Hidden$ True\n"},
    {"search",
     "Name:Test Search\nManaCost:1\nTypes:Sorcery\n"
     "A:SP$ ChangeZone | Origin$ Library | Destination$ Battlefield | ChangeType$ Creature | Shuffle$ True\n"},
    {"fetch", "Name:Test Fetch\nManaCost:1\nTypes:Sorcery\n"
              "A:SP$ ChangeZone | Origin$ Library | Destination$ Hand | ChangeType$ Creature | Shuffle$ True\n"},
    {"twopick", "Name:Test Two Pick\nManaCost:1\nTypes:Sorcery\n"
                "A:SP$ ChangeZone | Origin$ Hand,Graveyard | Destination$ Battlefield | ChangeType$ Creature | "
                "WithCountersType$ FINALITY | Optional$ You\n"},
    {"theirtwopick", "Name:Test Their Two Pick\nManaCost:1\nTypes:Sorcery\n"
                     "A:SP$ TargetOnly | ValidTgts$ Opponent | SubAbility$ DBPick\n"
                     "SVar:DBPick:DB$ ChangeZone | Origin$ Hand,Graveyard | Destination$ Exile | "
                     "DefinedPlayer$ Targeted | Chooser$ You | ChangeType$ Card | Mandatory$ True\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Bear", "Test Zombie", "Test Hand Pick", "Test Grave Pick", "Test Search",
                             "Test Fetch", "Test Two Pick", "Test Their Two Pick"}) {
        for (int i = 0; i < 4; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ChangeZoneQ6aTest : public ::testing::Test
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
                Server_Card *wanted = cards[i];
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, to, 0, 0), Response::RespOk);
                return wanted; // the same object, now in `to` (the stack may hold other cards too)
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    /// Sends everything in the player's hand to exile, so a test controls what the hand holds.
    static void emptyHand(Server_Player *player)
    {
        Server_CardZone *hand = player->getZones().value(ZoneNames::HAND);
        while (!hand->getCards().isEmpty()) {
            CardToMove move;
            move.set_card_id(hand->getCards().first()->getId());
            GameEventStorage ges;
            ASSERT_EQ(player->moveCard(ges, hand, {&move}, player->getZones().value(ZoneNames::EXILE), 0, 0),
                      Response::RespOk);
        }
    }

    static int count(Server_Player *player, const char *zoneName, const QString &name)
    {
        int n = 0;
        for (const Server_Card *card : player->getZones().value(zoneName)->getCards()) {
            n += card->getName() == name;
        }
        return n;
    }

    static Server_Card *find(Server_Player *player, const char *zoneName, const QString &name)
    {
        for (Server_Card *card : player->getZones().value(zoneName)->getCards()) {
            if (card->getName() == name) {
                return card;
            }
        }
        return nullptr;
    }

    static Response::ResponseCode resolveWith(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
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

    static int optionOf(const Event_PromptRequest &request, const QString &label)
    {
        for (int i = 0; i < request.prompt().options_size(); ++i) {
            if (QString::fromStdString(request.prompt().options(i).label()) == label) {
                return i;
            }
        }
        return -1;
    }

    static Response::ResponseCode
    arrowToPlayer(Server_Player *player, const Server_Card *spell, const Server_Player *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getPlayerId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }
};

} // namespace

// Q6a: an untargeted pick from the caster's hand puts the chosen card onto the battlefield, and undo returns it.
TEST_F(ChangeZoneQ6aTest, HandPickPutsAMatchingCreatureOntoTheBattlefieldAndUndoReturnsIt)
{
    startGame();
    Server_Player *p = players[0];
    emptyHand(p);
    Server_Card *bear = put(p, QStringLiteral("Test Bear"), ZoneNames::HAND);
    Server_Card *spell = put(p, QStringLiteral("Test Hand Pick"), ZoneNames::STACK);
    ASSERT_TRUE(bear && spell);
    GameEventStorage asked;
    ASSERT_EQ(resolveWith(p, spell, asked), Response::RespOk);
    const Event_PromptRequest request = requestOf(asked);
    ASSERT_GT(request.prompt().options_size(), 0);
    const int option = optionOf(request, QStringLiteral("Test Bear"));
    ASSERT_GE(option, 0);
    GameEventStorage done;
    ASSERT_EQ(answer(p, request.prompt().prompt_id(), {static_cast<unsigned>(option)}, done), Response::RespOk);
    EXPECT_EQ(count(p, ZoneNames::TABLE, QStringLiteral("Test Bear")), 1);
    EXPECT_EQ(count(p, ZoneNames::HAND, QStringLiteral("Test Bear")), 0);

    ASSERT_EQ(undoResolve(p), Response::RespOk);
    EXPECT_EQ(count(p, ZoneNames::TABLE, QStringLiteral("Test Bear")), 0);
    EXPECT_EQ(count(p, ZoneNames::HAND, QStringLiteral("Test Bear")), 1);
}

// Q6a: the same pick out of the caster's graveyard.
TEST_F(ChangeZoneQ6aTest, GraveyardPickPutsAMatchingCreatureOntoTheBattlefieldAndUndoReturnsIt)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *zombie = put(p, QStringLiteral("Test Zombie"), ZoneNames::GRAVE);
    Server_Card *spell = put(p, QStringLiteral("Test Grave Pick"), ZoneNames::STACK);
    ASSERT_TRUE(zombie && spell);
    GameEventStorage asked;
    ASSERT_EQ(resolveWith(p, spell, asked), Response::RespOk);
    const Event_PromptRequest request = requestOf(asked);
    ASSERT_GT(request.prompt().options_size(), 0);
    const int option = optionOf(request, QStringLiteral("Test Zombie"));
    ASSERT_GE(option, 0);
    GameEventStorage done;
    ASSERT_EQ(answer(p, request.prompt().prompt_id(), {static_cast<unsigned>(option)}, done), Response::RespOk);
    EXPECT_EQ(count(p, ZoneNames::TABLE, QStringLiteral("Test Zombie")), 1);
    EXPECT_EQ(count(p, ZoneNames::GRAVE, QStringLiteral("Test Zombie")), 0);

    ASSERT_EQ(undoResolve(p), Response::RespOk);
    EXPECT_EQ(count(p, ZoneNames::TABLE, QStringLiteral("Test Zombie")), 0);
    EXPECT_EQ(count(p, ZoneNames::GRAVE, QStringLiteral("Test Zombie")), 1);
}

// Q6a: a search puts the chosen card onto the battlefield or into the hand; its shuffle is undone with it.
TEST_F(ChangeZoneQ6aTest, LibrarySearchPutsTheChosenCardOntoTheBattlefieldOrIntoTheHand)
{
    startGame();
    Server_Player *p = players[0];
    Server_CardZone *deck = p->getZones().value(ZoneNames::DECK);
    Server_CardZone *table = p->getZones().value(ZoneNames::TABLE);
    Server_CardZone *hand = p->getZones().value(ZoneNames::HAND);
    for (const char *name : {"Test Search", "Test Fetch"}) {
        Server_Card *spell = put(p, QString::fromLatin1(name), ZoneNames::STACK);
        ASSERT_TRUE(spell);
        const int deckBefore = deck->getCards().size();
        const int tableBefore = table->getCards().size();
        const int handBefore = hand->getCards().size();
        QList<int> orderBefore;
        for (const Server_Card *card : deck->getCards()) {
            orderBefore.append(card->getId());
        }
        GameEventStorage asked;
        ASSERT_EQ(resolveWith(p, spell, asked), Response::RespOk);
        const Event_PromptRequest request = requestOf(asked);
        ASSERT_GT(request.prompt().options_size(), 0);
        GameEventStorage done;
        ASSERT_EQ(answer(p, request.prompt().prompt_id(), {0}, done), Response::RespOk);
        EXPECT_EQ(deck->getCards().size(), deckBefore - 1);
        const bool toTable = QLatin1String(name) == QLatin1String("Test Search");
        EXPECT_EQ(table->getCards().size(), tableBefore + (toTable ? 1 : 0)) << name;
        EXPECT_EQ(hand->getCards().size(), handBefore + (toTable ? 0 : 1)) << name;
        ASSERT_EQ(undoResolve(p), Response::RespOk) << "the search's shuffle is taken back";
        EXPECT_EQ(deck->getCards().size(), deckBefore) << name;
        QList<int> orderAfter;
        for (const Server_Card *card : deck->getCards()) {
            orderAfter.append(card->getId());
        }
        EXPECT_EQ(orderAfter, orderBefore) << name << ": the order the shuffle replaced is back";
        EXPECT_EQ(table->getCards().size(), tableBefore) << name;
        EXPECT_EQ(hand->getCards().size(), handBefore) << name;
    }
}

// Q6a / Kastral: a pick across hand and graveyard may carry counters and be declined (`Optional$ You`); undo
// removes the counters and returns the card to its zone.
TEST_F(ChangeZoneQ6aTest, TwoZonePickWithCountersPutsTheChosenCardWithTheCounterAndUndoes)
{
    startGame();
    Server_Player *p = players[0];
    emptyHand(p);
    Server_Card *inHand = put(p, QStringLiteral("Test Bear"), ZoneNames::HAND);
    Server_Card *inGrave = put(p, QStringLiteral("Test Zombie"), ZoneNames::GRAVE);
    Server_Card *spell = put(p, QStringLiteral("Test Two Pick"), ZoneNames::STACK);
    ASSERT_TRUE(inHand && inGrave && spell);
    GameEventStorage asked;
    ASSERT_EQ(resolveWith(p, spell, asked), Response::RespOk);
    const Event_PromptRequest request = requestOf(asked);
    ASSERT_GT(request.prompt().options_size(), 0);
    const int option = optionOf(request, QStringLiteral("Test Zombie"));
    ASSERT_GE(option, 0) << "both zones are offered";
    GameEventStorage done;
    ASSERT_EQ(answer(p, request.prompt().prompt_id(), {static_cast<unsigned>(option)}, done), Response::RespOk);
    Server_Card *entered = find(p, ZoneNames::TABLE, QStringLiteral("Test Zombie"));
    ASSERT_NE(entered, nullptr);
    EXPECT_EQ(entered->getCounter(entered->counterIdForType(QStringLiteral("FINALITY"))), 1);
    EXPECT_EQ(count(p, ZoneNames::GRAVE, QStringLiteral("Test Zombie")), 0);

    ASSERT_EQ(undoResolve(p), Response::RespOk);
    EXPECT_EQ(count(p, ZoneNames::TABLE, QStringLiteral("Test Zombie")), 0);
    EXPECT_EQ(count(p, ZoneNames::GRAVE, QStringLiteral("Test Zombie")), 1);
    EXPECT_EQ(count(p, ZoneNames::HAND, QStringLiteral("Test Bear")), 1) << "the unpicked card stays where it was";
}

// Q6a: a hand card picked by the same two-zone shape carries the counters too.
TEST_F(ChangeZoneQ6aTest, TwoZonePickWithCountersFromTheHandPlacesThem)
{
    startGame();
    Server_Player *p = players[0];
    emptyHand(p);
    Server_Card *inHand = put(p, QStringLiteral("Test Bear"), ZoneNames::HAND);
    Server_Card *spell = put(p, QStringLiteral("Test Two Pick"), ZoneNames::STACK);
    ASSERT_TRUE(inHand && spell);
    GameEventStorage asked;
    ASSERT_EQ(resolveWith(p, spell, asked), Response::RespOk);
    const Event_PromptRequest request = requestOf(asked);
    ASSERT_GT(request.prompt().options_size(), 0);
    const int option = optionOf(request, QStringLiteral("Test Bear"));
    ASSERT_GE(option, 0);
    GameEventStorage done;
    ASSERT_EQ(answer(p, request.prompt().prompt_id(), {static_cast<unsigned>(option)}, done), Response::RespOk);
    Server_Card *entered = find(p, ZoneNames::TABLE, QStringLiteral("Test Bear"));
    ASSERT_NE(entered, nullptr);
    EXPECT_EQ(entered->getCounter(entered->counterIdForType(QStringLiteral("FINALITY"))), 1);
    EXPECT_EQ(count(p, ZoneNames::HAND, QStringLiteral("Test Bear")), 0);
}

// Q6a: `Optional$ You` may be declined: nothing moves and no counter is placed.
TEST_F(ChangeZoneQ6aTest, OptionalYouMayBeDeclined)
{
    startGame();
    Server_Player *p = players[0];
    emptyHand(p);
    Server_Card *inHand = put(p, QStringLiteral("Test Bear"), ZoneNames::HAND);
    Server_Card *inGrave = put(p, QStringLiteral("Test Zombie"), ZoneNames::GRAVE);
    Server_Card *spell = put(p, QStringLiteral("Test Two Pick"), ZoneNames::STACK);
    ASSERT_TRUE(inHand && inGrave && spell);
    GameEventStorage asked;
    ASSERT_EQ(resolveWith(p, spell, asked), Response::RespOk);
    const Event_PromptRequest request = requestOf(asked);
    ASSERT_GT(request.prompt().options_size(), 0);
    EXPECT_EQ(request.prompt().min(), 0u) << "a may-ask lets the caster decline";
    GameEventStorage done;
    ASSERT_EQ(answer(p, request.prompt().prompt_id(), {}, done), Response::RespOk);
    EXPECT_EQ(count(p, ZoneNames::TABLE, QStringLiteral("Test Bear")), 0);
    EXPECT_EQ(count(p, ZoneNames::TABLE, QStringLiteral("Test Zombie")), 0);
    EXPECT_EQ(count(p, ZoneNames::HAND, QStringLiteral("Test Bear")), 1);
    EXPECT_EQ(count(p, ZoneNames::GRAVE, QStringLiteral("Test Zombie")), 1);
}

// Q6a / Memory Leak: the caster picks one card from the targeted player's hand or graveyard and exiles it; undo
// puts it back.
TEST_F(ChangeZoneQ6aTest, CasterPicksFromTheTargetedPlayersHandOrGraveyardAndExilesIt)
{
    startGame();
    Server_Player *p = players[0];
    emptyHand(players[1]);
    Server_Card *theirBear = put(players[1], QStringLiteral("Test Bear"), ZoneNames::HAND);
    Server_Card *theirZombie = put(players[1], QStringLiteral("Test Zombie"), ZoneNames::GRAVE);
    Server_Card *spell = put(p, QStringLiteral("Test Their Two Pick"), ZoneNames::STACK);
    ASSERT_TRUE(theirBear && theirZombie && spell);
    ASSERT_EQ(arrowToPlayer(p, spell, players[1]), Response::RespOk);
    GameEventStorage asked;
    ASSERT_EQ(resolveWith(p, spell, asked), Response::RespOk);
    const Event_PromptRequest request = requestOf(asked);
    ASSERT_GT(request.prompt().options_size(), 0);
    const int option = optionOf(request, QStringLiteral("Test Zombie"));
    ASSERT_GE(option, 0) << "both of that player's zones are offered";
    Command_PromptResponse reply;
    reply.set_prompt_id(request.prompt().prompt_id());
    reply.add_option(static_cast<unsigned>(option));
    ResponseContainer rc(0);
    GameEventStorage wrong;
    EXPECT_NE(players[1]->cmdPromptResponse(reply, rc, wrong), Response::RespOk) << "only the caster picks";
    GameEventStorage done;
    ASSERT_EQ(answer(p, request.prompt().prompt_id(), {static_cast<unsigned>(option)}, done), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::EXILE, QStringLiteral("Test Zombie")), 1);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, QStringLiteral("Test Zombie")), 0);

    ASSERT_EQ(undoResolve(p), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::EXILE, QStringLiteral("Test Zombie")), 0);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, QStringLiteral("Test Zombie")), 1);
}
