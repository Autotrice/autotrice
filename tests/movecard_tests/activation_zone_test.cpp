/** @file activation_zone_test.cpp
 *  @brief Tests for Command_ActivateAbility (plan-stack-effects-and-abilities.md B, ACT-S2): an activated
 *         ability goes on the stack as an ability token that resolves through the ordinary resolver. Costs
 *         are advisory. Scripts are made-up cards in Forge syntax.
 *  @ingroup Tests
 */

#include "game/game_config.h"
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
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_create_token.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/protocol/pb/event_set_counter.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/response_card_support.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/response_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/mana_ability.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (every movecard test links it).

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
    {"channeler", "Name:Test Channeler\nManaCost:2\nTypes:Creature Test\nPT:1/1\n"
                  "A:AB$ GainLife | Cost$ 1 | ActivationZone$ Hand | LifeAmount$ 2\n"
                  "A:AB$ GainLife | Cost$ 1 | ActivationZone$ Graveyard,Exile | LifeAmount$ 3\n"
                  "A:AB$ GainLife | Cost$ 1 | LifeAmount$ 4\n"
                  "A:AB$ GainLife | Cost$ 1 | ActivationZone$ Command | LifeAmount$ 5\n"
                  "A:AB$ GainLife | Cost$ 1 | ActivationZone$ Hand,Exile | LifeAmount$ 7\n"
                  "A:AB$ GainLife | Cost$ 1 | ActivationPhases$ Upkeep->Main1,Main2->Cleanup | LifeAmount$ 8\n"
                  "A:AB$ GainLife | Cost$ 1 | PlayerTurn$ True | LifeAmount$ 9\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Channeler"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 25; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

QList<Event_GameLogNotice> noticesOf(const GameEventStorage &ges, Event_GameLogNotice::NoticeType type)
{
    QList<Event_GameLogNotice> result;
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_GameLogNotice::ext) &&
            event.GetExtension(Event_GameLogNotice::ext).notice_type() == type) {
            result.append(event.GetExtension(Event_GameLogNotice::ext));
        }
    }
    return result;
}

class ActivateAbilityTest : public ::testing::Test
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
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        server.library.addTokenScript("rg_a_heartwood",
                                      "Name:Heartwood\nManaCost:no cost\nColors:red,green\nTypes:Artifact Heartwood\n"
                                      "A:AB$ Mana | Cost$ T | Produced$ Combo R G | Amount$ 1 | SpellDescription$ Add "
                                      "{R} or {G}.\nOracle:{T}: Add {R} or {G}.\n");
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

    void startGame(bool automate = true)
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
                          .automateCardEffects = automate};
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

    static int pool(Server_Player *player, const QString &counterName)
    {
        for (const Server_Counter *c : player->getCounters()) {
            if (c->getName() == counterName) {
                return c->getCount();
            }
        }
        return -1;
    }

    static int totalPool(Server_Player *player)
    {
        int n = 0;
        for (const char *name : {"w", "u", "b", "r", "g", "x"}) {
            n += pool(player, QString::fromLatin1(name));
        }
        return n;
    }

    struct Tapped
    {
        Response::ResponseCode code;
        Response_TapForMana response;
        bool hasResponse = false;
    };

    static Tapped tap(Server_Player *player,
                      const Server_Card *card,
                      GameEventStorage &ges,
                      int ability = 0,
                      const QStringList &choice = {})
    {
        Command_TapForMana cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        cmd.set_ability_index(ability);
        for (const QString &c : choice) {
            cmd.add_choice(c.toStdString());
        }
        ResponseContainer rc(0);
        Tapped result;
        result.code = player->cmdTapForMana(cmd, rc, ges);
        if (auto *re = dynamic_cast<Response_TapForMana *>(rc.getResponseExtension())) {
            result.response = *re;
            result.hasResponse = true;
        }
        return result;
    }

    static Response::ResponseCode undoMana(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoMana cmd;
        ResponseContainer rc(0);
        return player->cmdUndoMana(cmd, rc, ges);
    }

    static QString reasonOf(const GameEventStorage &ges, Event_GameLogNotice::NoticeType type)
    {
        const auto notices = noticesOf(ges, type);
        return notices.isEmpty() ? QString() : QString::fromStdString(notices.first().reason());
    }
};


class ActivationZoneTest : public ActivateAbilityTest
{
protected:
    Server_Card *inZone(const char *zoneName)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            for (Server_Card *c : zone(players[0], from)->getCards()) {
                if (c->getName() != QLatin1String("Test Channeler")) {
                    continue;
                }
                if (qstrcmp(zoneName, ZoneNames::TABLE) == 0 || qstrcmp(zoneName, ZoneNames::HAND) == 0) {
                    if (qstrcmp(zoneName, ZoneNames::TABLE) == 0) {
                        return put(players[0], QStringLiteral("Test Channeler"));
                    }
                    if (qstrcmp(from, ZoneNames::HAND) == 0) {
                        return c;
                    }
                }
            }
        }
        // Not drawn: pull it from the library into the wanted zone.
        const QList<Server_Card *> cards = zone(players[0], ZoneNames::DECK)->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == QLatin1String("Test Channeler")) {
                CardToMove move;
                move.set_card_id(i);
                GameEventStorage ges;
                EXPECT_EQ(players[0]->moveCard(ges, zone(players[0], ZoneNames::DECK), {&move},
                                               zone(players[0], zoneName), 0, 0),
                          Response::RespOk);
                return zone(players[0], zoneName)->getCards().last();
            }
        }
        ADD_FAILURE() << "no channeler";
        return nullptr;
    }

    Response::ResponseCode activate(Server_Card *card, const char *zoneName, int index, GameEventStorage &ges)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(card->getId());
        cmd.set_zone(zoneName);
        cmd.set_ability_index(index);
        ResponseContainer rc(0);
        return players[0]->cmdActivateAbility(cmd, rc, ges);
    }

    Server_Card *stackTop()
    {
        const QList<Server_Card *> cards = zone(players[0], ZoneNames::STACK)->getCards();
        return cards.isEmpty() ? nullptr : cards.last();
    }
};

TEST_F(ActivationZoneTest, HandAbilityActivatesFromHandOnly)
{
    startGame();
    Server_Card *card = inZone(ZoneNames::HAND);
    ASSERT_NE(card, nullptr);
    GameEventStorage ges;
    EXPECT_EQ(activate(card, ZoneNames::HAND, 0, ges), Response::RespOk);
    EXPECT_NE(stackTop(), nullptr);
    GameEventStorage ges2;
    EXPECT_NE(activate(card, ZoneNames::HAND, 1, ges2), Response::RespOk); // graveyard/exile only
    EXPECT_NE(activate(card, ZoneNames::HAND, 2, ges2), Response::RespOk); // battlefield only
    EXPECT_NE(activate(card, ZoneNames::HAND, 3, ges2), Response::RespOk); // command zone: manual
}

TEST_F(ActivationZoneTest, GraveyardAndExileAbilityActivatesFromThere)
{
    startGame();
    Server_Card *grave = inZone(ZoneNames::GRAVE);
    ASSERT_NE(grave, nullptr);
    GameEventStorage ges;
    EXPECT_EQ(activate(grave, ZoneNames::GRAVE, 1, ges), Response::RespOk);
    GameEventStorage ges2;
    EXPECT_NE(activate(grave, ZoneNames::GRAVE, 0, ges2), Response::RespOk);
}

TEST_F(ActivationZoneTest, BattlefieldDefaultStillWorksAndZoneScriptsAreRefusedThere)
{
    startGame();
    Server_Card *card = inZone(ZoneNames::TABLE);
    ASSERT_NE(card, nullptr);
    GameEventStorage ges;
    EXPECT_EQ(activate(card, ZoneNames::TABLE, 2, ges), Response::RespOk);
    GameEventStorage ges2;
    EXPECT_NE(activate(card, ZoneNames::TABLE, 0, ges2), Response::RespOk);
    EXPECT_NE(activate(card, ZoneNames::TABLE, 1, ges2), Response::RespOk);
}

TEST_F(ActivationZoneTest, OtherZonesStayRefused)
{
    startGame();
    Server_Card *card = inZone(ZoneNames::HAND);
    ASSERT_NE(card, nullptr);
    GameEventStorage ges;
    EXPECT_EQ(activate(card, ZoneNames::DECK, 0, ges), Response::RespFunctionNotAllowed);
}

TEST_F(ActivationZoneTest, MultiZoneAbilityActivatesFromHand)
{
    startGame();
    Server_Card *card = inZone(ZoneNames::HAND);
    ASSERT_NE(card, nullptr);
    GameEventStorage ges;
    EXPECT_EQ(activate(card, ZoneNames::HAND, 4, ges), Response::RespOk);
    EXPECT_NE(stackTop(), nullptr);
}

TEST_F(ActivationZoneTest, MultiZoneAbilityActivatesFromExile)
{
    startGame();
    Server_Card *card = inZone(ZoneNames::HAND);
    ASSERT_NE(card, nullptr);
    CardToMove move;
    move.set_card_id(card->getId());
    GameEventStorage moved;
    ASSERT_EQ(players[0]->moveCard(moved, zone(players[0], ZoneNames::HAND), {&move},
                                   zone(players[0], ZoneNames::EXILE), 0, 0),
              Response::RespOk);
    GameEventStorage ges;
    EXPECT_EQ(activate(card, ZoneNames::EXILE, 4, ges), Response::RespOk);
    EXPECT_NE(stackTop(), nullptr);
}

// The end-of-turn phase stands for Forge's Cleanup (there is no separate cleanup phase here), so a
// Main2->Cleanup list allows the end step.
TEST_F(ActivationZoneTest, ActivationPhasesReadRangesIncludingCleanup)
{
    startGame();
    Server_Card *card = inZone(ZoneNames::TABLE);
    ASSERT_NE(card, nullptr);
    game->setActivePlayer(players[0]->getPlayerId());
    game->setActivePhase(10);
    GameEventStorage end;
    EXPECT_EQ(activate(card, ZoneNames::TABLE, 5, end), Response::RespOk);
}

TEST_F(ActivationZoneTest, ActivationPhasesRefuseOutsideTheirRange)
{
    startGame();
    Server_Card *card = inZone(ZoneNames::TABLE);
    ASSERT_NE(card, nullptr);
    game->setActivePlayer(players[0]->getPlayerId());
    game->setActivePhase(5);
    GameEventStorage combat;
    EXPECT_NE(activate(card, ZoneNames::TABLE, 5, combat), Response::RespOk);
}

TEST_F(ActivationZoneTest, PlayerTurnAbilityNeedsTheControllersTurn)
{
    startGame();
    Server_Card *card = inZone(ZoneNames::TABLE);
    ASSERT_NE(card, nullptr);
    game->setActivePlayer(players[0]->getPlayerId());
    game->setActivePhase(3);
    GameEventStorage own;
    EXPECT_EQ(activate(card, ZoneNames::TABLE, 6, own), Response::RespOk);
    game->setActivePlayer(players[1]->getPlayerId());
    GameEventStorage other;
    EXPECT_NE(activate(card, ZoneNames::TABLE, 6, other), Response::RespOk);
}

} // namespace
