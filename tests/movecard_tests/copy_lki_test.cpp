/** @file copy_lki_test.cpp
 *  @brief CopyPermanent of a trigger's event card (COPY-LKI): the entering permanent, and last-known information once
 *         it has left. Made-up cards.
 *  @ingroup Tests
 */

#include "game/copy_origin.h"
#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_rules_support.h"
#include "movecard_test_fixture.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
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

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

using movecard_test::LowestRng;

using movecard_test::QuietUserInterface;

using movecard_test::ScriptedServer;

const char *kScripts[][2] = {
    {"mirror", "Name:Test Mirror\nManaCost:2 U\nTypes:Enchantment\n"
               "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Creature.YouCtrl+!token | "
               "TriggerZones$ Battlefield | Execute$ TrigCopy | TriggerDescription$ Copy it.\n"
               "SVar:TrigCopy:DB$ CopyPermanent | Defined$ TriggeredCardLKICopy\n"},
    {"phoenix", "Name:Test Phoenix\nManaCost:3\nTypes:Creature Bird\nPT:3/3\n"
                "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Card.Self+!token | "
                "Execute$ DBCopy | TriggerDescription$ Copy it.\n"
                "SVar:DBCopy:DB$ CopyPermanent | Defined$ TriggeredCardLKICopy\n"},
    {"urn", "Name:Test Urn\nManaCost:2\nTypes:Artifact\n"
            "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Creature.YouCtrl | "
            "TriggerZones$ Battlefield | Execute$ DBCopy | TriggerDescription$ Copy it.\n"
            "SVar:DBCopy:DB$ CopyPermanent | Defined$ TriggeredCardLKICopy\n"},
    {"ratadrabik_of_urborg",
     "Name:Ratadrabik of Urborg\nManaCost:2 W B\nTypes:Legendary Creature Zombie "
     "Wizard\nPT:3/3\nK:Vigilance\nK:Ward:2\n"
     "S:Mode$ Continuous | Affected$ Zombie.YouCtrl+Other | AddKeyword$ Vigilance | Description$ Other Zombies you "
     "control have vigilance.\n"
     "T:Mode$ ChangesZone | ValidCard$ Creature.Legendary+Other+YouCtrl | Origin$ Battlefield | Destination$ Graveyard "
     "| TriggerZones$ Battlefield | Execute$ DBCopy | TriggerDescription$ Whenever another legendary creature you "
     "control dies, create a token that's a copy of that creature, except it's not legendary and it's a 2/2 black "
     "Zombie in addition to its other colors and types.\n"
     "SVar:DBCopy:DB$ CopyPermanent | Defined$ TriggeredCardLKICopy | NonLegendary$ True | SetPower$ 2 | SetToughness$ "
     "2 | AddTypes$ Zombie | AddColors$ Black\n"},
    {"legend_host", "Name:Test Legend Host\nManaCost:1 G\nTypes:Legendary Creature Bear\nPT:2/2\n"},
    {"legend_mutator",
     "Name:Test Legend Mutator\nManaCost:3 G\nTypes:Legendary Creature Beast\nPT:5/5\nK:Mutate:2 G\nK:Flying\n"},
    {"sacmirror", "Name:Test Sacrifice Mirror\nManaCost:2\nTypes:Artifact\n"
                  "T:Mode$ Sacrificed | ValidCard$ Creature.YouCtrl | TriggerZones$ Battlefield | Execute$ DBCopy | "
                  "TriggerDescription$ Copy it.\n"
                  "SVar:DBCopy:DB$ CopyPermanent | Defined$ TriggeredCardLKICopy\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Mirror", "Test Phoenix", "Test Urn", "Test Bear", "Test Bear", "Ratadrabik of Urborg", "Test Legend Host",
          "Test Legend Mutator", "Test Sacrifice Mirror"}) {
        deck.addCard(name, "main");
    }
    return deck.writeToString_Native().toStdString();
}

class CopyTest : public ::testing::Test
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
    Server_Card *put(Server_Player *player, const QString &name, const char *zone)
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
                Server_Card *moved = to->getCards().last();
                game->offerTriggers(ges);
                return moved;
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

    void send(Server_Player *player, Server_Card *card, const char *zone)
    {
        Server_CardZone *from = card->getZone();
        CardToMove move;
        move.set_card_id(card->getId());
        GameEventStorage ges;
        ASSERT_EQ(player->moveCard(ges, from, {&move}, player->getZones().value(zone), 0, 0), Response::RespOk);
        game->offerTriggers(ges);
    }

    static Server_Card *onStack(Server_Player *player)
    {
        const auto cards = player->getZones().value(ZoneNames::STACK)->getCards();
        return cards.isEmpty() ? nullptr : cards.last();
    }

    static void expectOneToken(Server_Player *player, const QString &name, const QString &pt)
    {
        int tokens = 0;
        for (const Server_Card *card : player->getZones().value(ZoneNames::TABLE)->getCards()) {
            if (card->getCopyOf() == name) {
                ++tokens;
                EXPECT_EQ(card->getPT(), pt);
            }
        }
        EXPECT_EQ(tokens, 1);
    }
};

TEST_F(CopyTest, SupportNeedsATriggerThatSuppliesTheCard)
{
    const auto line = rules::ScriptAbility::parse("DB$ CopyPermanent | Defined$ TriggeredCardLKICopy");
    EXPECT_FALSE(rules::checkAbilityLink(line, false, nullptr).isEmpty());
    for (const char *name : {"Test Mirror", "Test Phoenix"}) {
        const auto found = server.library.find(name);
        ASSERT_TRUE(static_cast<bool>(found));
        const rules::FaceSupport support = rules::checkSupport(found.script->faces[found.face]);
        for (const rules::AbilitySupport &ability : support.abilities) {
            EXPECT_TRUE(ability.reasons.isEmpty()) << ability.reasons.join(',').toStdString();
        }
        EXPECT_TRUE(support.anythingAutomated(found.script->faces[found.face]));
    }
}

TEST_F(CopyTest, CopiesTheEnteringPermanentAndUndoRemovesTheToken)
{
    startGame();
    put(players[0], "Test Mirror", ZoneNames::TABLE);
    put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *trigger = onStack(players[0]);
    ASSERT_NE(trigger, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], trigger, ges), Response::RespOk) << refusalOf(ges).toStdString();
    expectOneToken(players[0], "Test Bear", "2/2");
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 1);
}

TEST_F(CopyTest, CopiesAnEnteringPermanentThatHasLeft)
{
    startGame();
    put(players[0], "Test Mirror", ZoneNames::TABLE);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *trigger = onStack(players[0]);
    ASSERT_NE(trigger, nullptr);
    send(players[0], bear, ZoneNames::EXILE);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], trigger, ges), Response::RespOk) << refusalOf(ges).toStdString();
    expectOneToken(players[0], "Test Bear", "2/2");
}

TEST_F(CopyTest, CopiesItselfFromLastKnownInformationWhenItDies)
{
    startGame();
    Server_Card *phoenix = put(players[0], "Test Phoenix", ZoneNames::TABLE);
    send(players[0], phoenix, ZoneNames::GRAVE);
    Server_Card *trigger = onStack(players[0]);
    ASSERT_NE(trigger, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], trigger, ges), Response::RespOk) << refusalOf(ges).toStdString();
    expectOneToken(players[0], "Test Phoenix", "3/3");
}

TEST_F(CopyTest, ADeadCopyIsCopiedAsItLastWas)
{
    startGame();
    put(players[0], "Test Urn", ZoneNames::TABLE);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    bear->setCopyOf("Test Phoenix");
    send(players[0], bear, ZoneNames::GRAVE);
    Server_Card *trigger = onStack(players[0]);
    ASSERT_NE(trigger, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], trigger, ges), Response::RespOk) << refusalOf(ges).toStdString();
    expectOneToken(players[0], "Test Phoenix", "3/3");
}

// #4793 (CR 608.2h): The Eleventh Hour's token, a legendary Alien named Prisoner Zero, and a legendary token made from
// a token script die beside Ratadrabik. A token stops existing, so only the record can say what it was.
TEST_F(CopyTest, RatadrabikCopiesADeadToken)
{
    startGame();
    server.library.addTokenScript("test_legend_token", "Name:Test Legend Token\nManaCost:no cost\nColors:red\n"
                                                       "Types:Legendary Creature Goblin\nPT:4/4\nOracle:\n");
    put(players[0], "Ratadrabik of Urborg", ZoneNames::TABLE);
    Server_CardZone *table = players[0]->getZones().value(ZoneNames::TABLE);
    for (const bool alien : {true, false}) {
        SCOPED_TRACE(alien ? "token copy" : "script token");
        GameEventStorage made;
        Server_Card *token = players[0]->createTokenCard(
            table,
            alien ? TokenCardRef("Test Bear") : TokenCardRef("Test Legend Token", QString(), "test_legend_token"), 0, 0,
            QString(), true, made, false, "g", alien ? "2/2" : "4/4");
        if (alien) {
            CardRulesState::CopyMods mods;
            mods.newName = "Prisoner Zero";
            mods.setsCreatureTypes = true;
            mods.creatureTypes = QStringList{"Alien"};
            mods.addTypes = QStringList{"Legendary"};
            token->setCopyOf("Test Bear");
            token->setCopyMods(mods);
        }
        send(players[0], token, ZoneNames::GRAVE);
        ASSERT_EQ(table->getCards().size(), 1) << "Ratadrabik alone";
        Server_Card *trigger = onStack(players[0]);
        ASSERT_NE(trigger, nullptr);
        ASSERT_TRUE(trigger->getOfferedEvent().cardCopyOrigin);
        GameEventStorage ges;
        ASSERT_EQ(resolve(players[0], trigger, ges), Response::RespOk) << refusalOf(ges).toStdString();
        ASSERT_EQ(table->getCards().size(), 2);
        const Server_Card *zombie = table->getCards().last();
        rules::CardFacts facts = serverrules::factsOf(server.library, zombie, true);
        facts.types.sort();
        facts.colors.sort();
        EXPECT_EQ(facts.types,
                  alien ? QStringList({"Alien", "Creature", "Zombie"}) : QStringList({"Creature", "Goblin", "Zombie"}));
        EXPECT_EQ(facts.colors, alien ? QStringList({"Black", "Green"}) : QStringList({"Black", "Red"}));
        EXPECT_EQ(alien ? facts.name : zombie->getCopyOf(),
                  alien ? QString("Prisoner Zero") : QString("Test Legend Token"));
        EXPECT_EQ(zombie->getPT(), QString("2/2"));
        ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
        EXPECT_EQ(table->getCards().size(), 1);
        ASSERT_NE(onStack(players[0]), nullptr) << "the trigger is back";
        ASSERT_TRUE(onStack(players[0])->getOfferedEvent().cardCopyOrigin);
        GameEventStorage again;
        ASSERT_EQ(resolve(players[0], onStack(players[0]), again), Response::RespOk) << refusalOf(again).toStdString();
        ASSERT_EQ(table->getCards().size(), 2);
        send(players[0], table->getCards().last(), ZoneNames::EXILE);
    }
}

// A merged permanent has the top card's values and every card's abilities (CR 702.140e), which a copy can't name: the
// token would be one card of the two, whichever is on top.
TEST_F(CopyTest, ADeadMergedPermanentIsNotCopiedAsOneOfItsCards)
{
    for (const bool sacrificed : {false, true}) {
        for (const bool over : {true, false}) {
            SCOPED_TRACE(std::string(sacrificed ? "sacrificed" : "died") + (over ? ", host below" : ", host on top"));
            startGame();
            put(players[0], sacrificed ? "Test Sacrifice Mirror" : "Ratadrabik of Urborg", ZoneNames::TABLE);
            Server_Card *host = put(players[0], "Test Legend Host", ZoneNames::TABLE);
            Server_Card *mutator = put(players[0], "Test Legend Mutator", ZoneNames::HAND);
            QString why;
            ASSERT_TRUE(serverrules::mergeCardInto(game, server.library, host, mutator, over, &why))
                << why.toStdString();
            CopyOrigin origin;
            EXPECT_FALSE(effecthandlers::copyOriginOf(server.library, host, origin).isEmpty()) << "nor while there";
            if (sacrificed) {
                game->noteSacrificed(host, players[0]->getPlayerId());
            }
            send(players[0], host, ZoneNames::GRAVE);
            Server_Card *trigger = onStack(players[0]);
            ASSERT_NE(trigger, nullptr);
            GameEventStorage ges;
            EXPECT_NE(resolve(players[0], trigger, ges), Response::RespOk);
            EXPECT_TRUE(refusalOf(ges).contains("merged")) << refusalOf(ges).toStdString();
            EXPECT_EQ(players[0]->getZones().value(ZoneNames::TABLE)->getCards().size(), 1) << "no token";
            delete game;
            game = nullptr;
        }
    }
}

} // namespace
