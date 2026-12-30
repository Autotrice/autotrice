/** @file delayed_trigger_number_test.cpp
 *  @brief DelayedTrigger RememberNumber$ read by a Phase trigger's mana effect: DelayedTrigger RememberNumber$ read by
 * a Phase trigger's mana effect Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_effect_statics.h"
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
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (this test is in grouped-tests.cmake).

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
    {"drain",
     "Name:Test Drain\nManaCost:U U\nTypes:Instant\n"
     "A:SP$ Counter | TargetType$ Spell | ValidTgts$ Card | RememberCounteredCMC$ True | SubAbility$ DBDelay\n"
     "SVar:DBDelay:DB$ DelayedTrigger | Mode$ Phase | Phase$ Main1 | ValidPlayer$ You | RememberNumber$ True | "
     "Execute$ TrigMana | SubAbility$ DBCleanup\n"
     "SVar:TrigMana:DB$ Mana | Produced$ C | Amount$ X\n"
     "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
     "SVar:X:Count$RememberedNumber\n"},
    // Mana Sculpt's shape (#2267): the bare ConditionPresent$ reads my battlefield, not the countered spell it carries.
    {"sculpt",
     "Name:Test Sculpt\nManaCost:1 U U\nTypes:Instant\n"
     "A:SP$ Counter | TargetType$ Spell | ValidTgts$ Card | RememberCountered$ True | RememberCounteredCMC$ True | "
     "SubAbility$ DBDelay\n"
     "SVar:DBDelay:DB$ DelayedTrigger | Mode$ Phase | Phase$ Main1 | ValidPlayer$ You | RememberNumber$ True | "
     "ConditionPresent$ Wizard.YouCtrl | RememberObjects$ RememberedLKI | Execute$ TrigMana | SubAbility$ DBCleanup\n"
     "SVar:TrigMana:DB$ Mana | Produced$ C | Amount$ X\n"
     "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
     "SVar:X:Count$RememberedNumber\n"},
    {"wizard", "Name:Test Wizard\nManaCost:1 U\nTypes:Creature Human Wizard\nPT:1/1\n"},
    {"big", "Name:Test Big\nManaCost:2 R R\nTypes:Sorcery\n"},
    {"small", "Name:Test Small\nManaCost:1\nTypes:Sorcery\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (const char *name : {"Test Drain", "Test Drain", "Test Sculpt", "Test Wizard", "Test Big", "Test Small"}) {
        deck.addCard(name, "main");
    }
    return deck.writeToString_Native().toStdString();
}

class DelayedTriggerNumberTest : public ::testing::Test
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

    void startGame(bool commander = false, bool automate = true)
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
                          .commanderRules = commander,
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
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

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
                            return moved;
                        }
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    static QString noticeText(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                return QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
            }
        }
        return {};
    }

    static int pool(Server_Player *player)
    {
        int total = 0;
        for (const Server_Counter *c : player->getCounters()) {
            if (c->getName() == QLatin1String("x")) {
                total += c->getCount();
            }
        }
        return total;
    }

    static Server_Card *firstOffer(Server_Player *player)
    {
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                return card;
            }
        }
        return nullptr;
    }

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, const Server_Card *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(target->getZone()->getName().toStdString());
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    /// Players[0] counters players[1]'s @p victim with Test Drain; returns the countering resolve's result.
    Response::ResponseCode counter(const char *victim, GameEventStorage &ges)
    {
        Server_Card *target = put(players[1], victim, ZoneNames::STACK);
        Server_Card *drain = put(players[0], "Test Drain", ZoneNames::STACK);
        EXPECT_EQ(arrow(players[0], drain, target), Response::RespOk);
        return resolve(players[0], drain, ges);
    }

    /// Players[0] counters players[1]'s Test Big with Test Sculpt; returns the countering resolve's result.
    Response::ResponseCode sculpt(GameEventStorage &ges)
    {
        Server_Card *target = put(players[1], "Test Big", ZoneNames::STACK);
        Server_Card *spell = put(players[0], "Test Sculpt", ZoneNames::STACK);
        EXPECT_EQ(arrow(players[0], spell, target), Response::RespOk);
        return resolve(players[0], spell, ges);
    }
};

TEST_F(DelayedTriggerNumberTest, CounteredManaValueIsPaidAsColourlessAtTheNextMainPhase)
{
    startGame();
    GameEventStorage ges;
    ASSERT_EQ(counter("Test Big", ges), Response::RespOk) << noticeText(ges).toStdString();
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    ASSERT_TRUE(game->getEffectStatics()[0].delayed);
    ASSERT_TRUE(game->getEffectStatics()[0].rememberedNumber.has_value());
    EXPECT_EQ(*game->getEffectStatics()[0].rememberedNumber, 4);
    EXPECT_EQ(firstOffer(players[0]), nullptr) << "nothing fires before the phase";

    game->setActivePhase(3);
    Server_Card *offer = firstOffer(players[0]);
    ASSERT_NE(offer, nullptr);
    GameEventStorage ges2;
    ASSERT_EQ(resolve(players[0], offer, ges2), Response::RespOk) << noticeText(ges2).toStdString();
    EXPECT_EQ(pool(players[0]), 4);
    EXPECT_EQ(pool(players[1]), 0);
}

TEST_F(DelayedTriggerNumberTest, EachCounteredSpellCarriesItsOwnNumberAndFiresOnce)
{
    startGame();
    GameEventStorage ges;
    ASSERT_EQ(counter("Test Small", ges), Response::RespOk);
    ASSERT_EQ(counter("Test Big", ges), Response::RespOk);
    ASSERT_EQ(game->getEffectStatics().size(), 2);
    game->setActivePhase(3);
    int offers = 0;
    for (const Server_Card *card : zone(players[0], ZoneNames::STACK)->getCards()) {
        offers += card->isOfferedTrigger() ? 1 : 0;
    }
    EXPECT_EQ(offers, 2);
    while (Server_Card *offer = firstOffer(players[0])) {
        GameEventStorage g;
        ASSERT_EQ(resolve(players[0], offer, g), Response::RespOk) << noticeText(g).toStdString();
    }
    EXPECT_EQ(pool(players[0]), 5);
    GameEventStorage g;
    game->recomputeStatics(g);
    EXPECT_TRUE(game->getEffectStatics().isEmpty()) << "the carried number is gone once the triggers fired";
    game->setActivePhase(9);
    EXPECT_EQ(firstOffer(players[0]), nullptr);
}

TEST_F(DelayedTriggerNumberTest, UndoResolveDropsTheRegistrationAndTheNumber)
{
    startGame();
    GameEventStorage ges;
    ASSERT_EQ(counter("Test Big", ges), Response::RespOk);
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    GameEventStorage g;
    ASSERT_EQ(undoResolve(players[0], g), Response::RespOk);
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
    game->setActivePhase(3);
    EXPECT_EQ(firstOffer(players[0]), nullptr);
    EXPECT_EQ(pool(players[0]), 0);
}

} // namespace

// #2267: a bare ConditionPresent$ is judged on the battlefield, not on the carried (countered) card. The countered
// spell is no Wizard of mine, but I control a Wizard: the mana is added.
TEST_F(DelayedTriggerNumberTest, ManaSculptReadsMyBattlefieldNotTheCounteredSpell)
{
    startGame();
    put(players[0], "Test Wizard", ZoneNames::TABLE);
    GameEventStorage ges;
    ASSERT_EQ(sculpt(ges), Response::RespOk) << noticeText(ges).toStdString();
    ASSERT_EQ(game->getEffectStatics().size(), 1) << "I control a Wizard when the delayed link resolves";
    ASSERT_TRUE(game->getEffectStatics()[0].delayed);

    game->setActivePhase(3);
    Server_Card *offer = firstOffer(players[0]);
    ASSERT_NE(offer, nullptr);
    GameEventStorage ges2;
    ASSERT_EQ(resolve(players[0], offer, ges2), Response::RespOk) << noticeText(ges2).toStdString();
    EXPECT_EQ(pool(players[0]), 4);
}

// `YouCtrl` is the caster: an opponent's Wizard doesn't count, and with none of mine nothing is registered.
TEST_F(DelayedTriggerNumberTest, ManaSculptWithoutMyWizardRegistersNothing)
{
    startGame();
    put(players[1], "Test Wizard", ZoneNames::TABLE);
    GameEventStorage ges;
    ASSERT_EQ(sculpt(ges), Response::RespOk) << noticeText(ges).toStdString();
    EXPECT_TRUE(game->getEffectStatics().isEmpty()) << "only the opponent controls a Wizard";
    game->setActivePhase(3);
    EXPECT_EQ(firstOffer(players[0]), nullptr);
    EXPECT_EQ(pool(players[0]), 0);
}
