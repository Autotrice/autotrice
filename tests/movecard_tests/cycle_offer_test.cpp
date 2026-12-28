/** @file zone_keyword_grant_resolve_test.cpp
 *  @brief CYCLE-OFFER: Command_QueryCardSupport with a card id lists the Cycling a battlefield static gives a card in
 * the asker's own hand, and nothing about anyone else's. Scripts are made-up cards.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_abilities.h"
#include "game/server_abstract_participant.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_rules_capabilities.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_query_card_support.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/event_set_counter.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_card_support.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/response_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/mana_ability.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// The grouped movecard target already defines `RNG_Abstract *rng`; a second definition would not link.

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
    bool hasLibrary = true;
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return hasLibrary ? &library : nullptr;
    }
};

const char *kScripts[][2] = {
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"plain", "Name:Test Plain\nManaCost:1\nTypes:Artifact\n"},
    {"own", "Name:Test Own Grant\nManaCost:2\nTypes:Enchantment\nS:Mode$ Continuous | Affected$ Card.YouOwn | "
            "AffectedZone$ Hand | AddKeyword$ Cycling:2 | Description$ Cards in your hand have cycling {2}.\n"},
    {"typeg", "Name:Test Type Grant\nManaCost:2\nTypes:Enchantment\nS:Mode$ Continuous | Affected$ Card.YouOwn | "
              "AffectedZone$ Hand | AddKeyword$ TypeCycling:Basic:1 | Description$ x\n"},
    {"gated", "Name:Test Gated Grant\nManaCost:2\nTypes:Enchantment\nS:Mode$ Continuous | Affected$ Card.YouOwn | "
              "AffectedZone$ Hand | AddKeyword$ Cycling:2 | Condition$ PlayerTurn | Description$ x\n"},
    {"cycler", "Name:Test Cycler\nManaCost:3 G\nTypes:Creature Beast\nPT:3/3\nK:Cycling:2\n"},
    {"typecycler", "Name:Test Type Cycler\nManaCost:3 G\nTypes:Creature Beast\nPT:3/3\nK:TypeCycling:Plains:2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Plain", "Test Own Grant", "Test Type Grant", "Test Gated Grant", "Test Cycler", "Test Type Cycler"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class CycleOfferTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    static constexpr int kSeats = 3;
    ServerInfo_User users[kSeats + 1];
    QuietUserInterface *uis[kSeats + 1] = {};
    Server_Game *game = nullptr;
    Server_Player *players[kSeats] = {};
    Server_AbstractParticipant *spectator = nullptr;

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        for (int i = 0; i <= kSeats; ++i) {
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
                          .maxPlayers = kSeats,
                          .gameTypes = QList<int>(),
                          .onlyBuddies = false,
                          .onlyRegistered = false,
                          .spectatorsAllowed = true,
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
        for (int i = 0; i < kSeats; ++i) {
            game->addPlayer(uis[i], rc, GameRoleInfo{}, false);
        }
        const auto all = game->getPlayers();
        for (int i = 0; i < kSeats; ++i) {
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
        GameRoleInfo spectatorRole;
        spectatorRole.isSpectator = true;
        game->addPlayer(uis[kSeats], rc, spectatorRole, false);
        for (Server_AbstractParticipant *p : game->getParticipants()) {
            if (!qobject_cast<Server_Player *>(p)) {
                spectator = p;
            }
        }
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from hand or library to the battlefield and returns it.
    static Server_Card *put(Server_Player *player, const QString &name)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() == name) {
                    const QList<Server_Card *> before = zone(player, ZoneNames::TABLE)->getCards();
                    CardToMove move;
                    move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, ZoneNames::TABLE), 0, 0),
                              Response::RespOk);
                    for (Server_Card *moved : zone(player, ZoneNames::TABLE)->getCards()) {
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

    /// The card called @p name in the player's hand, moved there from the library when it is not already.
    static Server_Card *inHand(Server_Player *player, const QString &name)
    {
        Server_CardZone *hand = zone(player, ZoneNames::HAND);
        for (Server_Card *c : hand->getCards()) {
            if (c->getName() == name) {
                return c;
            }
        }
        Server_CardZone *deck = zone(player, ZoneNames::DECK);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i);
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, hand, 0, 0), Response::RespOk);
                return hand->getCard(cards[i]->getId());
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    struct Answer
    {
        Response::ResponseCode code = Response::RespOk;
        Response_CardSupport response;
    };

    /// Command_QueryCardSupport as @p asker; @p cardId < 0 sends no id.
    static Answer query(Server_AbstractParticipant *asker, const QString &name, int cardId)
    {
        Command_QueryCardSupport cmd;
        cmd.set_card_name(name.toStdString());
        if (cardId >= 0) {
            cmd.set_card_id(static_cast<uint32_t>(cardId));
        }
        ResponseContainer rc(0);
        Answer answer;
        answer.code = asker->cmdQueryCardSupport(cmd, rc);
        if (auto *re = dynamic_cast<Response_CardSupport *>(rc.getResponseExtension())) {
            answer.response = *re;
        }
        return answer;
    }

    static int cyclingEntries(const Response_CardSupport &re)
    {
        int n = 0;
        for (const auto &ability : re.abilities()) {
            n += ability.is_cycling() ? 1 : 0;
        }
        return n;
    }

    static std::string dump(const Answer &answer)
    {
        return std::to_string(answer.code) + "|" + answer.response.SerializeAsString();
    }
};

} // namespace

TEST_F(CycleOfferTest, GrantedCyclingIsListedForACardInTheAskersHand)
{
    startGame();
    ASSERT_NE(put(players[0], QStringLiteral("Test Own Grant")), nullptr);
    Server_Card *card = inHand(players[0], QStringLiteral("Test Plain"));
    ASSERT_NE(card, nullptr);
    const Answer byName = query(players[0], QStringLiteral("Test Plain"), -1);
    EXPECT_EQ(cyclingEntries(byName.response), 0);
    const Answer answer = query(players[0], QStringLiteral("Test Plain"), card->getId());
    ASSERT_EQ(answer.code, Response::RespOk);
    ASSERT_EQ(cyclingEntries(answer.response), 1);
    const auto &entry = answer.response.abilities(answer.response.abilities_size() - 1);
    EXPECT_TRUE(entry.is_cycling());
    EXPECT_EQ(entry.ability_index(), 0u);
    EXPECT_EQ(entry.cost(), "2");
    EXPECT_EQ(entry.text(), "Cycling {2}");
    EXPECT_TRUE(entry.automated());
    EXPECT_FALSE(entry.is_mana_ability());
    EXPECT_EQ(entry.zone(), "hand"); // a granted Cycling is a hand ability
}

TEST_F(CycleOfferTest, TheEntryGoesWhenTheSourceLeavesTheBattlefield)
{
    startGame();
    Server_Card *source = put(players[0], QStringLiteral("Test Own Grant"));
    ASSERT_NE(source, nullptr);
    Server_Card *card = inHand(players[0], QStringLiteral("Test Plain"));
    ASSERT_NE(card, nullptr);
    ASSERT_EQ(cyclingEntries(query(players[0], QStringLiteral("Test Plain"), card->getId()).response), 1);
    CardToMove move;
    move.set_card_id(source->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->moveCard(ges, zone(players[0], ZoneNames::TABLE), {&move}, zone(players[0], ZoneNames::GRAVE),
                                   0, 0),
              Response::RespOk);
    EXPECT_EQ(cyclingEntries(query(players[0], QStringLiteral("Test Plain"), card->getId()).response), 0);
}

TEST_F(CycleOfferTest, APrintedPlainCyclingIsListedOnce)
{
    startGame();
    ASSERT_NE(put(players[0], QStringLiteral("Test Own Grant")), nullptr);
    Server_Card *card = inHand(players[0], QStringLiteral("Test Cycler"));
    ASSERT_NE(card, nullptr);
    const Answer byName = query(players[0], QStringLiteral("Test Cycler"), -1);
    ASSERT_EQ(cyclingEntries(byName.response), 1);
    EXPECT_EQ(byName.response.abilities(byName.response.abilities_size() - 1).zone(), "hand");
    const Answer answer = query(players[0], QStringLiteral("Test Cycler"), card->getId());
    EXPECT_EQ(cyclingEntries(answer.response), 1);
    EXPECT_EQ(dump(answer), dump(byName));
}

TEST_F(CycleOfferTest, AnUndecidableGrantDoesNotRefuseAPrintedTypeCycling)
{
    startGame();
    ASSERT_NE(put(players[0], QStringLiteral("Test Gated Grant")), nullptr);
    Server_Card *card = inHand(players[0], QStringLiteral("Test Type Cycler"));
    ASSERT_NE(card, nullptr);
    const CyclingCheck check = checkCycling(server.library, card, 1);
    EXPECT_TRUE(check.reason.isEmpty()) << check.reason.toStdString();
    EXPECT_TRUE(check.search);
    EXPECT_TRUE(check.grantedLine.isEmpty());
}

TEST_F(CycleOfferTest, AnotherPlayersHandIdAnswersAsByName)
{
    startGame();
    ASSERT_NE(put(players[1], QStringLiteral("Test Own Grant")), nullptr);
    Server_Card *theirs = inHand(players[1], QStringLiteral("Test Plain"));
    ASSERT_NE(theirs, nullptr);
    // Player 1 is granted Cycling for their own hand; players 0 and 2 ask with that card's id.
    ASSERT_EQ(cyclingEntries(query(players[1], QStringLiteral("Test Plain"), theirs->getId()).response), 1);
    const std::string byName = dump(query(players[0], QStringLiteral("Test Plain"), -1));
    EXPECT_EQ(dump(query(players[0], QStringLiteral("Test Plain"), theirs->getId())), byName);
    EXPECT_EQ(dump(query(players[2], QStringLiteral("Test Plain"), theirs->getId())), byName);
    // An id in the asker's own battlefield or library is not "in hand" either.
    Server_Card *table = put(players[0], QStringLiteral("Test Plain"));
    ASSERT_NE(table, nullptr);
    EXPECT_EQ(dump(query(players[0], QStringLiteral("Test Plain"), table->getId())), byName);
    EXPECT_EQ(dump(query(players[0], QStringLiteral("Test Plain"), 9999)), byName);
}

TEST_F(CycleOfferTest, AMismatchedNameIgnoresTheId)
{
    startGame();
    ASSERT_NE(put(players[0], QStringLiteral("Test Own Grant")), nullptr);
    Server_Card *card = inHand(players[0], QStringLiteral("Test Plain"));
    ASSERT_NE(card, nullptr);
    EXPECT_EQ(dump(query(players[0], QStringLiteral("Test Cycler"), card->getId())),
              dump(query(players[0], QStringLiteral("Test Cycler"), -1)));
    EXPECT_EQ(dump(query(players[0], QStringLiteral("Forest"), card->getId())),
              dump(query(players[0], QStringLiteral("Forest"), -1)));
}

TEST_F(CycleOfferTest, NoIdAnswersAsToday)
{
    startGame();
    ASSERT_NE(put(players[0], QStringLiteral("Test Own Grant")), nullptr);
    ASSERT_NE(inHand(players[0], QStringLiteral("Test Plain")), nullptr);
    const Answer answer = query(players[0], QStringLiteral("Test Plain"), -1);
    ASSERT_EQ(answer.code, Response::RespOk);
    EXPECT_EQ(cyclingEntries(answer.response), 0);
}

TEST_F(CycleOfferTest, ASpectatorWithAnIdGetsTheByNameAnswer)
{
    startGame();
    ASSERT_NE(spectator, nullptr);
    ASSERT_NE(put(players[0], QStringLiteral("Test Own Grant")), nullptr);
    Server_Card *card = inHand(players[0], QStringLiteral("Test Plain"));
    ASSERT_NE(card, nullptr);
    const std::string byName = dump(query(spectator, QStringLiteral("Test Plain"), -1));
    EXPECT_EQ(dump(query(spectator, QStringLiteral("Test Plain"), card->getId())), byName);
}

TEST_F(CycleOfferTest, ATypeCyclingGrantListsOneNumberedEntryAndNoPlainOne)
{
    startGame();
    // R2b: a TypeCycling grant is its own line (index 1, after the printed ones), not plain Cycling at index 0.
    ASSERT_NE(put(players[0], QStringLiteral("Test Type Grant")), nullptr);
    Server_Card *card = inHand(players[0], QStringLiteral("Test Plain"));
    ASSERT_NE(card, nullptr);
    const Answer answer = query(players[0], QStringLiteral("Test Plain"), card->getId());
    EXPECT_EQ(cyclingEntries(answer.response), 1);
    for (const auto &entry : answer.response.abilities()) {
        if (entry.is_cycling()) {
            EXPECT_EQ(entry.ability_index(), 1u);
        }
    }
}

TEST_F(CycleOfferTest, TheListedEntryCanBeActivated)
{
    startGame();
    ASSERT_NE(put(players[0], QStringLiteral("Test Own Grant")), nullptr);
    Server_Card *card = inHand(players[0], QStringLiteral("Test Plain"));
    ASSERT_NE(card, nullptr);
    const int id = card->getId();
    const Answer answer = query(players[0], QStringLiteral("Test Plain"), id);
    ASSERT_EQ(cyclingEntries(answer.response), 1);
    const auto &entry = answer.response.abilities(answer.response.abilities_size() - 1);
    for (Server_Counter *c : players[0]->getCounters()) {
        if (c->getName() == QStringLiteral("g")) {
            (void)c->setCount(2);
        }
    }
    Command_ActivateAbility cmd;
    cmd.set_card_id(id);
    cmd.set_zone("hand");
    cmd.set_cycle(true);
    cmd.set_ability_index(entry.ability_index());
    cmd.set_pay_cost(true);
    ResponseContainer rc(0);
    GameEventStorage ges;
    EXPECT_EQ(players[0]->cmdActivateAbility(cmd, rc, ges), Response::RespOk);
    EXPECT_NE(zone(players[0], ZoneNames::GRAVE)->getCard(id), nullptr);
}
