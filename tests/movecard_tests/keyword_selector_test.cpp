/** @file keyword_selector_test.cpp
 *  @brief KEYWORD-FACTS: `withFlying` / `withoutFlying` in a selector read a battlefield permanent's CURRENT keywords
 *         (printed, until-end-of-turn grants, counters, statics, suspected) rather than the printed ones.
 *         Scripts are made-up cards in Forge syntax.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_card_effects.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_keyword_statics.h"
#include "game/server_player.h"
#include "game/server_pt_statics.h"
#include "game/server_rules_support.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/valid_selector.h>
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
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"eagle", "Name:Test Eagle\nManaCost:1 W\nTypes:Creature Bird\nPT:1/1\nK:Flying\n"},
    {"anthem", "Name:Test Anthem\nManaCost:2 W\nTypes:Enchantment\n"
               "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddKeyword$ Flying\n"},
    {"favor", "Name:Test Favor\nManaCost:2 W\nTypes:Enchantment\n"
              "S:Mode$ Continuous | Affected$ Creature.YouCtrl+withFlying | AddPower$ 1 | AddToughness$ 1\n"},
    {"gale", "Name:Test Gale\nManaCost:2 W\nTypes:Enchantment\n"
             "S:Mode$ Continuous | Affected$ Creature.YouCtrl+withFlying | AddKeyword$ Haste\n"},
    {"calm", "Name:Test Calm\nManaCost:2 W\nTypes:Enchantment\n"
             "S:Mode$ Continuous | Affected$ Creature.YouCtrl+withoutFlying | AddKeyword$ Haste\n"},
    {"loopa", "Name:Test Loop A\nManaCost:2\nTypes:Enchantment\n"
              "S:Mode$ Continuous | Affected$ Creature.withFlying | AddKeyword$ Reach\n"},
    {"loopb", "Name:Test Loop B\nManaCost:2\nTypes:Enchantment\n"
              "S:Mode$ Continuous | Affected$ Creature.withReach | AddKeyword$ Flying\n"},
    {"warding", "Name:Test Warding\nManaCost:2 W\nTypes:Enchantment\n"
                "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddKeyword$ Ward:Sacrifice a creature\n"},
    {"plummet", "Name:Test Plummet\nManaCost:G\nTypes:Instant\nA:SP$ Destroy | ValidTgts$ Creature.withFlying\n"},
    {"gust", "Name:Test Gust\nManaCost:G\nTypes:Sorcery\nA:SP$ DestroyAll | ValidCards$ Creature.withFlying\n"},
    {"watcher", "Name:Test Watcher\nManaCost:B\nTypes:Creature Vampire\nPT:0/1\n"
                "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Creature.withFlying | "
                "TriggerZones$ Battlefield | Execute$ TrigDraw | TriggerDescription$ Whenever a flyer dies, draw.\n"
                "SVar:TrigDraw:DB$ Draw | NumCards$ 1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Bear", "Test Bear", "Test Eagle", "Test Anthem", "Test Anthem", "Test Favor", "Test Gale",
          "Test Calm", "Test Loop A", "Test Loop B", "Test Warding", "Test Plummet", "Test Plummet", "Test Gust",
          "Test Watcher"}) {
        deck.addCard(name, "main");
    }
    return deck.writeToString_Native().toStdString();
}

class KeywordSelectorTest : public ::testing::Test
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

    void startGame(int seats = 2)
    {
        GameConfig config{.creatorInfo = users[0],
                          .gameId = 1,
                          .description = QString(),
                          .password = QString(),
                          .maxPlayers = seats,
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
        for (int i = 0; i < seats; ++i) {
            game->addPlayer(uis[i], rc, GameRoleInfo{}, false);
        }
        const auto all = game->getPlayers();
        for (int i = 0; i < seats; ++i) {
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

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    Response::ResponseCode send(Server_Player *player, const GameCommand &command, GameEventStorage &ges)
    {
        return player->processGameCommand(command, rc, ges);
    }

    Server_Card *move(Server_Player *player, Server_Card *card, const char *toZone)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(card->getZone()->getName().toStdString());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(toZone);
        cmd->set_x(0);
        cmd->set_y(0);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        const QList<Server_Card *> before = zone(player, toZone)->getCards();
        GameEventStorage ges;
        EXPECT_EQ(send(player, command, ges), Response::RespOk);
        for (Server_Card *moved : zone(player, toZone)->getCards()) {
            if (!before.contains(moved)) {
                return moved;
            }
        }
        return nullptr;
    }

    /// Takes the first card called @p name from hand or library to @p to.
    Server_Card *put(Server_Player *player, const QString &name, const char *to)
    {
        Server_Card *inHand = nullptr;
        for (Server_Card *card : zone(player, ZoneNames::HAND)->getCards()) {
            if (card->getName() == name) {
                inHand = card;
                break;
            }
        }
        if (!inHand) {
            const QList<Server_Card *> deck = zone(player, ZoneNames::DECK)->getCards();
            for (int i = 0; i < deck.size() && !inHand; ++i) {
                if (deck[i]->getName() == name) {
                    const QList<Server_Card *> before = zone(player, ZoneNames::HAND)->getCards();
                    CardToMove cardMove;
                    cardMove.set_card_id(i);
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, zone(player, ZoneNames::DECK), {&cardMove},
                                               zone(player, ZoneNames::HAND), 0, 0),
                              Response::RespOk);
                    for (Server_Card *moved : zone(player, ZoneNames::HAND)->getCards()) {
                        if (!before.contains(moved)) {
                            inHand = moved;
                        }
                    }
                }
            }
        }
        if (!inHand) {
            ADD_FAILURE() << "no " << name.toStdString();
            return nullptr;
        }
        return move(player, inHand, to);
    }

    /// Casts @p spell for @p caster (an arrow to @p target when given) and resolves it; true when it resolved.
    bool cast(Server_Player *caster, const QString &spell, Server_Card *target)
    {
        Server_Card *onStack = put(caster, spell, ZoneNames::STACK);
        if (!onStack) {
            return false;
        }
        if (target) {
            Command_CreateArrow arrowCmd;
            arrowCmd.set_start_player_id(caster->getPlayerId());
            arrowCmd.set_start_zone(ZoneNames::STACK);
            arrowCmd.set_start_card_id(onStack->getId());
            arrowCmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
            arrowCmd.set_target_zone(ZoneNames::TABLE);
            arrowCmd.set_target_card_id(target->getId());
            GameEventStorage arrowGes;
            EXPECT_EQ(caster->cmdCreateArrow(arrowCmd, rc, arrowGes), Response::RespOk);
        }
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(onStack->getId());
        GameEventStorage ges;
        send(caster, command, ges);
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext) &&
                event.GetExtension(Event_GameLogNotice::ext).notice_type() == Event_GameLogNotice::CARD_RESOLVED) {
                return true;
            }
        }
        return false;
    }

    rules::Match match(const QString &selector, const Server_Card *card)
    {
        const bool mine = card->getZone() && card->getZone()->getPlayer() == players[0];
        return rules::ValidSelector::parse(selector).matches(serverrules::factsOf(server.library, card, mine));
    }

    bool has(const Server_Card *card, const QString &keyword, bool *unknown = nullptr)
    {
        return combatKeywordsOf(server.library, card, unknown).contains(keyword);
    }

    static int offerCount(Server_Player *player)
    {
        int n = 0;
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            n += card->isOfferedTrigger() ? 1 : 0;
        }
        return n;
    }

    void recompute()
    {
        GameEventStorage ges;
        recomputePtStatics(game, server.library, ges);
    }

    EndOfTurnBuff buff(const Server_Card *card, const QStringList &add, const QStringList &remove = {})
    {
        EndOfTurnBuff b;
        b.targetPlayerId = card->getZone()->getPlayer()->getPlayerId();
        b.targetCardId = card->getId();
        b.addKeywords = add;
        b.removeKeywords = remove;
        return b;
    }
};

TEST_F(KeywordSelectorTest, PrintedKeywordsUnchanged)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *eagle = put(players[0], "Test Eagle", ZoneNames::TABLE);
    EXPECT_EQ(match("Creature.withFlying", eagle), rules::Match::Yes);
    EXPECT_EQ(match("Creature.withoutFlying", eagle), rules::Match::No);
    EXPECT_EQ(match("Creature.withFlying", bear), rules::Match::No);
    EXPECT_EQ(match("Creature.withoutFlying", bear), rules::Match::Yes);
}

TEST_F(KeywordSelectorTest, GrantedFlyingCountsForAPtStatic)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    put(players[0], "Test Favor", ZoneNames::TABLE);
    recompute();
    EXPECT_EQ(bear->getPT(), QString("2/2"));
    Server_Card *anthem = put(players[0], "Test Anthem", ZoneNames::TABLE);
    recompute();
    EXPECT_EQ(bear->getPT(), QString("3/3"));
    move(players[0], anthem, ZoneNames::GRAVE);
    recompute();
    EXPECT_EQ(bear->getPT(), QString("2/2"));
}

TEST_F(KeywordSelectorTest, GrantedFlyingCountsForAKeywordStatic)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    put(players[0], "Test Gale", ZoneNames::TABLE); // first on the board: pass order must not matter
    bool unknown = false;
    EXPECT_FALSE(has(bear, "Haste", &unknown));
    EXPECT_FALSE(unknown);
    put(players[0], "Test Anthem", ZoneNames::TABLE);
    EXPECT_TRUE(has(bear, "Flying"));
    EXPECT_TRUE(has(bear, "Haste", &unknown));
    EXPECT_FALSE(unknown);
}

TEST_F(KeywordSelectorTest, PumpedFlyingCounts)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    EXPECT_EQ(match("Creature.withFlying", bear), rules::Match::No);
    game->addEotBuffs({buff(bear, {"Flying"})});
    EXPECT_EQ(match("Creature.withFlying", bear), rules::Match::Yes);
    game->nextTurn();
    EXPECT_EQ(match("Creature.withFlying", bear), rules::Match::No);
}

TEST_F(KeywordSelectorTest, RemovedFlyingStopsCounting)
{
    startGame();
    Server_Card *eagle = put(players[0], "Test Eagle", ZoneNames::TABLE);
    game->addEotBuffs({buff(eagle, {}, {"Flying"})});
    EXPECT_EQ(match("Creature.withFlying", eagle), rules::Match::No);
    EXPECT_EQ(match("Creature.withoutFlying", eagle), rules::Match::Yes);
}

TEST_F(KeywordSelectorTest, SuspectedCountsAsMenace)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    EXPECT_EQ(match("Creature.withMenace", bear), rules::Match::No);
    bear->setSuspected(true);
    EXPECT_EQ(match("Creature.withMenace", bear), rules::Match::Yes);
}

TEST_F(KeywordSelectorTest, FlyingCounterCounts)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_TRUE(bear->setCounterByType("flying", 1));
    EXPECT_EQ(match("Creature.withFlying", bear), rules::Match::Yes);
}

TEST_F(KeywordSelectorTest, WithoutFlyingStopsMatching)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    EXPECT_EQ(match("Creature.withoutFlying", bear), rules::Match::Yes);
    put(players[0], "Test Anthem", ZoneNames::TABLE);
    EXPECT_EQ(match("Creature.withoutFlying", bear), rules::Match::No);
}

TEST_F(KeywordSelectorTest, TargetWithFlyingAcceptsAGrantedFlyer)
{
    startGame();
    Server_Card *plain = put(players[1], "Test Bear", ZoneNames::TABLE);
    EXPECT_FALSE(cast(players[0], "Test Plummet", plain));
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCards().size(), 1);
    put(players[1], "Test Anthem", ZoneNames::TABLE);
    EXPECT_TRUE(cast(players[0], "Test Plummet", plain));
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCards().size(), 1); // only the anthem is left
}

TEST_F(KeywordSelectorTest, DestroyAllWithFlyingHitsAGrantedFlyer)
{
    startGame();
    put(players[0], "Test Anthem", ZoneNames::TABLE);
    put(players[0], "Test Bear", ZoneNames::TABLE);
    put(players[1], "Test Bear", ZoneNames::TABLE);
    put(players[1], "Test Eagle", ZoneNames::TABLE);
    EXPECT_TRUE(cast(players[0], "Test Gust", nullptr));
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 1); // the anthem
    ASSERT_EQ(zone(players[1], ZoneNames::TABLE)->getCards().size(), 1);
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCards().first()->getName(), QString("Test Bear"));
}

TEST_F(KeywordSelectorTest, UnreadableGrantIsUnknownNotNo)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *eagle = put(players[0], "Test Eagle", ZoneNames::TABLE);
    put(players[0], "Test Warding", ZoneNames::TABLE);
    EXPECT_EQ(match("Creature.withFlying", bear), rules::Match::Unknown);
    EXPECT_EQ(match("Creature.withoutFlying", bear), rules::Match::Unknown);
    EXPECT_EQ(match("Creature.withFlying", eagle), rules::Match::Yes); // in the list: still Yes
    EXPECT_EQ(match("Creature.withoutFlying", eagle), rules::Match::No);
}

TEST_F(KeywordSelectorTest, UnreadableFirstPassGrantMakesTheSecondPassUnknown)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *eagle = put(players[0], "Test Eagle", ZoneNames::TABLE);
    put(players[0], "Test Warding", ZoneNames::TABLE); // may give flying for all we know
    put(players[0], "Test Calm", ZoneNames::TABLE);    // haste to creatures without flying
    bool unknown = false;
    EXPECT_FALSE(has(bear, "Haste", &unknown)); // not granted as certain
    EXPECT_TRUE(unknown);
    EXPECT_EQ(match("Creature.withHaste", bear), rules::Match::Unknown);
    EXPECT_FALSE(has(eagle, "Haste")); // flying for sure: the grant doesn't apply
}

TEST_F(KeywordSelectorTest, UnreadableFirstPassGrantStillSaysYesToAKnownKeyword)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *eagle = put(players[0], "Test Eagle", ZoneNames::TABLE);
    put(players[0], "Test Warding", ZoneNames::TABLE);
    put(players[0], "Test Gale", ZoneNames::TABLE); // haste to creatures with flying
    EXPECT_TRUE(has(eagle, "Haste"));               // flying is in the list: Yes
    EXPECT_EQ(match("Creature.withHaste", eagle), rules::Match::Yes);
    EXPECT_FALSE(has(bear, "Haste"));
    EXPECT_EQ(match("Creature.withHaste", bear), rules::Match::Unknown);
}

TEST_F(KeywordSelectorTest, KeywordLoopIsUnknown)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *eagle = put(players[0], "Test Eagle", ZoneNames::TABLE);
    put(players[0], "Test Loop A", ZoneNames::TABLE);
    put(players[0], "Test Loop B", ZoneNames::TABLE);
    bool unknown = false;
    combatKeywordsOf(server.library, eagle, &unknown);
    EXPECT_TRUE(unknown);
    EXPECT_EQ(match("Creature.withReach", eagle), rules::Match::Yes);         // in the list it is, so Yes
    EXPECT_EQ(match("Creature.withVigilance", eagle), rules::Match::Unknown); // each one's keyword feeds the other
    EXPECT_EQ(match("Creature.withReach", bear), rules::Match::No);           // nothing starts the loop for it
}

TEST_F(KeywordSelectorTest, OtherZonesPrinted)
{
    startGame();
    put(players[0], "Test Anthem", ZoneNames::TABLE);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *eagle = put(players[0], "Test Eagle", ZoneNames::TABLE);
    EXPECT_EQ(match("Creature.withFlying", bear), rules::Match::Yes);
    Server_Card *inHand = move(players[0], bear, ZoneNames::HAND);
    ASSERT_NE(inHand, nullptr);
    EXPECT_EQ(match("Creature.withFlying", inHand), rules::Match::No); // the anthem gives nothing in a hand
    Server_Card *inGrave = move(players[0], eagle, ZoneNames::GRAVE);
    ASSERT_NE(inGrave, nullptr);
    EXPECT_EQ(match("Creature.withFlying", inGrave), rules::Match::Yes); // printed
    Server_Card *back = move(players[0], inHand, ZoneNames::TABLE);
    ASSERT_NE(back, nullptr);
    EXPECT_EQ(match("Creature.withFlying", back), rules::Match::Yes);
}

TEST_F(KeywordSelectorTest, LeaverKeepsItsKeywordsForTriggers)
{
    startGame();
    put(players[0], "Test Anthem", ZoneNames::TABLE);
    put(players[0], "Test Watcher", ZoneNames::TABLE);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    EXPECT_EQ(offerCount(players[0]), 0);
    move(players[0], bear, ZoneNames::GRAVE);
    EXPECT_EQ(offerCount(players[0]), 1); // CR 603.10a: it died as a flyer
}

TEST_F(KeywordSelectorTest, ThirdPlayersCreatures)
{
    startGame(3);
    put(players[1], "Test Anthem", ZoneNames::TABLE);
    Server_Card *mine = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *theirs = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *third = put(players[2], "Test Bear", ZoneNames::TABLE);
    EXPECT_EQ(match("Creature.withFlying", mine), rules::Match::No);
    EXPECT_EQ(match("Creature.withFlying", theirs), rules::Match::Yes);
    EXPECT_EQ(match("Creature.withFlying", third), rules::Match::No);
    put(players[2], "Test Anthem", ZoneNames::TABLE);
    EXPECT_EQ(match("Creature.withFlying", third), rules::Match::Yes);
    EXPECT_EQ(match("Creature.withFlying", mine), rules::Match::No);
}

} // namespace
