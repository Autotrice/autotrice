/** @file t8_407_damage_prevention_filters_test.cpp
 *  @brief t8-407: damage prevention filters. A chosen-source prevention shield with no `ValidTarget$` stops the chosen
 *         source's damage to any victim (a player or a card), and a redirect line is still not kept as a shield.
 *         Made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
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
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effects/effect_static.h>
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
    {"bolt", "Name:Test Bolt\nManaCost:R\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Any | NumDmg$ 3\n"},
    {"bluebolt", "Name:Test Blue Bolt\nManaCost:U\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Any | NumDmg$ 3\n"},
    // The Penance / Pay No Heed shape: a chosen-source shield with no ValidTarget$ at all (any victim).
    {"anyward", "Name:Test Any Ward\nManaCost:W\nTypes:Instant\n"
                "A:SP$ ChooseSource | Defined$ You | Choices$ Card,Emblem | SubAbility$ DBShield\n"
                "SVar:DBShield:DB$ Effect | Name$ Test Any Ward Shield | ReplacementEffects$ RPrevent\n"
                "SVar:RPrevent:Event$ DamageDone | ValidSource$ Card.ChosenCardStrict,Emblem.ChosenCard | "
                "Prevent$ True | Description$ Prevent it.\n"},
    // The Reflect Damage shape: the chosen source's damage is dealt to its controller instead (#3854).
    {"reflect", "Name:Test Reflect\nManaCost:W\nTypes:Instant\n"
                "A:SP$ ChooseSource | Defined$ You | Choices$ Card,Emblem | SubAbility$ DBShield\n"
                "SVar:DBShield:DB$ Effect | Name$ Test Reflect Shield | ReplacementEffects$ RSend\n"
                "SVar:RSend:Event$ DamageDone | ValidSource$ Card.ChosenCardStrict,Emblem.ChosenCard | "
                "ReplaceWith$ Send | DamageTarget$ ReplacedSourceController | "
                "Description$ Send it to the source's controller.\n"
                "SVar:Send:DB$ ReplaceEffect | VarName$ Affected | VarValue$ ReplacedSourceController | "
                "VarType$ Player | SubAbility$ Exile\n"
                "SVar:Exile:DB$ ChangeZone | Defined$ Self | Origin$ Command | Destination$ Exile\n"},
    // The Burrenton Forge-Tender shape: the Effect is gated on the chosen card, and the prevention has no victim.
    {"gatedward", "Name:Test Gated Ward\nManaCost:W\nTypes:Instant\n"
                  "A:SP$ ChooseSource | Defined$ You | Choices$ Card | SubAbility$ DBEffect\n"
                  "SVar:DBEffect:DB$ Effect | ReplacementEffects$ RPrevent | SubAbility$ DBCleanup | "
                  "ConditionDefined$ ChosenCard | ConditionPresent$ Card | ConditionCompare$ GE1\n"
                  "SVar:RPrevent:Event$ DamageDone | ValidSource$ Card.ChosenCardStrict | Prevent$ True | "
                  "Description$ Prevent it.\n"
                  "SVar:DBCleanup:DB$ Cleanup | ClearChosenCard$ True\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 30; ++i) {
        deck.addCard(i % 3 == 0 ? "Test Bear" : i % 3 == 1 ? "Test Bolt" : "Test Any Ward", "main");
    }
    deck.addCard("Test Blue Bolt", "main");
    deck.addCard("Test Reflect", "main");
    deck.addCard("Test Gated Ward", "main");
    return deck.writeToString_Native().toStdString();
}

class DamagePreventionFiltersTest : public ::testing::Test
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

    void startGame(bool automate = true)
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
                          .commanderRules = false,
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
        resolveFromUnder(player, cmd.card_id(), ges);
        return player->cmdResolveCard(cmd, rc, ges);
    }
};

Response::ResponseCode arrow(const Server_Card *spell, Server_ArrowTarget *target)
{
    Command_CreateArrow cmd;
    Server_Player *owner = qobject_cast<Server_Player *>(spell->getZone()->getPlayer());
    cmd.set_start_player_id(owner->getPlayerId());
    cmd.set_start_zone(ZoneNames::STACK);
    cmd.set_start_card_id(spell->getId());
    if (auto *card = dynamic_cast<Server_Card *>(target)) {
        cmd.set_target_player_id(card->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(ZoneNames::TABLE);
        cmd.set_target_card_id(card->getId());
    } else {
        cmd.set_target_player_id(dynamic_cast<Server_Player *>(target)->getPlayerId());
    }
    ResponseContainer rc(0);
    GameEventStorage ges;
    return owner->cmdCreateArrow(cmd, rc, ges);
}

int life(Server_Player *player)
{
    return player->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
}

// The picker offers the permanents and spells that match; the answer is the option naming @p card.
Response::ResponseCode pick(Server_Game *game, Server_Player *chooser, const Server_Card *card, GameEventStorage &ges)
{
    Command_PromptResponse cmd;
    cmd.set_prompt_id(game->getPendingResolve()->promptId);
    const auto &options = game->getPendingResolve()->spec.options;
    for (int i = 0; i < options.size(); ++i) {
        if (options[i].cardId == card->getId() && options[i].playerId == card->getZone()->getPlayer()->getPlayerId()) {
            cmd.add_option(unsigned(i));
        }
    }
    ResponseContainer rc(0);
    return chooser->cmdPromptResponse(cmd, rc, ges);
}

// Chooses @p chosen as the source of the @p ward spell on the stack.
void chooseSource(Server_Game *game, Server_Player *caster, Server_Card *ward, const Server_Card *chosen)
{
    Command_ResolveCard cmd;
    cmd.set_card_id(ward->getId());
    ResponseContainer rc(0);
    GameEventStorage ges;
    resolveFromUnder(caster, cmd.card_id(), ges);
    ASSERT_EQ(caster->cmdResolveCard(cmd, rc, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    GameEventStorage done;
    ASSERT_EQ(pick(game, caster, chosen, done), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
}

// The parser reads a no-target chosen-source line as a shield.
TEST(T8_407DamagePreventionFilters, ChosenSourceWithNoValidTargetIsASupportedShield)
{
    rules::CardFace face;
    face.svars.insert(QStringLiteral("RP"),
                      QStringLiteral("Event$ DamageDone | ValidSource$ Card.ChosenCardStrict,Emblem.ChosenCard | "
                                     "Prevent$ True | Description$ Prevent it."));
    const rules::EffectStaticSpec spec = rules::EffectStaticSpec::parse(
        rules::ScriptAbility::parse(QStringLiteral("DB$ Effect | ReplacementEffects$ RP")), face.svars);
    EXPECT_TRUE(spec.supported()) << spec.reasons.join(",").toStdString();
}

// The Burrenton Forge-Tender shape, end to end: the Effect is gated on the chosen card the earlier ChooseSource
// link picked, and the prevention names no victim, so the shield covers damage to anything.
TEST_F(DamagePreventionFiltersTest, GatedChosenSourceShieldCoversAnyVictim)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear");
    Server_Card *boltA = put(players[1], "Test Bolt", ZoneNames::STACK);
    Server_Card *ward = put(players[0], "Test Gated Ward", ZoneNames::STACK);
    ASSERT_TRUE(bear && boltA && ward);
    chooseSource(game, players[0], ward, boltA);
    EXPECT_GT(game->preventShieldOf(0, -1, boltA), 0);

    ASSERT_EQ(arrow(boltA, bear), Response::RespOk);
    GameEventStorage g1;
    ASSERT_EQ(resolve(players[1], boltA, g1), Response::RespOk);
    EXPECT_EQ(bear->getDamage(), 0);
}

// A redirect line (Reflect Damage) is not a prevention shield: the shield has no field to send the damage on.
TEST(T8_407DamagePreventionFilters, ChosenSourceRedirectStaysManual)
{
    rules::CardFace face;
    face.svars.insert(
        QStringLiteral("RP"),
        QStringLiteral("Event$ DamageDone | ValidSource$ Card.ChosenCardStrict,Emblem.ChosenCard | "
                       "ReplaceWith$ Send | DamageTarget$ ReplacedSourceController | Description$ Send it.\n"
                       "Send:DB$ ReplaceEffect | VarName$ Affected | VarValue$ ReplacedSourceController | "
                       "VarType$ Player | SubAbility$ Exile\n"
                       "Exile:DB$ ChangeZone | Defined$ Self | Origin$ Command | Destination$ Exile"));
    const rules::EffectStaticSpec spec = rules::EffectStaticSpec::parse(
        rules::ScriptAbility::parse(QStringLiteral("DB$ Effect | ReplacementEffects$ RP")), face.svars);
    EXPECT_FALSE(spec.supported());
}

// The no-target shield stops the chosen source's damage to another player, not only to its controller.
TEST_F(DamagePreventionFiltersTest, NoTargetShieldPreventsDamageToAnotherPlayer)
{
    startGame();
    Server_Card *boltA = put(players[1], "Test Bolt", ZoneNames::STACK);
    Server_Card *boltB = put(players[1], "Test Bolt", ZoneNames::STACK);
    Server_Card *ward = put(players[0], "Test Any Ward", ZoneNames::STACK);
    ASSERT_TRUE(boltA && boltB && ward);
    chooseSource(game, players[0], ward, boltA);
    EXPECT_GT(game->preventShieldOf(0, -1, boltA), 0);

    ASSERT_EQ(arrow(boltA, players[1]), Response::RespOk);
    GameEventStorage g1;
    ASSERT_EQ(resolve(players[1], boltA, g1), Response::RespOk);
    EXPECT_EQ(life(players[1]), 40);

    // Another source is not stopped.
    ASSERT_EQ(arrow(boltB, players[1]), Response::RespOk);
    GameEventStorage g2;
    ASSERT_EQ(resolve(players[1], boltB, g2), Response::RespOk);
    EXPECT_EQ(life(players[1]), 37);
}

// The same shield stops damage dealt to a creature (the card victim keeps its controller's shield).
TEST_F(DamagePreventionFiltersTest, NoTargetShieldPreventsDamageToACreature)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear");
    bear->setPT("5/5"); // survives the second bolt, so its damage counters can be read
    Server_Card *boltA = put(players[1], "Test Bolt", ZoneNames::STACK);
    Server_Card *boltB = put(players[1], "Test Bolt", ZoneNames::STACK);
    Server_Card *ward = put(players[0], "Test Any Ward", ZoneNames::STACK);
    ASSERT_TRUE(bear && boltA && boltB && ward);
    chooseSource(game, players[0], ward, boltA);
    EXPECT_GT(game->preventShieldOf(1, bear->getId(), boltA), 0);

    ASSERT_EQ(arrow(boltA, bear), Response::RespOk);
    GameEventStorage g1;
    ASSERT_EQ(resolve(players[1], boltA, g1), Response::RespOk);
    EXPECT_EQ(bear->getDamage(), 0);

    ASSERT_EQ(arrow(boltB, bear), Response::RespOk);
    GameEventStorage g2;
    ASSERT_EQ(resolve(players[1], boltB, g2), Response::RespOk);
    EXPECT_EQ(bear->getDamage(), 3);
}

// Undoing the prevented damage brings the shield back.
TEST_F(DamagePreventionFiltersTest, NoTargetShieldUseUndoes)
{
    startGame();
    Server_Card *boltA = put(players[1], "Test Bolt", ZoneNames::STACK);
    Server_Card *ward = put(players[0], "Test Any Ward", ZoneNames::STACK);
    ASSERT_TRUE(boltA && ward);
    chooseSource(game, players[0], ward, boltA);

    ASSERT_EQ(arrow(boltA, players[1]), Response::RespOk);
    GameEventStorage g1;
    ASSERT_EQ(resolve(players[1], boltA, g1), Response::RespOk);
    EXPECT_EQ(life(players[1]), 40);

    Command_UndoResolve undo;
    ResponseContainer rc(0);
    GameEventStorage u1;
    ASSERT_EQ(players[1]->cmdUndoResolve(undo, rc, u1), Response::RespOk);
    EXPECT_EQ(life(players[1]), 40);
    EXPECT_GT(game->preventShieldOf(0, -1, boltA), 0);
}

// The redirect line makes a shield that deals the damage to the source's controller instead (#3854).
TEST_F(DamagePreventionFiltersTest, RedirectLineSendsTheDamageToTheSourcesController)
{
    startGame();
    Server_Card *boltA = put(players[1], "Test Bolt", ZoneNames::STACK);
    Server_Card *reflect = put(players[0], "Test Reflect", ZoneNames::STACK);
    ASSERT_TRUE(boltA && reflect);
    chooseSource(game, players[0], reflect, boltA);
    EXPECT_GT(game->preventShieldOf(0, -1, boltA, true), 0);

    ASSERT_EQ(arrow(boltA, players[0]), Response::RespOk);
    GameEventStorage g1;
    ASSERT_EQ(resolve(players[1], boltA, g1), Response::RespOk);
    EXPECT_EQ(life(players[0]), 40);
    EXPECT_EQ(life(players[1]), 37);
}

} // namespace
