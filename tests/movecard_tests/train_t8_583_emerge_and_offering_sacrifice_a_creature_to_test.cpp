/** @file train_t8_583_emerge_and_offering_sacrifice_a_creature_to_test.cpp
 *  @brief KW-EMERGE (CR 702.119): a spell cast for its emerge cost sacrifices a creature (or the permanent its selector
 *         names) and pays the emerge cost reduced by the sacrificed permanent's mana value, generic mana only; the
 *         sacrifice is picked first, and undoing the payment puts the permanent back. Made-up cards in Forge syntax.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_prompt.h"
#include "game/server_rules_capabilities.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <QStringList>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deal_combat_damage.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_declare_blocker.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_create_token.pb.h>
#include <libcockatrice/protocol/pb/event_destroy_card.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_move_card.pb.h>
#include <libcockatrice/protocol/pb/event_reveal_cards.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_card_support.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/alt_cast_spec.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng;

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
    void sendProtocolItem(const GameEventContainer &item) override
    {
        for (const GameEvent &event : item.event_list()) {
            seen.append(event);
        }
    }
    QList<GameEvent> seen; ///< every game event this client was sent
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
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"ogre", "Name:Test Ogre\nManaCost:2 G\nTypes:Creature Ogre\nPT:4/4\n"},
    {"titan", "Name:Test Titan\nManaCost:7 G\nTypes:Creature Giant\nPT:9/9\n"},
    {"rock", "Name:Test Rock\nManaCost:2\nTypes:Artifact\n"},
    {"gryff", "Name:Test Gryff\nManaCost:7\nTypes:Creature Eldrazi Hippogriff\nPT:3/4\nK:Emerge:5 U\n"},
    {"crab", "Name:Test Crab\nManaCost:8\nTypes:Creature Eldrazi\nPT:5/5\nK:Emerge:5 B B:Artifact\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Bear", "Test Ogre", "Test Titan", "Test Rock", "Test Gryff", "Test Crab"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 40; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

constexpr int kEndStep = 10;

class EmergeTest : public ::testing::Test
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
        game->setActivePhase(3); // FLASH-TIMING: first main phase, so sorcery-speed casts are allowed
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from hand or library to @p to and returns it.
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

    static void move(Server_Player *player, Server_Card *card, const char *from, const char *to)
    {
        CardToMove cardToMove;
        cardToMove.set_card_id(card->getId());
        GameEventStorage ges;
        ASSERT_EQ(player->moveCard(ges, zone(player, from), {&cardToMove}, zone(player, to), 0, 0), Response::RespOk);
    }

    static Server_Counter *counter(Server_Player *player, const QString &name)
    {
        for (Server_Counter *c : player->getCounters()) {
            if (c->getName() == name) {
                return c;
            }
        }
        return nullptr;
    }

    static int pool(Server_Player *player, const QString &name)
    {
        const Server_Counter *c = counter(player, name);
        return c ? c->getCount() : -1;
    }

    static void setPool(Server_Player *player, const QString &name, int value)
    {
        Server_Counter *c = counter(player, name);
        ASSERT_NE(c, nullptr);
        ASSERT_TRUE(c->setCount(value) || c->getCount() == value);
    }

    Response::ResponseCode send(Server_Player *player, const GameCommand &command, GameEventStorage &ges)
    {
        ResponseContainer rc(0);
        return player->processGameCommand(command, rc, ges);
    }

    Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        GameEventStorage ges;
        const Response::ResponseCode code = send(player, command, ges);
        ges.sendToGame(game);
        return code;
    }

    /// Pays for @p spell from a pool of @p green green and @p blue blue mana with the alternative cost.
    Response_PayCost
    pay(Server_Player *player, const Server_Card *spell, bool alt, int green, int blue = 0, int black = 0)
    {
        setPool(player, "g", green);
        setPool(player, "u", blue);
        setPool(player, "b", black);
        Command_PayCost cmd;
        cmd.set_card_id(spell->getId());
        cmd.set_alt_cost(alt);
        ResponseContainer rc(0);
        GameEventStorage ges;
        player->cmdPayCost(cmd, rc, ges);
        auto *response = dynamic_cast<Response_PayCost *>(rc.getResponseExtension());
        return response ? *response : Response_PayCost();
    }

    static bool in(Server_Player *player, const char *name, const Server_Card *card)
    {
        return zone(player, name)->getCards().contains(const_cast<Server_Card *>(card));
    }

    /// Starts the emerge payment of @p spell and answers the sacrifice prompt with @p victim.
    /// The payment must answer @p expected.
    void answerSacrifice(Server_Player *player,
                         const Server_Card *victim,
                         Response::ResponseCode expected = Response::RespOk)
    {
        const PendingResolve *prompt = game->getPendingResolve();
        ASSERT_NE(prompt, nullptr);
        int index = -1;
        for (int i = 0; i < prompt->spec.options.size(); ++i) {
            if (prompt->spec.options[i].cardId == victim->getId()) {
                index = i;
            }
        }
        ASSERT_GE(index, 0) << "the victim is offered";
        Command_PromptResponse cmd;
        cmd.set_prompt_id(prompt->promptId);
        cmd.add_option(index);
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(player->cmdPromptResponse(cmd, rc, ges), expected);
    }

    static Response::ResponseCode undoMana(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoMana cmd;
        ResponseContainer rc(0);
        return player->cmdUndoMana(cmd, rc, ges);
    }
};

// Wretched Gryff: sacrificing a 3-MV creature makes {5}{U} cost {2}{U}; the sacrifice is picked first.
TEST_F(EmergeTest, SacrificeAThreeValueCreatureAndPayTwoGenericAndBlue)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *ogre = put(p, "Test Ogre");
    Server_Card *gryff = put(p, "Test Gryff", ZoneNames::STACK);
    ASSERT_TRUE(ogre && gryff);
    EXPECT_FALSE(pay(p, gryff, true, 2, 1).paid()) << "it asks what to sacrifice first";
    EXPECT_TRUE(in(p, ZoneNames::TABLE, ogre)) << "nothing is sacrificed until the pick is made";
    answerSacrifice(p, ogre);
    EXPECT_TRUE(in(p, ZoneNames::GRAVE, ogre)) << "the creature is sacrificed";
    EXPECT_EQ(pool(p, "g"), 0);
    EXPECT_EQ(pool(p, "u"), 0) << "{2}{U} was charged";
}

TEST_F(EmergeTest, TooLittleManaForTheReducedPriceIsNotPaid)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *bear = put(p, "Test Bear"); // MV 2: {3}{U} remains
    Server_Card *gryff = put(p, "Test Gryff", ZoneNames::STACK);
    ASSERT_TRUE(bear && gryff);
    EXPECT_FALSE(pay(p, gryff, true, 2, 1).paid());
    answerSacrifice(p, bear, Response::RespContextError); // refused: not paid
    EXPECT_EQ(pool(p, "g"), 2) << "a pool that is short is not spent";
    EXPECT_EQ(pool(p, "u"), 1);
}

// The reduction never touches the coloured part: a 9-value creature leaves {U}.
TEST_F(EmergeTest, TheReductionIsGenericOnly)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *titan = put(p, "Test Titan");
    Server_Card *gryff = put(p, "Test Gryff", ZoneNames::STACK);
    ASSERT_TRUE(titan && gryff);
    EXPECT_FALSE(pay(p, gryff, true, 0, 1).paid());
    answerSacrifice(p, titan);
    EXPECT_EQ(pool(p, "u"), 0) << "only {U} was charged";
    EXPECT_TRUE(in(p, ZoneNames::GRAVE, titan));
}

TEST_F(EmergeTest, UndoPutsTheSacrificedCreatureBack)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *ogre = put(p, "Test Ogre");
    Server_Card *gryff = put(p, "Test Gryff", ZoneNames::STACK);
    ASSERT_TRUE(ogre && gryff);
    EXPECT_FALSE(pay(p, gryff, true, 2, 1).paid());
    answerSacrifice(p, ogre);
    ASSERT_TRUE(in(p, ZoneNames::GRAVE, ogre));
    GameEventStorage ges;
    ASSERT_EQ(undoMana(p, ges), Response::RespOk);
    EXPECT_TRUE(in(p, ZoneNames::TABLE, ogre)) << "one unit: the creature is back";
    EXPECT_EQ(pool(p, "g"), 2);
    EXPECT_EQ(pool(p, "u"), 1);
}

TEST_F(EmergeTest, WithoutACreatureItCannotBePaidAlternatively)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *gryff = put(p, "Test Gryff", ZoneNames::STACK);
    ASSERT_NE(gryff, nullptr);
    EXPECT_FALSE(pay(p, gryff, true, 5, 1).paid());
    EXPECT_EQ(game->getPendingResolve(), nullptr) << "nothing to sacrifice, nothing asked";
    EXPECT_EQ(pool(p, "g"), 5) << "the full price is never paid silently";
}

// Crabomination-style selector: the third field names the permanent that may be sacrificed.
TEST_F(EmergeTest, TheSelectorVariantSacrificesAnArtifactOnly)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *bear = put(p, "Test Bear");
    Server_Card *rock = put(p, "Test Rock");
    Server_Card *crab = put(p, "Test Crab", ZoneNames::STACK);
    ASSERT_TRUE(bear && rock && crab);
    EXPECT_FALSE(pay(p, crab, true, 3, 0, 2).paid());
    const PendingResolve *prompt = game->getPendingResolve();
    ASSERT_NE(prompt, nullptr);
    ASSERT_EQ(prompt->spec.options.size(), 1) << "the creature is not offered";
    answerSacrifice(p, rock);
    EXPECT_TRUE(in(p, ZoneNames::GRAVE, rock));
    EXPECT_TRUE(in(p, ZoneNames::TABLE, bear));
    EXPECT_EQ(pool(p, "g"), 0) << "{3}{B}{B}: 5 generic less the artifact's 2";
    EXPECT_EQ(pool(p, "b"), 0);
}

TEST(EmergeScript, ExpandsToAnAlternativeCostThePaymentReads)
{
    const rules::CardScript script = rules::CardScript::parse(
        QStringLiteral("Name:Test Gryff\nManaCost:7\nTypes:Creature Eldrazi\nPT:3/4\nK:Emerge:5 U\n"));
    const QList<rules::AlternativeCostStatic> alts = rules::AlternativeCostStatic::forSpell(script.faces.value(0));
    ASSERT_EQ(alts.size(), 1);
    EXPECT_TRUE(alts[0].isSupported()) << alts[0].reasons.join(", ").toStdString();
    EXPECT_TRUE(alts[0].emerge);
    ASSERT_EQ(alts[0].picks.size(), 1);
    EXPECT_EQ(alts[0].picks[0].kind, rules::AltCostPick::Sacrifice);
}

} // namespace
