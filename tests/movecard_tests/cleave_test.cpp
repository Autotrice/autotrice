/** @file cleave_test.cpp
 *  @brief Tests for Cleave spells: a face with a normal `SP$` line and a second `SP$` line marked `NonBasicSpell$
 * True`. The normal cast runs the normal line, the cleave cast (`alt_cost`) pays the cleave line's cost and runs that
 *         line, and the card support advertises the cleave alternative cost.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_cast_options.h"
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
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_card_support.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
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

const char *const kCleaveScript =
    "Name:Test Cleave\n"
    "ManaCost:1 U\n"
    "Types:Sorcery\n"
    "A:SP$ Draw | NumCards$ 1 | SpellDescription$ Draw a card.\n"
    "A:SP$ Draw | Cost$ 3 U | NumCards$ 3 | PrecostDesc$ Cleave | CostDesc$ {3}{U} | NonBasicSpell$ True | "
    "SpellDescription$ Draw three cards.\n";

const char *const kHarmonizeCleaveScript =
    "Name:Test Harmonize Cleave\n"
    "ManaCost:1 U\n"
    "Types:Sorcery\n"
    "K:Harmonize:1 U\n"
    "A:SP$ GainLife | Defined$ You | LifeAmount$ 1 | SpellDescription$ Gain 1 life.\n"
    "A:SP$ GainLife | Cost$ 3 U | Defined$ You | LifeAmount$ 3 | PrecostDesc$ Cleave | CostDesc$ {3}{U} | "
    "NonBasicSpell$ True | SpellDescription$ Gain 3 life.\n";

const char *const kTargetCleaveScript =
    "Name:Test Fierce\n"
    "ManaCost:W\n"
    "Types:Instant\n"
    "A:SP$ Destroy | ValidTgts$ Creature.YouCtrl | SpellDescription$ Destroy target creature you control.\n"
    "A:SP$ Destroy | Cost$ 1 W | ValidTgts$ Creature | PrecostDesc$ Cleave | CostDesc$ {1}{W} | NonBasicSpell$ True "
    "| SpellDescription$ Destroy target creature.\n";

const char *const kBearScript = "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n";

const char *const kTappedBoltScript =
    "Name:Test Tapped Bolt\nManaCost:U\nTypes:Instant\n"
    "A:SP$ Destroy | ValidTgts$ Creature.tapped | SpellDescription$ Destroy target tapped creature.\n";

const char *kScripts[][2] = {
    {"island", "Name:Island\nTypes:Basic Land Island\n"},
    {"cleave", kCleaveScript},
    {"harmonizecleave", kHarmonizeCleaveScript},
    {"targetcleave", kTargetCleaveScript},
    {"tappedbolt", kTappedBoltScript},
    {"bear", kBearScript},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 4; ++i) {
        deck.addCard("Test Cleave", "main");
        deck.addCard("Test Harmonize Cleave", "main");
        deck.addCard("Test Fierce", "main");
        deck.addCard("Test Tapped Bolt", "main");
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Island", "main");
    }
    return deck.writeToString_Native().toStdString();
}

struct Paid
{
    Response::ResponseCode code = Response::RespInternalError;
    Response_PayCost response;
    bool hasResponse = false;

    [[nodiscard]] bool hasIssueContaining(const char *text) const
    {
        for (const std::string &issue : response.issues()) {
            if (QString::fromStdString(issue).contains(QLatin1String(text))) {
                return true;
            }
        }
        return false;
    }
};

class CleaveTest : public ::testing::Test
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
        game->setActivePhase(3); // first main phase, so sorcery-speed casts are allowed
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    static Server_Card *put(Server_Player *player, const QString &name, const char *to = ZoneNames::STACK)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK, ZoneNames::GRAVE}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() != name) {
                    continue;
                }
                if (qstrcmp(to, ZoneNames::STACK) == 0 && qstrcmp(from, ZoneNames::DECK) == 0) {
                    // A card cast in these tests starts from the hand, not straight from the library.
                    CardToMove toHand;
                    toHand.set_card_id(i);
                    GameEventStorage handGes;
                    EXPECT_EQ(
                        player->moveCard(handGes, zone(player, from), {&toHand}, zone(player, ZoneNames::HAND), 0, 0),
                        Response::RespOk);
                    return put(player, name, to);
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

    static int pool(Server_Player *player, const QString &name)
    {
        for (const Server_Counter *c : player->getCounters()) {
            if (c->getName() == name) {
                return c->getCount();
            }
        }
        return -1;
    }

    static void setPool(Server_Player *player, const QString &name, int value)
    {
        for (Server_Counter *c : player->getCounters()) {
            if (c->getName() == name) {
                ASSERT_TRUE(c->setCount(value) || c->getCount() == value);
                return;
            }
        }
        ADD_FAILURE() << "no counter " << name.toStdString();
    }

    static Paid pay(Server_Player *player, const Server_Card *spell, GameEventStorage &ges, bool alt)
    {
        Command_PayCost cmd;
        cmd.set_card_id(spell ? spell->getId() : 12345);
        if (alt) {
            cmd.set_alt_cost(true);
        }
        ResponseContainer rc(0);
        Paid result;
        result.code = player->cmdPayCost(cmd, rc, ges);
        if (auto *re = dynamic_cast<Response_PayCost *>(rc.getResponseExtension())) {
            result.response = *re;
            result.hasResponse = true;
        }
        return result;
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode arrow(Server_Player *player,
                                        Server_Card *spell,
                                        Server_Player *targetPlayer,
                                        Server_Card *target,
                                        GameEventStorage &ges)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(player->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(targetPlayer->getPlayerId());
        cmd.set_target_zone(ZoneNames::TABLE);
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    static Server_Arrow *arrowOf(Server_Player *player, const Server_Card *spell)
    {
        for (Server_Arrow *arrow : player->getArrows()) {
            if (arrow->getStartCard() == spell) {
                return arrow;
            }
        }
        return nullptr;
    }

    static int handSize(Server_Player *player)
    {
        return zone(player, ZoneNames::HAND)->getCards().size();
    }
};

TEST(CleaveScriptTest, TheHelperPicksTheNormalAndCleaveLines)
{
    const rules::CardScript script = rules::CardScript::parse(QString::fromLatin1(kCleaveScript));
    ASSERT_EQ(script.faces.size(), 1);
    const rules::CardFace &face = script.faces[0];
    bool multiple = true;
    const int normal = rules::spellAbilityIndexForCast(face, false, &multiple);
    EXPECT_FALSE(multiple);
    ASSERT_EQ(normal, 0);
    const int cleave = rules::spellAbilityIndexForCast(face, true);
    ASSERT_EQ(cleave, 1);
    EXPECT_EQ(face.abilities[cleave].param(QStringLiteral("Cost")), QStringLiteral("3 U"));
    EXPECT_TRUE(rules::checkSupport(face).abilities[0].supported);
    EXPECT_TRUE(rules::checkSupport(face).abilities[1].supported);
}

TEST_F(CleaveTest, NormalCastPaysThePrintedCostAndRunsTheNormalLine)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *spell = put(p, "Test Cleave");
    ASSERT_NE(spell, nullptr);
    QStringList options;
    for (const serverrules::CastOption &option : serverrules::castOptionsFor(game, server.library, p, spell)) {
        options << option.key;
    }
    ASSERT_TRUE(options.contains(QStringLiteral("normal"))) << options.join(',').toStdString();
    ASSERT_TRUE(options.contains(QStringLiteral("cleave"))) << options.join(',').toStdString();
    setPool(p, "u", 2);
    const int hand = handSize(p);
    GameEventStorage ges;
    const Paid paid = pay(p, spell, ges, false);
    ASSERT_EQ(paid.code, Response::RespOk) << paid.response.DebugString();
    ASSERT_TRUE(paid.response.paid()) << paid.response.DebugString();
    EXPECT_FALSE(paid.response.alt_cost_paid());
    EXPECT_EQ(pool(p, "u"), 0);
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    EXPECT_EQ(handSize(p), hand + 1);
}

TEST_F(CleaveTest, CleaveCastPaysTheCleaveCostAndRunsTheCleaveLine)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *spell = put(p, "Test Cleave");
    ASSERT_NE(spell, nullptr);
    setPool(p, "u", 4);
    const int hand = handSize(p);
    GameEventStorage ges;
    const Paid paid = pay(p, spell, ges, true);
    ASSERT_EQ(paid.code, Response::RespOk);
    ASSERT_TRUE(paid.response.paid()) << paid.response.DebugString();
    EXPECT_TRUE(paid.response.alt_cost_paid());
    EXPECT_EQ(pool(p, "u"), 0);
    EXPECT_GT(spell->getAltCostPaid(), 0);
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    EXPECT_EQ(handSize(p), hand + 3);
}

TEST_F(CleaveTest, HarmonizeFromTheGraveyardRunsTheNormalLineNotCleave)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *gone = put(p, "Test Harmonize Cleave", ZoneNames::GRAVE);
    ASSERT_NE(gone, nullptr);
    CardToMove back;
    back.set_card_id(gone->getId());
    GameEventStorage moveGes;
    ASSERT_EQ(p->moveCard(moveGes, zone(p, ZoneNames::GRAVE), {&back}, zone(p, ZoneNames::STACK), 0, 0),
              Response::RespOk);
    Server_Card *spell = zone(p, ZoneNames::STACK)->getCard(gone->getId());
    ASSERT_NE(spell, nullptr);
    setPool(p, "u", 2);
    const int life = p->getLifeTotal();
    GameEventStorage ges;
    const Paid paid = pay(p, spell, ges, true);
    ASSERT_EQ(paid.code, Response::RespOk);
    ASSERT_TRUE(paid.response.paid()) << paid.response.DebugString();
    EXPECT_FALSE(spell->isCleaveCast());
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    EXPECT_EQ(p->getLifeTotal(), life + 1);
}

TEST_F(CleaveTest, UnpaidArrowToACleaveOnlyTargetIsRejudgedIllegalAfterANormalPayment)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *spell = put(p, "Test Fierce");
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(spell, nullptr);
    ASSERT_NE(bear, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(arrow(p, spell, players[1], bear, ges), Response::RespOk);
    Server_Arrow *draw = arrowOf(p, spell);
    ASSERT_NE(draw, nullptr);
    EXPECT_EQ(draw->getDrawnLegality(), Server_Arrow::DrawnLegality::Unknown)
        << "a cleave-only target may not stay Legal before the cost is chosen";
    setPool(p, "w", 2);
    const Paid paid = pay(p, spell, ges, false);
    ASSERT_EQ(paid.code, Response::RespOk);
    ASSERT_TRUE(paid.response.paid()) << paid.response.DebugString();
    EXPECT_EQ(draw->getDrawnLegality(), Server_Arrow::DrawnLegality::Illegal)
        << "the normal cost runs the normal line, which does not target an opponent's creature";
    EXPECT_NE(resolve(p, spell, ges), Response::RespOk);
    EXPECT_EQ(zone(p, ZoneNames::STACK)->getCard(spell->getId()), spell);
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCard(bear->getId()), bear);
}

TEST_F(CleaveTest, PayingTheCleaveCostRejudgesAnArrowLegalAndRunsTheCleaveLine)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *spell = put(p, "Test Fierce");
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(spell, nullptr);
    ASSERT_NE(bear, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(arrow(p, spell, players[1], bear, ges), Response::RespOk);
    Server_Arrow *draw = arrowOf(p, spell);
    ASSERT_NE(draw, nullptr);
    ASSERT_EQ(draw->getDrawnLegality(), Server_Arrow::DrawnLegality::Unknown);
    setPool(p, "w", 2);
    const Paid paid = pay(p, spell, ges, true);
    ASSERT_EQ(paid.code, Response::RespOk);
    ASSERT_TRUE(paid.response.paid()) << paid.response.DebugString();
    EXPECT_EQ(draw->getDrawnLegality(), Server_Arrow::DrawnLegality::Legal);
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    EXPECT_EQ(zone(players[1], ZoneNames::GRAVE)->getCard(bear->getId()), bear);
}

TEST_F(CleaveTest, APaymentDoesNotRejudgeTheArrowsOfASpellWithoutACleaveLine)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *spell = put(p, "Test Tapped Bolt");
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(spell, nullptr);
    ASSERT_NE(bear, nullptr);
    bear->setTapped(true);
    GameEventStorage ges;
    ASSERT_EQ(arrow(p, spell, players[1], bear, ges), Response::RespOk);
    Server_Arrow *draw = arrowOf(p, spell);
    ASSERT_NE(draw, nullptr);
    ASSERT_EQ(draw->getDrawnLegality(), Server_Arrow::DrawnLegality::Legal);
    bear->setTapped(false); // the target stops being legal before the cost is paid
    setPool(p, "u", 1);
    const Paid paid = pay(p, spell, ges, false);
    ASSERT_EQ(paid.code, Response::RespOk);
    ASSERT_TRUE(paid.response.paid()) << paid.response.DebugString();
    EXPECT_EQ(draw->getDrawnLegality(), Server_Arrow::DrawnLegality::Legal)
        << "only a card with a cleave line rejudges its arrows when a cost is paid";
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    EXPECT_EQ(zone(p, ZoneNames::GRAVE)->getCard(spell->getId()), spell);
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCard(bear->getId()), bear);
}

TEST_F(CleaveTest, CardSupportAdvertisesTheCleaveCost)
{
    startGame();
    Response_CardSupport support;
    ASSERT_TRUE(serverrules::describeCardSupport(&server.library, QStringLiteral("Test Cleave"), QString(), support));
    ASSERT_EQ(support.alt_costs_size(), 1);
    EXPECT_EQ(support.alt_costs(0).text(), "Cleave {3}{U}");
    EXPECT_EQ(support.alt_costs(0).cost(), "3 U");
    EXPECT_TRUE(support.alt_costs(0).automated());
}

} // namespace
