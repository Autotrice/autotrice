/** @file durations_pump_test.cpp
 *  @brief Tests for DURATIONS-PUMP: Pump and PumpAll with Duration$ Permanent and UntilYourNextTurn. Made-up cards.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_granted_abilities.h"
#include "game/server_player.h"
#include "game/server_rules_support.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (this test is in grouped-tests.cmake).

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
    {"grow", "Name:Test Grow\nManaCost:1 G\nTypes:Instant\nA:SP$ Pump | ValidTgts$ Creature | NumAtt$ 2 | NumDef$ 2 | "
             "Duration$ Permanent\n"},
    {"stay", "Name:Test Stay\nManaCost:1 G\nTypes:Instant\nA:SP$ Pump | ValidTgts$ Creature | NumAtt$ 1 | NumDef$ 1 | "
             "KW$ Vigilance | Duration$ UntilYourNextTurn\n"},
    {"rally", "Name:Test Rally\nManaCost:1 G\nTypes:Instant\nA:SP$ PumpAll | ValidCards$ Creature.YouCtrl | NumAtt$ 1 "
              "| NumDef$ 1 | Duration$ UntilYourNextTurn\n"},
    {"combat", "Name:Test Combat\nManaCost:1 G\nTypes:Instant\nA:SP$ Pump | ValidTgts$ Creature | NumAtt$ 1 | NumDef$ "
               "1 | Duration$ UntilEndOfCombat\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"sprite", "Name:Test Sprite\nManaCost:1 U\nTypes:Creature Faerie\nPT:1/1\nK:Flying\n"},
    // CONT-BECOMES: enchanted permanent becomes a colorless land with a mana ability and loses its other types and
    // abilities.
    {"moon", "Name:Test Moon Aura\nManaCost:2 U\nTypes:Enchantment Aura\nK:Enchant:Creature\n"
             "S:Mode$ Continuous | AffectedDefined$ Enchanted | SetColor$ Colorless | AddType$ Land | "
             "RemoveCardTypes$ True | RemoveAllAbilities$ True | AddAbility$ ABMana\n"
             "SVar:ABMana:AB$ Mana | Cost$ T | Produced$ C\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Grow", "Test Stay", "Test Rally", "Test Combat", "Test Sprite", "Test Moon Aura"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 6; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class PumpDurationTest : public ::testing::Test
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

    static int life(Server_Player *player)
    {
        return player->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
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

    /// Attaches @p aura to @p host and recomputes the statics, as a client would.
    void attach(Server_Player *player, Server_Card *aura, Server_Card *host)
    {
        Command_AttachCard cmd;
        cmd.set_start_zone(ZoneNames::TABLE);
        cmd.set_card_id(aura->getId());
        cmd.set_target_player_id(host->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(ZoneNames::TABLE);
        cmd.set_target_card_id(host->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(player->cmdAttachCard(cmd, rc, ges), Response::RespOk);
        ges.sendToGame(game);
        game->recomputeStatics(ges);
    }

    static void moveByHand(Server_Player *player, Server_Card *card, Server_Player *to, const char *zone)
    {
        CardToMove move;
        move.set_card_id(card->getId());
        GameEventStorage ges;
        EXPECT_EQ(player->moveCard(ges, card->getZone(), {&move}, to->getZones().value(zone), 0, 0), Response::RespOk);
        ges.sendToGame(player->getGame());
    }
};

TEST_F(PumpDurationTest, SupportCheck)
{
    for (const char *line : {"SP$ Pump | ValidTgts$ Creature | NumAtt$ 2 | NumDef$ 2 | Duration$ Permanent",
                             "SP$ Pump | ValidTgts$ Creature | KW$ Vigilance | Duration$ UntilYourNextTurn",
                             "SP$ PumpAll | ValidCards$ Creature | NumAtt$ 1 | NumDef$ 1 | Duration$ UntilYourNextTurn",
                             "SP$ Pump | ValidTgts$ Creature | NumAtt$ 1 | Duration$ UntilEndOfCombat"}) {
        EXPECT_TRUE(rules::checkAbilityLink(rules::ScriptAbility::parse(line), false, nullptr).isEmpty()) << line;
    }
    EXPECT_FALSE(rules::checkAbilityLink(rules::ScriptAbility::parse(
                                             "SP$ Pump | ValidTgts$ Creature | NumAtt$ 1 | Duration$ UntilNextEndStep"),
                                         false, nullptr)
                     .isEmpty());
}

TEST_F(PumpDurationTest, PermanentSurvivesTurnsUndoRemovesIt)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Grow", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    game->recomputeStatics(ges);
    EXPECT_EQ(bear->getPT(), QString("4/4"));
    game->setActivePlayer(1);
    game->setActivePlayer(0);
    ASSERT_EQ(game->getEotBuffs().size(), 1);
    EXPECT_EQ(bear->getPT(), QString("4/4"));
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    game->recomputeStatics(ges);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
}

TEST_F(PumpDurationTest, UntilYourNextTurnLapsesAtYourUntap)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Stay", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    game->recomputeStatics(ges);
    EXPECT_EQ(bear->getPT(), QString("3/3"));
    game->setActivePlayer(1);
    ASSERT_EQ(game->getEotBuffs().size(), 1);
    EXPECT_EQ(bear->getPT(), QString("3/3"));
    game->setActivePlayer(0);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
    EXPECT_EQ(bear->getPT(), QString("2/2"));
}

TEST_F(PumpDurationTest, PumpAllUntilYourNextTurnAndUndo)
{
    startGame();
    Server_Card *a = put(players[0], "Test Bear", ZoneNames::TABLE);
    put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Rally", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    game->recomputeStatics(ges);
    EXPECT_EQ(game->getEotBuffs().size(), 2);
    EXPECT_EQ(a->getPT(), QString("3/3"));
    game->setActivePlayer(1);
    EXPECT_EQ(game->getEotBuffs().size(), 2);
    game->setActivePlayer(0);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
}

TEST_F(PumpDurationTest, MoonAuraBecomesALandWithAManaAbility)
{
    startGame();
    Server_Card *sprite = put(players[0], "Test Sprite", ZoneNames::TABLE);
    Server_Card *aura = put(players[0], "Test Moon Aura", ZoneNames::TABLE);
    attach(players[0], aura, sprite);
    const rules::CardFacts facts = serverrules::factsOf(server.library, sprite, true);
    EXPECT_TRUE(facts.types.contains(QStringLiteral("Land"))) << facts.types.join(' ').toStdString();
    EXPECT_FALSE(facts.types.contains(QStringLiteral("Creature"))) << facts.types.join(' ').toStdString();
    EXPECT_TRUE(facts.colors.isEmpty()) << facts.colors.join(' ').toStdString();
    EXPECT_EQ(grantedManaOf(game, server.library, sprite).lines.size(), 1);
    EXPECT_FALSE(combatKeywordsOf(server.library, sprite).contains(QStringLiteral("Flying")));
}

TEST_F(PumpDurationTest, TheAuraLeavingGivesTheCreatureBackItsTypesAndKeyword)
{
    startGame();
    Server_Card *sprite = put(players[0], "Test Sprite", ZoneNames::TABLE);
    Server_Card *aura = put(players[0], "Test Moon Aura", ZoneNames::TABLE);
    attach(players[0], aura, sprite);
    ASSERT_TRUE(serverrules::factsOf(server.library, sprite, true).types.contains(QStringLiteral("Land")));
    moveByHand(players[0], aura, players[0], ZoneNames::GRAVE);
    const rules::CardFacts facts = serverrules::factsOf(server.library, sprite, true);
    EXPECT_TRUE(facts.types.contains(QStringLiteral("Creature"))) << facts.types.join(' ').toStdString();
    EXPECT_FALSE(facts.types.contains(QStringLiteral("Land"))) << facts.types.join(' ').toStdString();
    EXPECT_TRUE(grantedManaOf(game, server.library, sprite).lines.isEmpty());
    EXPECT_TRUE(combatKeywordsOf(server.library, sprite).contains(QStringLiteral("Flying")));
}

} // namespace
