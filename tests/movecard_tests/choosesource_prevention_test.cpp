/** @file choosesource_prevention_test.cpp
 *  @brief Penance: ChooseSource picker and once-only source shield: Penance: ChooseSource picker and once-only source
 * shield Uses made-up scripts only.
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
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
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
    {"bolt", "Name:Test Bolt\nManaCost:R\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Any | NumDmg$ 3\n"},
    // The whole Penance shape: pick a source, then an Effect whose line prevents the next damage from it to you.
    {"sentinel", "Name:Test Sentinel\nManaCost:W\nTypes:Instant\n"
                 "A:SP$ ChooseSource | Defined$ You | Choices$ Card,Emblem | SubAbility$ DBShield\n"
                 "SVar:DBShield:DB$ Effect | Name$ Test Sentinel Shield | ReplacementEffects$ RPrevent\n"
                 "SVar:RPrevent:Event$ DamageDone | ValidSource$ Card.ChosenCardStrict,Emblem.ChosenCard | "
                 "ValidTarget$ You | ReplaceWith$ Exile | PreventionEffect$ True | Description$ Prevent it.\n"
                 "SVar:Exile:DB$ ChangeZone | Defined$ Self | Origin$ Command | Destination$ Exile\n"},
    {"bluebolt", "Name:Test Blue Bolt\nManaCost:U\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Any | NumDmg$ 3\n"},
    // Narrowed to a red source: the colour is judged when the shield is made, against the chosen card.
    {"redsentinel", "Name:Test Red Sentinel\nManaCost:W\nTypes:Instant\n"
                    "A:SP$ ChooseSource | Defined$ You | Choices$ Card | SubAbility$ DBShield\n"
                    "SVar:DBShield:DB$ Effect | Name$ Test Red Shield | ReplacementEffects$ RPrevent\n"
                    "SVar:RPrevent:Event$ DamageDone | ValidSource$ Card.ChosenCardStrict+RedSource | "
                    "ValidTarget$ You | ReplaceWith$ Exile | PreventionEffect$ True | Description$ Prevent it.\n"
                    "SVar:Exile:DB$ ChangeZone | Defined$ Self | Origin$ Command | Destination$ Exile\n"},
    // t8-801: the Deflecting Palm shape: the prevented damage is dealt to the chosen source's controller instead.
    {"reflector", "Name:Test Reflector\nManaCost:R W\nTypes:Instant\n"
                  "A:SP$ ChooseSource | Choices$ Card,Emblem | SubAbility$ DBShield\n"
                  "SVar:DBShield:DB$ Effect | Name$ Test Reflector Shield | ReplacementEffects$ RPrevent\n"
                  "SVar:RPrevent:Event$ DamageDone | ValidSource$ Card.ChosenCardStrict,Emblem.ChosenCard | "
                  "ValidTarget$ You | ReplaceWith$ Reflect | PreventionEffect$ True | Description$ Prevent it.\n"
                  "SVar:Reflect:DB$ DealDamage | Defined$ ChosenCardController | DamageSource$ EffectSource | "
                  "NumDmg$ X | SubAbility$ Exile\n"
                  "SVar:Exile:DB$ ChangeZone | Defined$ Self | Origin$ Command | Destination$ Exile\n"
                  "SVar:X:ReplaceCount$DamageAmount\n"},
    {"worship", "Name:Test Worship\nManaCost:2 W\nTypes:Enchantment\n"
                "R:Event$ LifeReduced | ActiveZones$ Battlefield | ValidPlayer$ You.lifeGE1 | Result$ LT1 | "
                "IsDamage$ True | ReplaceWith$ ReduceLoss | Description$ Damage can't reduce you below 1.\n"
                "SVar:ReduceLoss:DB$ ReplaceEffect | VarName$ Amount | VarValue$ X\n"
                "SVar:X:ReplaceCount$Amount/LimitMax.Difference\n"
                "SVar:Difference:Count$YourLifeTotal/Minus.1\n"},
    // Not once only: every damage from the chosen source to you this turn is prevented.
    {"plainsentinel", "Name:Test Plain Sentinel\nManaCost:W\nTypes:Instant\n"
                      "A:SP$ ChooseSource | Defined$ You | Choices$ Card | SubAbility$ DBShield\n"
                      "SVar:DBShield:DB$ Effect | Name$ Test Plain Shield | ReplacementEffects$ RPrevent\n"
                      "SVar:RPrevent:Event$ DamageDone | ValidSource$ Card.ChosenCard | ValidTarget$ You | "
                      "Prevent$ True | Description$ Prevent it.\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 30; ++i) {
        deck.addCard(i % 3 == 0 ? "Test Bear" : i % 3 == 1 ? "Test Bolt" : "Test Sentinel", "main");
    }
    deck.addCard("Test Red Sentinel", "main");
    deck.addCard("Test Blue Bolt", "main");
    deck.addCard("Test Plain Sentinel", "main");
    deck.addCard("Test Reflector", "main");
    deck.addCard("Test Worship", "main");
    return deck.writeToString_Native().toStdString();
}

class ChoosesourcePreventionTest : public ::testing::Test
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
};

Response::ResponseCode arrow(const Server_Card *spell, Server_ArrowTarget *target)
{
    Command_CreateArrow cmd;
    Server_Player *owner = qobject_cast<Server_Player *>(spell->getZone()->getPlayer());
    cmd.set_start_player_id(owner->getPlayerId());
    cmd.set_start_zone(ZoneNames::STACK);
    cmd.set_start_card_id(spell->getId());
    cmd.set_target_player_id(dynamic_cast<Server_Player *>(target)->getPlayerId());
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
} // namespace

namespace
{

// Two bolts are on the stack, the sentinel chooses the first: only its damage to the chooser is prevented, once.
TEST_F(ChoosesourcePreventionTest, ChosenSourceDamagePreventedOnceOnlyAndUndone)
{
    startGame();
    Server_Card *boltA = put(players[1], "Test Bolt", ZoneNames::STACK);
    Server_Card *boltB = put(players[1], "Test Bolt", ZoneNames::STACK);
    Server_Card *sentinel = put(players[0], "Test Sentinel", ZoneNames::STACK);
    ASSERT_TRUE(boltA && boltB && sentinel);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], sentinel, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::PickCards);
    GameEventStorage done;
    ASSERT_EQ(pick(game, players[0], boltA, done), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    // The shield belongs to the chosen source only.
    EXPECT_GT(game->preventShieldOf(0, -1, boltA), 0);
    EXPECT_EQ(game->preventShieldOf(0, -1, boltB), 0);

    // Another source is not stopped and leaves the shield alone.
    ASSERT_EQ(arrow(boltB, players[0]), Response::RespOk);
    GameEventStorage g2;
    ASSERT_EQ(resolve(players[1], boltB, g2), Response::RespOk);
    EXPECT_EQ(life(players[0]), 37);
    EXPECT_GT(game->preventShieldOf(0, -1, boltA), 0);

    // The chosen source is prevented, and the shield is gone afterwards.
    ASSERT_EQ(arrow(boltA, players[0]), Response::RespOk);
    GameEventStorage g3;
    ASSERT_EQ(resolve(players[1], boltA, g3), Response::RespOk);
    EXPECT_EQ(life(players[0]), 37);
    EXPECT_EQ(game->preventShieldOf(0, -1, boltA), 0);

    // Undo the prevented bolt: the damage and the whole shield are back; undo the other bolt, then the sentinel.
    Command_UndoResolve undo;
    ResponseContainer rc(0);
    GameEventStorage u1;
    ASSERT_EQ(players[1]->cmdUndoResolve(undo, rc, u1), Response::RespOk);
    EXPECT_EQ(life(players[0]), 37);
    EXPECT_GT(game->preventShieldOf(0, -1, boltA), 0);
    GameEventStorage u2;
    ASSERT_EQ(players[1]->cmdUndoResolve(undo, rc, u2), Response::RespOk);
    EXPECT_EQ(life(players[0]), 40);
    GameEventStorage u3;
    ASSERT_EQ(players[0]->cmdUndoResolve(undo, rc, u3), Response::RespOk);
    EXPECT_EQ(game->preventShieldOf(0, -1, nullptr), 0);
}

// The chooser may pick another player's face-down creature, but isn't told which card it is.
TEST_F(ChoosesourcePreventionTest, AnotherPlayersFaceDownCreatureIsOfferedWithoutItsName)
{
    startGame();
    Server_Card *theirs = put(players[1], "Test Bear");
    Server_Card *mine = put(players[0], "Test Bear");
    Server_Card *sentinel = put(players[0], "Test Sentinel", ZoneNames::STACK);
    ASSERT_TRUE(theirs && mine && sentinel);
    theirs->setFaceDown(true);
    mine->setFaceDown(true);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], sentinel, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    QString theirLabel;
    QString myLabel;
    for (const auto *item : ges.getGameEventList()) {
        if (!item->getGameEvent().HasExtension(Event_PromptRequest::ext)) {
            continue;
        }
        const ServerInfo_Prompt &prompt = item->getGameEvent().GetExtension(Event_PromptRequest::ext).prompt();
        for (const ServerInfo_Prompt::Option &option : prompt.options()) {
            if (option.zone_name() != ZoneNames::TABLE) {
                continue;
            }
            if (option.player_id() == players[1]->getPlayerId() && option.card_id() == theirs->getId()) {
                theirLabel = QString::fromStdString(option.label());
            } else if (option.player_id() == players[0]->getPlayerId() && option.card_id() == mine->getId()) {
                myLabel = QString::fromStdString(option.label());
            }
        }
    }
    EXPECT_EQ(theirLabel.toStdString(), "a face-down card");
    EXPECT_EQ(myLabel.toStdString(), "Test Bear") << "you may look at your own";
    GameEventStorage done;
    ASSERT_EQ(pick(game, players[0], theirs, done), Response::RespOk);
    EXPECT_GT(game->preventShieldOf(0, -1, theirs), 0);
}

TEST_F(ChoosesourcePreventionTest, ReflectingShieldDealsThePreventedDamageToTheSourcesControllerAndUndoes)
{
    startGame();
    Server_Card *bolt = put(players[1], "Test Bolt", ZoneNames::STACK);
    Server_Card *reflector = put(players[0], "Test Reflector", ZoneNames::STACK);
    ASSERT_TRUE(bolt && reflector);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], reflector, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    GameEventStorage done;
    ASSERT_EQ(pick(game, players[0], bolt, done), Response::RespOk);
    ASSERT_GT(game->preventShieldOf(0, -1, bolt), 0);

    ASSERT_EQ(arrow(bolt, players[0]), Response::RespOk);
    GameEventStorage g2;
    ASSERT_EQ(resolve(players[1], bolt, g2), Response::RespOk);
    EXPECT_EQ(life(players[0]), 40); // prevented
    EXPECT_EQ(life(players[1]), 37); // the bolt's controller takes that much
    EXPECT_EQ(game->preventShieldOf(0, -1, bolt), 0);

    Command_UndoResolve undo;
    ResponseContainer rc(0);
    GameEventStorage u1;
    ASSERT_EQ(players[1]->cmdUndoResolve(undo, rc, u1), Response::RespOk);
    EXPECT_EQ(life(players[0]), 40);
    EXPECT_EQ(life(players[1]), 40);
    EXPECT_GT(game->preventShieldOf(0, -1, bolt), 0);
}

// The reflected damage is damage: a LifeReduced damage floor (Worship) on the source's controller limits it.
TEST_F(ChoosesourcePreventionTest, ReflectedDamageIsLimitedByADamageFloor)
{
    startGame();
    put(players[1], "Test Worship", ZoneNames::TABLE);
    GameEventStorage setup;
    players[1]->changeLife(-38, setup); // 40 -> 2
    ASSERT_EQ(life(players[1]), 2);
    Server_Card *bolt = put(players[1], "Test Bolt", ZoneNames::STACK);
    Server_Card *reflector = put(players[0], "Test Reflector", ZoneNames::STACK);
    ASSERT_TRUE(bolt && reflector);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], reflector, ges), Response::RespOk);
    GameEventStorage done;
    ASSERT_EQ(pick(game, players[0], bolt, done), Response::RespOk);
    ASSERT_EQ(arrow(bolt, players[0]), Response::RespOk);
    GameEventStorage g2;
    ASSERT_EQ(resolve(players[1], bolt, g2), Response::RespOk);
    EXPECT_EQ(life(players[0]), 40);
    EXPECT_EQ(life(players[1]), 1) << "3 reflected damage from 2 life stops at the floor";
}

TEST_F(ChoosesourcePreventionTest, ChosenSourceThatMovedIsAnotherObject)
{
    startGame();
    Server_Card *boltA = put(players[1], "Test Bolt", ZoneNames::STACK);
    Server_Card *sentinel = put(players[0], "Test Sentinel", ZoneNames::STACK);
    ASSERT_TRUE(boltA && sentinel);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], sentinel, ges), Response::RespOk);
    GameEventStorage done;
    if (game->getPendingResolve()) {
        ASSERT_EQ(pick(game, players[0], boltA, done), Response::RespOk);
    }
    ASSERT_GT(game->preventShieldOf(0, -1, boltA), 0);
    // A card that left the stack and came back is a new object: the shield no longer names it.
    EndOfTurnBuff shield = game->getEotBuffs().first();
    EXPECT_TRUE(Server_Game::preventShieldFrom(shield, boltA));
    shield.preventSourceZoneChanges += 1;
    EXPECT_FALSE(Server_Game::preventShieldFrom(shield, boltA));
    EXPECT_FALSE(Server_Game::preventShieldFrom(shield, nullptr));
}

TEST_F(ChoosesourcePreventionTest, StalePickChangesNothing)
{
    startGame();
    Server_Card *boltA = put(players[1], "Test Bolt", ZoneNames::STACK);
    put(players[1], "Test Bolt", ZoneNames::STACK);
    Server_Card *sentinel = put(players[0], "Test Sentinel", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], sentinel, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    Command_PromptResponse cmd;
    cmd.set_prompt_id(game->getPendingResolve()->promptId);
    cmd.add_option(999u);
    ResponseContainer rc(0);
    GameEventStorage done;
    players[0]->cmdPromptResponse(cmd, rc, done);
    EXPECT_EQ(game->preventShieldOf(0, -1, boltA), 0);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
}

// "A red source of your choice": a red pick gets a shield, a blue pick gets none (judged when it is made).
TEST_F(ChoosesourcePreventionTest, ColourNarrowedSourceShieldsOnlyMatchingPick)
{
    startGame();
    Server_Card *red = put(players[1], "Test Bolt", ZoneNames::STACK);
    Server_Card *blue = put(players[1], "Test Blue Bolt", ZoneNames::STACK);
    Server_Card *sentinel = put(players[0], "Test Red Sentinel", ZoneNames::STACK);
    ASSERT_TRUE(red && blue && sentinel);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], sentinel, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    GameEventStorage done;
    ASSERT_EQ(pick(game, players[0], blue, done), Response::RespOk);
    EXPECT_EQ(game->preventShieldOf(0, -1, blue), 0);
    EXPECT_EQ(game->preventShieldOf(0, -1, red), 0);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
}

TEST_F(ChoosesourcePreventionTest, ColourNarrowedSourceShieldsMatchingPickOnce)
{
    startGame();
    Server_Card *red = put(players[1], "Test Bolt", ZoneNames::STACK);
    Server_Card *sentinel = put(players[0], "Test Red Sentinel", ZoneNames::STACK);
    ASSERT_TRUE(red && sentinel);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], sentinel, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    GameEventStorage done;
    ASSERT_EQ(pick(game, players[0], red, done), Response::RespOk);
    EXPECT_GT(game->preventShieldOf(0, -1, red), 0);
    ASSERT_EQ(arrow(red, players[0]), Response::RespOk);
    GameEventStorage g2;
    ASSERT_EQ(resolve(players[1], red, g2), Response::RespOk);
    EXPECT_EQ(life(players[0]), 40);
    EXPECT_EQ(game->preventShieldOf(0, -1, red), 0);
}

// Prevent$ True without the exile body is not once only: the shield stays after it has stopped damage.
TEST_F(ChoosesourcePreventionTest, PlainPreventShieldIsNotConsumed)
{
    startGame();
    Server_Card *bolt = put(players[1], "Test Bolt", ZoneNames::STACK);
    Server_Card *sentinel = put(players[0], "Test Plain Sentinel", ZoneNames::STACK);
    ASSERT_TRUE(bolt && sentinel);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], sentinel, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    GameEventStorage done;
    ASSERT_EQ(pick(game, players[0], bolt, done), Response::RespOk);
    EXPECT_GT(game->preventShieldOf(0, -1, bolt), 0);
    ASSERT_EQ(arrow(bolt, players[0]), Response::RespOk);
    GameEventStorage g2;
    ASSERT_EQ(resolve(players[1], bolt, g2), Response::RespOk);
    EXPECT_EQ(life(players[0]), 40);
    // The bolt left the stack (a new object), but the shield itself is still there, not consumed.
    ASSERT_EQ(game->getEotBuffs().size(), 1);
    EXPECT_GT(game->getEotBuffs().first().preventAmount, 0);
    EXPECT_FALSE(game->getEotBuffs().first().preventOnce);
}

TEST_F(ChoosesourcePreventionTest, AutomationOffMakesNoShield)
{
    startGame(false, false);
    Server_Card *boltA = put(players[1], "Test Bolt", ZoneNames::STACK);
    Server_Card *sentinel = put(players[0], "Test Sentinel", ZoneNames::STACK);
    ASSERT_TRUE(boltA && sentinel);
    GameEventStorage ges;
    resolve(players[0], sentinel, ges);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
}

} // namespace
