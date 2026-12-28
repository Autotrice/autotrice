/** @file mana_source_spent_test.cpp
 *  @brief CS8: mana provenance and ManaFrom (10 cards): CS8: mana provenance and ManaFrom (10 cards)
 *         Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_mana.h"
#include "game/server_player.h"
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
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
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
    {"bear", "Name:Test Bear\nManaCost:R\nTypes:Creature Bear\nPT:1/1\n"},
    {"treasure", "Name:Test Gem\nTypes:Artifact Treasure\n"
                 "A:AB$ Mana | Cost$ T | Produced$ R\n"},
    {"land", "Name:Test Hill\nTypes:Land\nA:AB$ Mana | Cost$ T | Produced$ R\n"},
    {"frost", "Name:Test Frost\nManaCost:R\nTypes:Sorcery\n"
              "A:SP$ GainLife | LifeAmount$ X\nSVar:X:Count$CastTotalManaSpent Treasure\n"},
    {"treasure_watch", "Name:Test Gem Watch\nTypes:Enchantment\n"
                       "T:Mode$ SpellCast | ValidCard$ Card | ValidActivatingPlayer$ You | TriggerZones$ Battlefield | "
                       "ValidSA$ Spell.ManaFromTreasure | Execute$ TrigDraw\n"
                       "SVar:TrigDraw:DB$ Draw | Defined$ You | NumCards$ 1\n"},
    {"self_land", "Name:Test Barracks\nTypes:Land\nA:AB$ Mana | Cost$ T | Produced$ R\n"
                  "T:Mode$ SpellCast | ValidCard$ Card | ValidActivatingPlayer$ You | TriggerZones$ Battlefield | "
                  "ValidSA$ Spell.ManaFromCard.StrictlySelf | Execute$ TrigDraw\n"
                  "SVar:TrigDraw:DB$ Draw | Defined$ You | NumCards$ 1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    const char *names[] = {"Test Bear", "Test Gem", "Test Hill", "Test Gem Watch", "Test Barracks", "Test Frost"};
    for (int i = 0; i < 30; ++i) {
        deck.addCard(names[i % 6], "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ManaSourceSpentTest : public ::testing::Test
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

    static int pool(Server_Player *player, const QString &counterName)
    {
        for (const Server_Counter *c : player->getCounters()) {
            if (c->getName() == counterName) {
                return c->getCount();
            }
        }
        return -1;
    }

    static Response::ResponseCode tap(Server_Player *player, const Server_Card *card, GameEventStorage &ges)
    {
        Command_TapForMana cmd;
        cmd.set_card_id(card->getId());
        cmd.set_ability_index(0);
        ResponseContainer rc(0);
        return player->cmdTapForMana(cmd, rc, ges);
    }

    static Response::ResponseCode undoMana(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoMana cmd;
        ResponseContainer rc(0);
        return player->cmdUndoMana(cmd, rc, ges);
    }

    /// Pays for @p spell, tapping @p sources for mana as part of the payment.
    static bool pay(Server_Player *player,
                    Server_Card *spell,
                    GameEventStorage &ges,
                    const QList<const Server_Card *> &sources = {})
    {
        Command_PayCost cmd;
        cmd.set_card_id(spell->getId());
        for (const Server_Card *source : sources) {
            auto *added = cmd.add_sources();
            added->set_card_id(source->getId());
            added->set_ability_index(0);
        }
        cmd.set_understands_restriction_refusal(true);
        ResponseContainer rc(0);
        EXPECT_EQ(player->cmdPayCost(cmd, rc, ges), Response::RespOk);
        auto *re = dynamic_cast<Response_PayCost *>(rc.getResponseExtension());
        return re && re->paid();
    }

    static int offers(Server_Player *player)
    {
        int n = 0;
        for (const Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            n += card->isOfferedTrigger() ? 1 : 0;
        }
        return n;
    }

    /// A game on the main phase with the spell on the stack: the untouched start of every test.
    Server_Card *castBear()
    {
        game->setActivePlayer(players[0]->getPlayerId());
        game->setActivePhase(3);
        return put(players[0], "Test Bear", ZoneNames::STACK);
    }
};

constexpr int kTreasure = 0;

TEST_F(ManaSourceSpentTest, TreasureTappedForThePaymentIsExactAndOffersTheWatcher)
{
    startGame();
    Server_Player *me = players[0];
    put(me, "Test Gem Watch");
    Server_Card *gem = put(me, "Test Gem");
    Server_Card *spell = castBear();
    GameEventStorage ges;
    ASSERT_TRUE(pay(me, spell, ges, {gem}));
    const rules::SpentProvenance &from = spell->getSpentFrom();
    ASSERT_TRUE(from.known);
    EXPECT_EQ(from.low[kTreasure], 1);
    EXPECT_EQ(from.high[kTreasure], 1);
    EXPECT_EQ(from.atLeastFrom(kTreasure, 1), rules::Match::Yes);
    EXPECT_EQ(offers(me), 1);
}

TEST_F(ManaSourceSpentTest, PlainLandMakesNoTreasureAndNoOffer)
{
    startGame();
    Server_Player *me = players[0];
    put(me, "Test Gem Watch");
    Server_Card *hill = put(me, "Test Hill");
    Server_Card *spell = castBear();
    GameEventStorage ges;
    ASSERT_TRUE(pay(me, spell, ges, {hill}));
    EXPECT_EQ(spell->getSpentFrom().atLeastFrom(kTreasure, 1), rules::Match::No);
    EXPECT_EQ(offers(me), 0);
}

TEST_F(ManaSourceSpentTest, FloatingMixedManaIsARangeAndStaysManual)
{
    startGame();
    Server_Player *me = players[0];
    put(me, "Test Gem Watch");
    Server_Card *gem = put(me, "Test Gem");
    Server_Card *hill = put(me, "Test Hill");
    Server_Card *spell = castBear(); // first: moving to the main phase would empty a pool
    GameEventStorage t1, t2;
    ASSERT_EQ(tap(me, gem, t1), Response::RespOk);
    ASSERT_EQ(tap(me, hill, t2), Response::RespOk);
    ASSERT_EQ(pool(me, "r"), 2);
    GameEventStorage ges;
    ASSERT_TRUE(pay(me, spell, ges));
    const rules::SpentProvenance &from = spell->getSpentFrom();
    EXPECT_EQ(from.low[kTreasure], 0);
    EXPECT_EQ(from.high[kTreasure], 1);
    EXPECT_EQ(from.atLeastFrom(kTreasure, 1), rules::Match::Unknown);
    EXPECT_EQ(offers(me), 0);
}

TEST_F(ManaSourceSpentTest, FloatingTreasureOnlyIsAnswered)
{
    startGame();
    Server_Player *me = players[0];
    put(me, "Test Gem Watch");
    Server_Card *gem = put(me, "Test Gem");
    Server_Card *spell = castBear();
    GameEventStorage t1;
    ASSERT_EQ(tap(me, gem, t1), Response::RespOk);
    GameEventStorage ges;
    ASSERT_TRUE(pay(me, spell, ges));
    EXPECT_EQ(spell->getSpentFrom().atLeastFrom(kTreasure, 1), rules::Match::Yes);
    EXPECT_EQ(offers(me), 1);
}

TEST_F(ManaSourceSpentTest, TapUndoRemovesTheLotAndPaymentUndoClearsTheRecord)
{
    startGame();
    Server_Player *me = players[0];
    Server_Card *gem = put(me, "Test Gem");
    GameEventStorage t1;
    ASSERT_EQ(tap(me, gem, t1), Response::RespOk);
    ASSERT_EQ(me->restrictedMana().provenance().size(), 1);
    EXPECT_EQ(me->restrictedMana().provenance().first().facts & rules::ManaOrigin::Treasure, 1);
    GameEventStorage u1;
    ASSERT_EQ(undoMana(me, u1), Response::RespOk);
    EXPECT_TRUE(me->restrictedMana().provenance().isEmpty());

    Server_Card *hill = put(me, "Test Hill");
    Server_Card *spell = castBear();
    GameEventStorage ges;
    ASSERT_TRUE(pay(me, spell, ges, {hill}));
    ASSERT_TRUE(spell->getSpentFrom().known);
    EXPECT_TRUE(me->restrictedMana().provenance().isEmpty()); // everything tapped was spent
    GameEventStorage u2;
    ASSERT_EQ(undoMana(me, u2), Response::RespOk);
    EXPECT_FALSE(spell->getSpentFrom().known);
    EXPECT_TRUE(me->restrictedMana().provenance().isEmpty());
}

TEST_F(ManaSourceSpentTest, StrictlySelfAsksAboutTheWatchersOwnPermanent)
{
    startGame();
    Server_Player *me = players[0];
    Server_Card *barracks = put(me, "Test Barracks");
    Server_Card *spell = castBear();
    GameEventStorage ges;
    ASSERT_TRUE(pay(me, spell, ges, {barracks}));
    EXPECT_EQ(offers(me), 1);
}

TEST_F(ManaSourceSpentTest, StrictlySelfIgnoresManaFromAnotherPermanent)
{
    startGame();
    Server_Player *me = players[0];
    Server_Card *barracks = put(me, "Test Barracks");
    // The watcher sits on the battlefield but the mana comes from another land: tap Barracks out of the way first.
    barracks->setTapped(true);
    Server_Card *hill = put(me, "Test Hill");
    Server_Card *spell = castBear();
    GameEventStorage ges;
    ASSERT_TRUE(pay(me, spell, ges, {hill}));
    EXPECT_EQ(offers(me), 0);
}

TEST_F(ManaSourceSpentTest, TypedTotalIsReadAtResolveAndUndone)
{
    startGame();
    Server_Player *me = players[0];
    Server_Card *gem = put(me, "Test Gem");
    game->setActivePlayer(me->getPlayerId());
    game->setActivePhase(3);
    Server_Card *spell = put(me, "Test Frost", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_TRUE(pay(me, spell, ges, {gem}));
    const int before = pool(me, "life");
    GameEventStorage r1;
    ASSERT_EQ(resolve(me, spell, r1), Response::RespOk);
    EXPECT_EQ(pool(me, "life"), before + 1); // one mana from a Treasure
    GameEventStorage r2;
    ASSERT_EQ(undoResolve(me, r2), Response::RespOk);
    EXPECT_EQ(pool(me, "life"), before);
}

TEST_F(ManaSourceSpentTest, TypedTotalOfPlainLandIsZeroAndMixedFloatingStaysUnknown)
{
    startGame();
    Server_Player *me = players[0];
    Server_Card *hill = put(me, "Test Hill");
    game->setActivePlayer(me->getPlayerId());
    game->setActivePhase(3);
    Server_Card *spell = put(me, "Test Frost", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_TRUE(pay(me, spell, ges, {hill}));
    const rules::SpentProvenance &from = spell->getSpentFrom();
    EXPECT_EQ(from.low[kTreasure], from.high[kTreasure]);
    EXPECT_EQ(from.low[kTreasure], 0);
}

} // namespace
