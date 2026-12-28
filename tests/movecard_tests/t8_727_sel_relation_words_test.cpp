/** @file t8_727_sel_relation_words_test.cpp
 *  @brief TRAIN-T8-727-SEL-RELATION-WORDS: the `DirectlyAbove` graveyard-order selector word. Made-up scripts plus the
 * real Death Spark and Krovikan Horror scripts.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_rules_support.h"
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
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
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
    {"bolt", "Name:Test Bolt\nManaCost:R\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Any | NumDmg$ 1\n"},
    // Death Spark's shape: an upkeep trigger from the graveyard when exactly one creature card is directly above.
    {"directly_above", "Name:Test Directly Above\nManaCost:1 B\nTypes:Creature Spirit\nPT:1/1\n"
                       "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | TriggerZones$ Graveyard | "
                       "IsPresent$ Creature.YouOwn+DirectlyAbove | PresentZone$ Graveyard | PresentCompare$ EQ1 | "
                       "Execute$ TrigGain\n"
                       "SVar:TrigGain:DB$ GainLife | LifeAmount$ 1\n"},
    // The real Forge scripts of the two cards this slice exists for.
    {"death_spark",
     "Name:Death Spark\n"
     "ManaCost:R\n"
     "Types:Instant\n"
     "A:SP$ DealDamage | ValidTgts$ Any | NumDmg$ 1 | SpellDescription$ CARDNAME deals 1 damage to any target.\n"
     "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | TriggerZones$ Graveyard | IsPresent$ "
     "Creature.YouOwn+DirectlyAbove | PresentZone$ Graveyard | PresentCompare$ EQ1 | Execute$ TrigReturn | "
     "OptionalDecider$ You | TriggerDescription$ At the beginning of your upkeep, if CARDNAME is in your graveyard "
     "with a creature card directly above it, you may pay {1}. If you do, return CARDNAME to your hand.\n"
     "SVar:TrigReturn:AB$ ChangeZone | Cost$ 1 | Defined$ Self | Origin$ Graveyard | Destination$ Hand\n"
     "SVar:NeedsOrderedGraveyard:TRUE\n"
     "Oracle:Death Spark deals 1 damage to any target.\\nAt the beginning of your upkeep, if Death Spark is in your "
     "graveyard with a creature card directly above it, you may pay {1}. If you do, return Death Spark to your "
     "hand.\n"},
    {"krovikan_horror",
     "Name:Krovikan Horror\n"
     "ManaCost:3 B\n"
     "Types:Creature Horror Spirit\n"
     "PT:2/2\n"
     "T:Mode$ Phase | Phase$ End of Turn | ValidPlayer$ Player | TriggerZones$ Graveyard | IsPresent$ "
     "Creature.YouOwn+DirectlyAbove | PresentZone$ Graveyard | PresentCompare$ EQ1 | Execute$ TrigReturn | "
     "OptionalDecider$ You | TriggerDescription$ At the beginning of the end step, if CARDNAME is in your graveyard "
     "with a creature card directly above it, you may return CARDNAME to your hand.\n"
     "SVar:TrigReturn:DB$ ChangeZone | Defined$ Self | Origin$ Graveyard | Destination$ Hand\n"
     "A:AB$ DealDamage | Cost$ 1 Sac<1/Creature> | ValidTgts$ Any | NumDmg$ 1 | SpellDescription$ CARDNAME deals 1 "
     "damage to any target.\n"
     "SVar:DiscardMe:3\n"
     "SVar:SacMe:1\n"
     "SVar:NeedsOrderedGraveyard:TRUE\n"
     "Oracle:At the beginning of the end step, if Krovikan Horror is in your graveyard with a creature card directly "
     "above it, you may return Krovikan Horror to your hand.\\n{1}, Sacrifice a creature: Krovikan Horror deals 1 "
     "damage to any target.\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Bear", "Test Bear", "Test Bear", "Test Bolt", "Test Bolt", "Test Directly Above",
                             "Death Spark", "Krovikan Horror"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T8727SelRelationWordsTest : public ::testing::Test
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
        game = nullptr;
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
                if (cards[i]->getName() != name || qstrcmp(from, to) == 0) {
                    continue;
                }
                const QList<Server_Card *> before = zone(player, to)->getCards();
                CardToMove move;
                move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0), Response::RespOk);
                for (Server_Card *moved : zone(player, to)->getCards()) {
                    if (!before.contains(moved)) {
                        return moved;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static QList<Server_Card *> offers(Server_Player *player)
    {
        QList<Server_Card *> result;
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                result.append(card);
            }
        }
        return result;
    }

    static int lifeOf(Server_Player *player)
    {
        return player->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
    }

    Response::ResponseCode arrow(Server_Player *from, const Server_Card *source, Server_ArrowTarget *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(from->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(source->getId());
        if (const auto *card = dynamic_cast<Server_Card *>(target)) {
            cmd.set_target_player_id(card->getZone()->getPlayer()->getPlayerId());
            cmd.set_target_zone(card->getZone()->getName().toStdString());
            cmd.set_target_card_id(card->getId());
        } else {
            cmd.set_target_player_id(dynamic_cast<Server_Player *>(target)->getPlayerId());
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        return from->cmdCreateArrow(cmd, rc, ges);
    }

    Response::ResponseCode setPhase(Server_Player *player, int phase)
    {
        GameCommand command;
        command.MutableExtension(Command_SetActivePhase::ext)->set_phase(phase);
        ResponseContainer rc(0);
        GameEventStorage ges;
        const Response::ResponseCode code = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return code;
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

    static void setPool(Server_Player *player, const QString &name, int value)
    {
        for (Server_Counter *counter : player->getCounters()) {
            if (counter->getName() == name) {
                counter->setCount(value);
                return;
            }
        }
        ADD_FAILURE() << "no pool counter " << name.toStdString();
    }

    static int poolOf(Server_Player *player, const QString &name)
    {
        for (const Server_Counter *counter : player->getCounters()) {
            if (counter->getName() == name) {
                return counter->getCount();
            }
        }
        return -1;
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
};

// `DirectlyAbove`: the card is the one immediately above the source in its graveyard.
TEST(ValidSelectorDirectlyAbove, MatchesOnlyTheCardRightAboveTheSource)
{
    rules::ValidSelector sel = rules::ValidSelector::parse("Creature.YouOwn+DirectlyAbove");
    EXPECT_TRUE(sel.isSupported());

    rules::CardFacts card;
    card.typesKnown = true;
    card.types = {"Creature"};
    card.ownerKnown = true;
    card.youOwn = true;
    EXPECT_EQ(sel.matches(card), rules::Match::Unknown) << "no graveyard position read";

    card.aboveSourceKnown = true;
    card.directlyAboveSource = true;
    EXPECT_EQ(sel.matches(card), rules::Match::Yes);
    card.directlyAboveSource = false;
    EXPECT_EQ(sel.matches(card), rules::Match::No);
}

TEST_F(T8727SelRelationWordsTest, CreatureDirectlyAboveOffersTheTrigger)
{
    startGame();
    put(players[0], "Test Directly Above", ZoneNames::GRAVE);
    put(players[0], "Test Bear", ZoneNames::GRAVE);       // directly above the source
    put(players[0], "Test Bolt", ZoneNames::GRAVE);       // above the bear, not directly above the source
    ASSERT_EQ(setPhase(players[0], 1), Response::RespOk); // Upkeep
    ASSERT_EQ(offers(players[0]).size(), 1);
    const int life = lifeOf(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offers(players[0]).first(), ges), Response::RespOk);
    EXPECT_EQ(lifeOf(players[0]), life + 1);
}

TEST_F(T8727SelRelationWordsTest, NonCreatureDirectlyAboveDoesNotOfferEvenWithACreatureFurtherUp)
{
    startGame();
    put(players[0], "Test Directly Above", ZoneNames::GRAVE);
    put(players[0], "Test Bolt", ZoneNames::GRAVE); // directly above: not a creature
    put(players[0], "Test Bear", ZoneNames::GRAVE);
    ASSERT_EQ(setPhase(players[0], 1), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty());
}

TEST_F(T8727SelRelationWordsTest, CreatureBelowTheSourceDoesNotOffer)
{
    startGame();
    put(players[0], "Test Bear", ZoneNames::GRAVE);
    put(players[0], "Test Directly Above", ZoneNames::GRAVE);
    ASSERT_EQ(setPhase(players[0], 1), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty());
}

TEST_F(T8727SelRelationWordsTest, RealDeathSparkPaysOneReturnsToHandAndUndoesAsOne)
{
    startGame();
    Server_Card *spark = put(players[0], "Death Spark", ZoneNames::GRAVE);
    put(players[0], "Test Bear", ZoneNames::GRAVE);
    put(players[1], "Test Bear", ZoneNames::GRAVE); // an opponent graveyard alongside
    ASSERT_EQ(setPhase(players[0], 1), Response::RespOk);
    setPool(players[0], "r", 1); // after the step change, which empties the pools
    ASSERT_EQ(offers(players[0]).size(), 1);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offers(players[0]).first(), ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::UnlessPay);
    GameEventStorage paid;
    ASSERT_EQ(answer(players[0], game->getPendingResolve()->promptId, {0}, paid), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(spark->getZone()->getName(), QString(ZoneNames::HAND));
    EXPECT_EQ(poolOf(players[0], "r"), 0);
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(spark->getZone()->getName(), QString(ZoneNames::GRAVE));
    EXPECT_EQ(poolOf(players[0], "r"), 1);
}

// CR 603.4: the creature above Death Spark leaves while the trigger waits, so resolution does nothing: no question
// about paying {1} and no mana spent.
TEST_F(T8727SelRelationWordsTest, RealDeathSparkLapsedConditionAsksNothingAndSpendsNothing)
{
    startGame();
    Server_Card *spark = put(players[0], "Death Spark", ZoneNames::GRAVE);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::GRAVE);
    ASSERT_EQ(setPhase(players[0], 1), Response::RespOk);
    setPool(players[0], "r", 1); // after the step change, which empties the pools
    ASSERT_EQ(offers(players[0]).size(), 1);
    CardToMove move;
    move.set_card_id(bear->getId());
    GameEventStorage moveGes;
    ASSERT_EQ(players[0]->moveCard(moveGes, zone(players[0], ZoneNames::GRAVE), {&move},
                                   zone(players[0], ZoneNames::EXILE), 0, 0),
              Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offers(players[0]).isEmpty() ? nullptr : offers(players[0]).first(), ges),
              Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr) << "no payment question once the condition is false";
    EXPECT_EQ(spark->getZone()->getName(), QString(ZoneNames::GRAVE));
    EXPECT_EQ(poolOf(players[0], "r"), 1);
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(spark->getZone()->getName(), QString(ZoneNames::GRAVE));
    EXPECT_EQ(poolOf(players[0], "r"), 1);
}

TEST_F(T8727SelRelationWordsTest, RealDeathSparkSourceLeavingTheGraveyardReadsKnownNegative)
{
    startGame();
    Server_Card *spark = put(players[0], "Death Spark", ZoneNames::GRAVE);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::GRAVE);
    ASSERT_NE(spark, nullptr);
    CardToMove move;
    move.set_card_id(spark->getId());
    GameEventStorage moveGes;
    ASSERT_EQ(players[0]->moveCard(moveGes, zone(players[0], ZoneNames::GRAVE), {&move},
                                   zone(players[0], ZoneNames::EXILE), 0, 0),
              Response::RespOk);
    const rules::CardFacts facts =
        serverrules::factsOf(*server.getCardScriptLibrary(), bear, true, false, false, spark);
    EXPECT_TRUE(facts.aboveSourceKnown);
    EXPECT_FALSE(facts.directlyAboveSource);
    EXPECT_EQ(rules::ValidSelector::parse("Creature.YouOwn+DirectlyAbove").matches(facts), rules::Match::No);
}

TEST_F(T8727SelRelationWordsTest, RealKrovikanHorrorReturnsToHandAtAnyPlayersEndStepAndUndoes)
{
    startGame();
    Server_Card *horror = put(players[0], "Krovikan Horror", ZoneNames::GRAVE);
    put(players[0], "Test Bear", ZoneNames::GRAVE);
    put(players[1], "Test Bear", ZoneNames::GRAVE);
    game->setActivePlayer(players[1]->getPlayerId());
    game->setActivePhase(10);
    ASSERT_EQ(offers(players[0]).size(), 1);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offers(players[0]).first(), ges), Response::RespOk);
    if (game->getPendingResolve()) {
        GameEventStorage yes;
        ASSERT_EQ(answer(players[0], game->getPendingResolve()->promptId, {0}, yes), Response::RespOk);
    }
    EXPECT_EQ(horror->getZone()->getName(), QString(ZoneNames::HAND));
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(horror->getZone()->getName(), QString(ZoneNames::GRAVE));
}

TEST_F(T8727SelRelationWordsTest, RealKrovikanHorrorLapsedConditionStaysInTheGraveyard)
{
    startGame();
    Server_Card *horror = put(players[0], "Krovikan Horror", ZoneNames::GRAVE);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::GRAVE);
    game->setActivePlayer(players[1]->getPlayerId());
    game->setActivePhase(10);
    ASSERT_EQ(offers(players[0]).size(), 1);
    CardToMove move;
    move.set_card_id(bear->getId());
    GameEventStorage moveGes;
    ASSERT_EQ(players[0]->moveCard(moveGes, zone(players[0], ZoneNames::GRAVE), {&move},
                                   zone(players[0], ZoneNames::EXILE), 0, 0),
              Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offers(players[0]).isEmpty() ? nullptr : offers(players[0]).first(), ges),
              Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(horror->getZone()->getName(), QString(ZoneNames::GRAVE));
}

} // namespace
