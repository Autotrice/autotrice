/** @file t8_705_static_modifiers_test.cpp
 *  @brief Statics that change a player-rule number or direction: CountersRemain (a card keeps its counters to any zone
 *         but a hand or library). Made-up cards.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat_restrictions.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <QList>
#include <QProcessEnvironment>
#include <QString>
#include <functional>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_declare_blocker.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_set_designation.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_combat_changed.pb.h>
#include <libcockatrice/protocol/pb/event_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/event_game_joined.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_game_state_changed.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/combat_restriction.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/untap_other_static.h>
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
    void sendProtocolItem(const GameEventContainer &container) override
    {
        for (const GameEvent &event : container.event_list()) {
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                notices.append(event.GetExtension(Event_GameLogNotice::ext).notice_type());
            }
        }
    }
    QList<int> notices;
    void sendProtocolItem(const RoomEvent &) override
    {
    }
};

/// A server with a card script library, as Servatrice has when game/forge_cardsfolder is set.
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
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"remainer", "Name:Test Remainer\nManaCost:1 B\nTypes:Creature Zombie\nPT:1/1\n"
                 "S:Mode$ CountersRemain | ValidCard$ Card.Self | EffectZone$ All | Description$ Counters remain.\n"},
    {"gated", "Name:Test Gated\nManaCost:1 B\nTypes:Creature Zombie\nPT:1/1\n"
              "S:Mode$ CountersRemain | ValidCard$ Creature.YouCtrl | EffectZone$ All\n"},
    {"humility", "Name:Test Humility\nManaCost:2 W W\nTypes:Enchantment\n"
                 "S:Mode$ Continuous | Affected$ Creature | RemoveAllAbilities$ True | AddType$ Creature\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Bear", "Test Bear", "Test Remainer", "Test Remainer", "Test Gated", "Test Gated", "Test Humility"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class CountersRemainTest : public ::testing::Test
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

    void startGame(bool automate = true, bool commanderRules = false)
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
                          .commanderRules = commanderRules,
                          .automateCardEffects = automate};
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
        ASSERT_EQ(game->getActivePlayer(), 0);
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from hand or library to the battlefield.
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
                            // A permanent a test puts onto the battlefield counts as having been there since the
                            // turn began (CR 302.6); the summoning-sickness issue has its own test.
                            moved->setSummoningSick(false);
                            return moved;
                        }
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    /// A card of the deck onto the battlefield with two +1/+1 counters, then moved to @p to.
    Server_Card *
    movedWithCounters(const QString &name, const char *to, const std::function<void(Server_Card *)> &prepare = {})
    {
        Server_Card *card = put(players[0], name);
        EXPECT_TRUE(card->setCounter(0, 2));
        if (prepare) {
            prepare(card);
        }
        const int id = card->getId();
        CardToMove move;
        move.set_card_id(id);
        GameEventStorage ges;
        EXPECT_EQ(players[0]->moveCard(ges, zone(players[0], ZoneNames::TABLE), {&move}, zone(players[0], to), 0, 0),
                  Response::RespOk);
        const QList<Server_Card *> cards = zone(players[0], to)->getCards();
        return cards.isEmpty() ? nullptr : cards.last();
    }
};

} // namespace

namespace
{
bool supportedStatic(const char *line)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:B\nTypes:Creature Zombie\nPT:1/1\nS:") +
                         QString::fromLatin1(line) + QLatin1Char('\n');
    const rules::FaceSupport s = rules::checkSupport(rules::CardScript::parse(text).faces[0]);
    return !s.vetoed;
}
} // namespace

TEST(CountersRemainSupport, OnlyTheCardsOwnLineIsRead)
{
    EXPECT_TRUE(supportedStatic("Mode$ CountersRemain | ValidCard$ Card.Self | EffectZone$ All | Description$ x"));
    EXPECT_FALSE(supportedStatic("Mode$ CountersRemain | ValidCard$ Creature.YouCtrl | EffectZone$ All"));
    EXPECT_FALSE(supportedStatic("Mode$ CountersRemain | ValidCard$ Card.Self | EffectZone$ All | CheckSVar$ X"));
}

TEST_F(CountersRemainTest, CountersFollowTheCardToTheGraveyardAndExile)
{
    startGame();
    Server_Card *grave = movedWithCounters("Test Remainer", ZoneNames::GRAVE);
    ASSERT_NE(grave, nullptr);
    EXPECT_EQ(grave->getCounters().value(0), 2);
    Server_Card *exiled = movedWithCounters("Test Remainer", ZoneNames::EXILE);
    ASSERT_NE(exiled, nullptr);
    EXPECT_EQ(exiled->getCounters().value(0), 2);
}

TEST_F(CountersRemainTest, CountersAreLostInAHandAndLibrary)
{
    startGame();
    Server_Card *hand = movedWithCounters("Test Remainer", ZoneNames::HAND);
    ASSERT_NE(hand, nullptr);
    EXPECT_TRUE(hand->getCounters().isEmpty());
    Server_Card *library = movedWithCounters("Test Remainer", ZoneNames::DECK);
    if (library) {
        EXPECT_TRUE(library->getCounters().isEmpty());
    }
}

TEST_F(CountersRemainTest, OrdinaryCardsLoseCountersAsTheyLeave)
{
    startGame();
    Server_Card *grave = movedWithCounters("Test Bear", ZoneNames::GRAVE);
    ASSERT_NE(grave, nullptr);
    EXPECT_TRUE(grave->getCounters().isEmpty());
}

TEST_F(CountersRemainTest, ACopyOfTheCardKeepsItsCounters)
{
    startGame();
    Server_Card *grave = movedWithCounters("Test Bear", ZoneNames::GRAVE,
                                           [](Server_Card *c) { c->setCopyOf(QStringLiteral("Test Remainer")); });
    ASSERT_NE(grave, nullptr);
    EXPECT_EQ(grave->getCounters().value(0), 2);
}

TEST_F(CountersRemainTest, TheCardCopyingAnotherCardLosesItsCounters)
{
    startGame();
    Server_Card *grave = movedWithCounters("Test Remainer", ZoneNames::GRAVE,
                                           [](Server_Card *c) { c->setCopyOf(QStringLiteral("Test Bear")); });
    ASSERT_NE(grave, nullptr);
    EXPECT_TRUE(grave->getCounters().isEmpty());
}

TEST_F(CountersRemainTest, AFaceDownPermanentLosesItsCounters)
{
    startGame();
    Server_Card *grave =
        movedWithCounters("Test Remainer", ZoneNames::GRAVE, [](Server_Card *c) { c->setFaceDown(true); });
    ASSERT_NE(grave, nullptr);
    EXPECT_TRUE(grave->getCounters().isEmpty());
}

TEST_F(CountersRemainTest, APermanentThatLostItsAbilitiesLosesItsCounters)
{
    startGame();
    ASSERT_NE(put(players[0], QStringLiteral("Test Humility")), nullptr);
    Server_Card *grave = movedWithCounters("Test Remainer", ZoneNames::GRAVE);
    ASSERT_NE(grave, nullptr);
    EXPECT_TRUE(grave->getCounters().isEmpty());
}

TEST_F(CountersRemainTest, TheKeptCountersAreAnnouncedToClientsAfterTheMove)
{
    startGame();
    Server_Card *card = put(players[0], QStringLiteral("Test Remainer"));
    ASSERT_NE(card, nullptr);
    ASSERT_TRUE(card->setCounter(0, 2));
    CardToMove move;
    move.set_card_id(card->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->moveCard(ges, zone(players[0], ZoneNames::TABLE), {&move}, zone(players[0], ZoneNames::GRAVE),
                                   0, 0),
              Response::RespOk);
    Server_Card *grave = zone(players[0], ZoneNames::GRAVE)->getCards().last();
    int announced = 0;
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_SetCardCounter::ext)) {
            const Event_SetCardCounter &counter = event.GetExtension(Event_SetCardCounter::ext);
            EXPECT_EQ(counter.zone_name(), std::string(ZoneNames::GRAVE));
            EXPECT_EQ(counter.card_id(), grave->getId());
            EXPECT_EQ(counter.counter_value(), 2);
            ++announced;
        }
    }
    EXPECT_EQ(announced, 1);
}

TEST_F(CountersRemainTest, AbilityLossIsReadBeforeTheBatchLeavesWhicheverCardMovesFirst)
{
    startGame();
    Server_Card *humility = put(players[0], QStringLiteral("Test Humility"));
    Server_Card *remainer = put(players[0], QStringLiteral("Test Remainer"));
    ASSERT_NE(humility, nullptr);
    ASSERT_NE(remainer, nullptr);
    ASSERT_TRUE(remainer->setCounter(0, 2));
    CardToMove first;
    first.set_card_id(humility->getId());
    CardToMove second;
    second.set_card_id(remainer->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->moveCard(ges, zone(players[0], ZoneNames::TABLE), {&first, &second},
                                   zone(players[0], ZoneNames::GRAVE), 0, 0),
              Response::RespOk);
    for (Server_Card *card : zone(players[0], ZoneNames::GRAVE)->getCards()) {
        if (card->getName() == QLatin1String("Test Remainer")) {
            EXPECT_TRUE(card->getCounters().isEmpty());
        }
    }
}
