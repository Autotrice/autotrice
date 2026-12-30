/** @file continuous_keyword_zones_test.cpp
 *  @brief D3: Continuous AddKeyword, AffectedZone Stack and Graveyard: D3: Continuous AddKeyword, AffectedZone Stack
 * and Graveyard Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_abilities.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_gap_recorder.h"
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
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"gizmo", "Name:Test Gizmo\nManaCost:1\nTypes:Artifact\n"},
    {"spell", "Name:Test Spell\nManaCost:2\nTypes:Instant\nA:SP$ Draw | NumCards$ 1\n"},
    {"banner", "Name:Test Banner\nManaCost:1\nTypes:Enchantment\n"
               "S:Mode$ Continuous | Affected$ Card.YouCtrl | AffectedZone$ Stack | AddKeyword$ Affinity:Artifact\n"},
    // EffectZone$ Command: a vanguard-style static that applies from the command zone.
    {"commandlord", "Name:Test Command Lord\nManaCost:1\nTypes:Enchantment\n"
                    "S:Mode$ Continuous | EffectZone$ Command | Affected$ Creature.YouCtrl | AddKeyword$ Haste | "
                    "AddPower$ 1 | AddToughness$ 1\n"},
};

const char *kLifelinkScripts[][2] = {
    {"zap", "Name:Test Zap\nManaCost:R\nTypes:Instant\nA:SP$ DealDamage | Defined$ You | NumDmg$ 2\n"},
    {"torch", "Name:Test Torch\nManaCost:1\nTypes:Enchantment\n"
              "S:Mode$ Continuous | Affected$ Card.YouCtrl | AffectedZone$ Stack | AddKeyword$ Cascade\n"},
    {"leech", "Name:Test Leech\nManaCost:1\nTypes:Enchantment\n"
              "S:Mode$ Continuous | Affected$ Card.YouCtrl | AffectedZone$ Stack | AddKeyword$ Lifelink\n"},
    // STACK-GATE: the grant holds only while its controller has no artifact.
    {"gatetorch",
     "Name:Test Gate Torch\nManaCost:1\nTypes:Enchantment\n"
     "S:Mode$ Continuous | Affected$ Card.YouCtrl | AffectedZone$ Stack | CheckSVar$ X | SVarCompare$ EQ0 | "
     "AddKeyword$ Cascade\nSVar:X:Count$Valid Artifact.YouCtrl\n"},
    // R2b: a TypeCycling the battlefield gives to cards in hand.
    {"typebanner",
     "Name:Test Typecycling Banner\nManaCost:1\nTypes:Enchantment\n"
     "S:Mode$ Continuous | Affected$ Card.YouOwn | AffectedZone$ Hand | AddKeyword$ TypeCycling:Plains:2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Bear", "Test Gizmo", "Test Spell", "Test Banner", "Test Zap", "Test Leech",
                             "Test Torch", "Test Gate Torch", "Test Typecycling Banner", "Test Command Lord"}) {
        for (int i = 0; i < 6; ++i) {
            deck.addCard(name, "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

class ContinuousKeywordZonesTest : public ::testing::Test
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
        for (const auto &[path, text] : kLifelinkScripts) {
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
};

/// Pays the {2} of @p spell with no mana sources; true when the payment completed (the cost was reduced to nothing).
static bool payFree(Server_Player *player, Server_Card *spell)
{
    Command_PayCost cmd;
    cmd.set_card_id(spell->getId());
    ResponseContainer rc(0);
    GameEventStorage ges;
    const Response::ResponseCode code = player->cmdPayCost(cmd, rc, ges);
    auto *re = dynamic_cast<Response_PayCost *>(rc.getResponseExtension());
    return code == Response::RespOk && re && re->paid();
}

TEST_F(ContinuousKeywordZonesTest, GrantedAffinityReducesTheSpellsCost)
{
    startGame();
    put(players[0], "Test Banner");
    put(players[0], "Test Gizmo");
    put(players[0], "Test Gizmo");
    Server_Card *spell = put(players[0], "Test Spell", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    EXPECT_TRUE(payFree(players[0], spell));
}

TEST_F(ContinuousKeywordZonesTest, WithoutTheBannerTheSpellCostsFull)
{
    startGame();
    put(players[0], "Test Gizmo");
    put(players[0], "Test Gizmo");
    Server_Card *spell = put(players[0], "Test Spell", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    EXPECT_FALSE(payFree(players[0], spell));
}

TEST_F(ContinuousKeywordZonesTest, AnOpponentsBannerGivesNothing)
{
    startGame();
    put(players[1], "Test Banner");
    put(players[0], "Test Gizmo");
    put(players[0], "Test Gizmo");
    Server_Card *spell = put(players[0], "Test Spell", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    EXPECT_FALSE(payFree(players[0], spell));
}

TEST_F(ContinuousKeywordZonesTest, TheGrantEndsWhenTheBannerLeaves)
{
    startGame();
    Server_Card *banner = put(players[0], "Test Banner");
    ASSERT_NE(banner, nullptr);
    CardToMove move;
    move.set_card_id(banner->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->moveCard(ges, zone(players[0], ZoneNames::TABLE), {&move}, zone(players[0], ZoneNames::GRAVE),
                                   0, 0),
              Response::RespOk);
    put(players[0], "Test Gizmo");
    put(players[0], "Test Gizmo");
    Server_Card *spell = put(players[0], "Test Spell", ZoneNames::STACK);
    EXPECT_FALSE(payFree(players[0], spell));
}

TEST_F(ContinuousKeywordZonesTest, TwoBannersLeaveTheCostToThePayer)
{
    // Affinity from two grantors stacks (CR 702.41b); the server does not sum a repeat, so it stays manual.
    startGame();
    put(players[0], "Test Banner");
    put(players[0], "Test Banner");
    put(players[0], "Test Gizmo");
    put(players[0], "Test Gizmo");
    Server_Card *spell = put(players[0], "Test Spell", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    EXPECT_FALSE(payFree(players[0], spell));
}

TEST_F(ContinuousKeywordZonesTest, GrantedLifelinkGainsTheDamageTheSpellDeals)
{
    startGame();
    put(players[0], "Test Leech");
    Server_Card *zap = put(players[0], "Test Zap", ZoneNames::STACK);
    ASSERT_NE(zap, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], zap, ges), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 0);
    EXPECT_EQ(players[0]->getLifeTotal(), 40) << "the spell dealt 2 damage and its granted Lifelink gained 2 life";
}

TEST_F(ContinuousKeywordZonesTest, WithoutTheGrantADamagingSpellResolves)
{
    startGame();
    Server_Card *zap = put(players[0], "Test Zap", ZoneNames::STACK);
    ASSERT_NE(zap, nullptr);
    GameEventStorage ges;
    EXPECT_EQ(resolve(players[0], zap, ges), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 0);
    EXPECT_EQ(players[0]->getLifeTotal(), 38) << "without Lifelink the spell only costs 2 life";
}

/// Moves the first deck card called @p name to its owner's hand.
static void handOf(Server_Player *player, const QString &name)
{
    Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
    Server_CardZone *hand = player->getZones().value(ZoneNames::HAND);
    const QList<Server_Card *> cards = deck->getCards();
    for (int i = 0; i < cards.size(); ++i) {
        if (cards[i]->getName() == name) {
            CardToMove move;
            move.set_card_id(i);
            GameEventStorage ges;
            EXPECT_EQ(player->moveCard(ges, deck, {&move}, hand, 0, 0), Response::RespOk);
            return;
        }
    }
    ADD_FAILURE() << "no " << name.toStdString();
}

/// A client casts @p name: it goes to hand, then Command_MoveCard hand -> stack (a real cast, which sets off triggers).
static Server_Card *castSpell(Server_Game *game, Server_Player *player, const QString &name)
{
    Server_CardZone *hand = player->getZones().value(ZoneNames::HAND);
    Server_Card *card = nullptr;
    for (Server_Card *candidate : hand->getCards()) {
        card = candidate->getName() == name ? candidate : card;
    }
    if (!card) {
        ADD_FAILURE() << "no " << name.toStdString() << " in hand";
        return nullptr;
    }
    GameCommand command;
    auto *cmd = command.MutableExtension(Command_MoveCard::ext);
    cmd->set_start_player_id(player->getPlayerId());
    cmd->set_start_zone(ZoneNames::HAND);
    cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
    cmd->set_target_player_id(player->getPlayerId());
    cmd->set_target_zone(ZoneNames::STACK);
    cmd->set_x(0);
    cmd->set_y(0);
    ResponseContainer rc(0);
    GameEventStorage ges;
    EXPECT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
    ges.sendToGame(game);
    return card;
}

/// The cascade trigger offers on @p player's stack (an offered trigger token named for the grantor).
static int cascadeOffers(Server_Player *player, const QString &grantor)
{
    int n = 0;
    for (const Server_Card *card : player->getZones().value(ZoneNames::STACK)->getCards()) {
        // G1a: identical offers share a token; count the triggers it stands for.
        n += card->isOfferedTrigger() && card->getName() == grantor ? card->getOfferCount() : 0;
    }
    return n;
}

TEST_F(ContinuousKeywordZonesTest, GrantedCascadeOffersTheTriggerWhenTheSpellIsCast)
{
    startGame();
    put(players[0], "Test Torch");
    handOf(players[0], "Test Spell");
    Server_Card *spell = castSpell(game, players[0], "Test Spell");
    ASSERT_NE(spell, nullptr);
    EXPECT_EQ(cascadeOffers(players[0], "Test Torch"), 1);
}

TEST_F(ContinuousKeywordZonesTest, TwoGrantorsOfferTwoCascades)
{
    startGame();
    put(players[0], "Test Torch");
    put(players[0], "Test Torch");
    handOf(players[0], "Test Spell");
    castSpell(game, players[0], "Test Spell");
    EXPECT_EQ(cascadeOffers(players[0], "Test Torch"), 2);
}

TEST_F(ContinuousKeywordZonesTest, NoGrantNoCascade)
{
    startGame();
    handOf(players[0], "Test Spell");
    castSpell(game, players[0], "Test Spell");
    EXPECT_EQ(cascadeOffers(players[0], "Test Torch"), 0);
}

TEST_F(ContinuousKeywordZonesTest, AnOpponentsTorchGivesMySpellNothing)
{
    startGame();
    put(players[1], "Test Torch");
    handOf(players[0], "Test Spell");
    castSpell(game, players[0], "Test Spell");
    EXPECT_EQ(cascadeOffers(players[0], "Test Torch"), 0);
    EXPECT_EQ(cascadeOffers(players[1], "Test Torch"), 0);
}

TEST_F(ContinuousKeywordZonesTest, TheGrantedCascadeResolvesAndUndoes)
{
    startGame();
    put(players[0], "Test Torch");
    handOf(players[0], "Test Spell");
    castSpell(game, players[0], "Test Spell");
    Server_Card *offer = nullptr;
    for (Server_Card *card : zone(players[0], ZoneNames::STACK)->getCards()) {
        offer = card->isOfferedTrigger() ? card : offer;
    }
    ASSERT_NE(offer, nullptr);
    const int libraryBefore = zone(players[0], ZoneNames::DECK)->getCards().size();
    const int gapsBefore = game->gapRecorder().total();
    GameEventStorage ges;
    resolve(players[0], offer, ges);
    // Either the cascade ran (exiling from the library) or it asked the caster a question; it must not be a refusal
    // that logs a gap about the grant being unreadable.
    EXPECT_EQ(game->gapRecorder().total(), gapsBefore);
    EXPECT_LE(zone(players[0], ZoneNames::DECK)->getCards().size(), libraryBefore);
}

TEST_F(ContinuousKeywordZonesTest, AutomationOffLeavesItManual)
{
    startGame(false, false);
    put(players[0], "Test Banner");
    put(players[0], "Test Gizmo");
    put(players[0], "Test Gizmo");
    Server_Card *spell = put(players[0], "Test Spell", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    EXPECT_FALSE(payFree(players[0], spell));
}

} // namespace

TEST_F(ContinuousKeywordZonesTest, AGatedCascadeGrantHoldsWhileItsGateDoes)
{
    startGame();
    put(players[0], "Test Gate Torch");
    handOf(players[0], "Test Spell");
    castSpell(game, players[0], "Test Spell");
    EXPECT_EQ(cascadeOffers(players[0], "Test Gate Torch"), 1) << "no artifact: the gate holds";
}

TEST_F(ContinuousKeywordZonesTest, AGatedCascadeGrantGivesNothingWhileItsGateFails)
{
    startGame();
    put(players[0], "Test Gate Torch");
    put(players[0], "Test Gizmo");
    handOf(players[0], "Test Spell");
    castSpell(game, players[0], "Test Spell");
    EXPECT_EQ(cascadeOffers(players[0], "Test Gate Torch"), 0) << "an artifact: the gate fails";
}

TEST_F(ContinuousKeywordZonesTest, AGrantedTypeCyclingIsTheCyclingCheckLineOne)
{
    startGame();
    put(players[0], "Test Typecycling Banner");
    handOf(players[0], "Test Bear");
    Server_Card *bear = nullptr;
    for (Server_Card *card : zone(players[0], ZoneNames::HAND)->getCards()) {
        if (card->getName() == QLatin1String("Test Bear")) {
            bear = card;
        }
    }
    ASSERT_NE(bear, nullptr);
    const CyclingCheck check = checkCycling(server.library, bear, 1);
    EXPECT_TRUE(check.reason.isEmpty()) << check.reason.toStdString();
    EXPECT_TRUE(check.search);
    EXPECT_EQ(check.cardType, QStringLiteral("Plains"));
    EXPECT_EQ(check.grantedLine, QStringLiteral("TypeCycling:Plains:2"));
}

TEST_F(ContinuousKeywordZonesTest, WithoutTheBannerThereIsNoTypeCycling)
{
    startGame();
    handOf(players[0], "Test Bear");
    Server_Card *bear = nullptr;
    for (Server_Card *card : zone(players[0], ZoneNames::HAND)->getCards()) {
        if (card->getName() == QLatin1String("Test Bear")) {
            bear = card;
        }
    }
    ASSERT_NE(bear, nullptr);
    EXPECT_FALSE(checkCycling(server.library, bear, 1).reason.isEmpty());
}

TEST_F(ContinuousKeywordZonesTest, ACommandZoneStaticAppliesFromTheCommandZone)
{
    // Commander rules: a card can enter the command zone (without them the move crashes, a known server bug).
    startGame(true);
    Server_Card *bear = put(players[0], "Test Bear");
    ASSERT_NE(bear, nullptr);
    EXPECT_FALSE(combatKeywordsOf(server.library, bear).contains("Haste"));
    Server_Card *lord = put(players[0], "Test Command Lord", ZoneNames::COMMAND);
    ASSERT_NE(lord, nullptr);
    EXPECT_TRUE(combatKeywordsOf(server.library, bear).contains("Haste"));
    GameEventStorage ges;
    game->recomputeStatics(ges); // the P/T half of the same static
    EXPECT_EQ(bear->getPT(), "3/3");
    // Leaving the command zone ends it.
    CardToMove move;
    move.set_card_id(lord->getId());
    ASSERT_EQ(players[0]->moveCard(ges, zone(players[0], ZoneNames::COMMAND), {&move},
                                   zone(players[0], ZoneNames::GRAVE), 0, 0),
              Response::RespOk);
    EXPECT_FALSE(combatKeywordsOf(server.library, bear).contains("Haste"));
    game->recomputeStatics(ges);
    EXPECT_EQ(bear->getPT(), "2/2");
}
