/** @file effect_once_prevent_body_test.cpp
 *  @brief RX2: once-only Effect prevention with a body: the prevented damage becomes life for the Effect's controller,
 * then the Effect ends. Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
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
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deal_combat_damage.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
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
    // GainLife body, chosen source: "prevent that damage. You gain life equal to the damage prevented this way."
    {"sentinel", "Name:Test Sentinel\nManaCost:W\nTypes:Instant\n"
                 "A:SP$ ChooseSource | Defined$ You | Choices$ Card,Emblem | SubAbility$ DBShield\n"
                 "SVar:DBShield:DB$ Effect | Name$ Test Sentinel Shield | ReplacementEffects$ RPrevent\n"
                 "SVar:RPrevent:Event$ DamageDone | ValidSource$ Card.ChosenCardStrict,Emblem.ChosenCard | "
                 "ValidTarget$ You | ReplaceWith$ Gain | PreventionEffect$ True | Description$ Prevent it.\n"
                 "SVar:Gain:DB$ GainLife | Defined$ You | LifeAmount$ X | SubAbility$ Exile\n"
                 "SVar:Exile:DB$ ChangeZone | Defined$ Self | Origin$ Command | Destination$ Exile\n"
                 "SVar:X:ReplaceCount$DamageAmount\n"},
    // GainLife body, remembered source.
    {"aegis", "Name:Test Aegis\nManaCost:W\nTypes:Instant\n"
              "A:SP$ Effect | ValidTgts$ Creature | RememberObjects$ Targeted | Name$ Test Aegis Shield | "
              "ReplacementEffects$ RPrevent\n"
              "SVar:RPrevent:Event$ DamageDone | ValidSource$ Card.IsRemembered | "
              "ReplaceWith$ Gain | PreventionEffect$ True | Description$ Prevent it.\n"
              "SVar:Gain:DB$ GainLife | Defined$ You | LifeAmount$ X | SubAbility$ Exile\n"
              "SVar:Exile:DB$ ChangeZone | Defined$ Self | Origin$ Command | Destination$ Exile\n"
              "SVar:X:ReplaceCount$DamageAmount\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 30; ++i) {
        deck.addCard(i % 3 == 0 ? "Test Bear" : i % 3 == 1 ? "Test Bolt" : "Test Aegis", "main");
    }
    deck.addCard("Test Sentinel", "main");
    deck.addCard("Test Warden", "main");
    return deck.writeToString_Native().toStdString();
}

class EffectOncePreventBodyTest : public ::testing::Test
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
        resolveFromUnder(player, cmd.card_id(), ges);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        return player->cmdUndoResolve(cmd, rc, ges);
    }
};

Response::ResponseCode arrowTo(const Server_Card *spell, Server_ArrowTarget *target)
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

// Resolves @p spell for its caster, aimed at @p target when it is not null.
#define RESOLVE_AT(player, spell, target)                                                                              \
    do {                                                                                                               \
        if (target) {                                                                                                  \
            ASSERT_EQ(arrowTo(spell, target), Response::RespOk);                                                       \
        }                                                                                                              \
        GameEventStorage ges_;                                                                                         \
        ASSERT_EQ(resolve(player, spell, ges_), Response::RespOk);                                                     \
    } while (0)

// Attacks @p defender with @p attackers (all unblocked) and deals combat damage; returns the response of the deal.
Response::ResponseCode attackAndDeal(Server_Game *game,
                                     Server_Player *attacker,
                                     const QList<Server_Card *> &attackers,
                                     int defender,
                                     GameEventStorage &dealt)
{
    game->setActivePhase(5);
    ResponseContainer rc(0);
    GameEventStorage ges;
    for (Server_Card *card : attackers) {
        card->setPT("2/2");
        Command_DeclareAttacker attack;
        attack.set_card_id(card->getId());
        attack.set_defender_player_id(defender);
        attack.set_defender_card_id(-1);
        if (attacker->cmdDeclareAttacker(attack, rc, ges) != Response::RespOk) {
            return Response::RespContextError;
        }
    }
    Command_ConfirmCombat confirm;
    confirm.set_step(Command_ConfirmCombat::ATTACKERS);
    attacker->cmdConfirmCombat(confirm, rc, ges);
    game->setActivePhase(6);
    Command_ConfirmCombat blockers;
    blockers.set_step(Command_ConfirmCombat::BLOCKERS);
    for (auto *p : game->getPlayers()) {
        if (p != attacker) {
            qobject_cast<Server_Player *>(p)->cmdConfirmCombat(blockers, rc, ges);
        }
    }
    Command_DealCombatDamage deal;
    return attacker->cmdDealCombatDamage(deal, rc, dealt);
}

// Chosen source: the bolt's 3 damage is prevented and its target gains 3; the shield ends; undo takes both back.
TEST_F(EffectOncePreventBodyTest, ChosenSourceGainsLifeEqualToPreventedDamageAndUndoes)
{
    startGame();
    Server_Card *boltA = put(players[1], "Test Bolt", ZoneNames::STACK);
    Server_Card *boltB = put(players[1], "Test Bolt", ZoneNames::STACK);
    Server_Card *sentinel = put(players[0], "Test Sentinel", ZoneNames::STACK);
    ASSERT_TRUE(boltA && boltB && sentinel);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], sentinel, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    GameEventStorage done;
    ASSERT_EQ(pick(game, players[0], boltA, done), Response::RespOk);
    EXPECT_GT(game->preventShieldOf(0, -1, boltA), 0);

    RESOLVE_AT(players[1], boltA, players[0]);
    EXPECT_EQ(life(players[0]), 43);
    EXPECT_EQ(game->preventShieldOf(0, -1, boltA), 0);

    RESOLVE_AT(players[1], boltB, players[0]);
    EXPECT_EQ(life(players[0]), 40); // boltB was not the chosen source, but the shield is gone: damage goes through

    Command_UndoResolve undo;
    ResponseContainer rc(0);
    GameEventStorage u1, u2;
    ASSERT_EQ(players[1]->cmdUndoResolve(undo, rc, u1), Response::RespOk);
    EXPECT_EQ(life(players[0]), 43);
    ASSERT_EQ(players[1]->cmdUndoResolve(undo, rc, u2), Response::RespOk);
    EXPECT_EQ(life(players[0]), 40);
    EXPECT_GT(game->preventShieldOf(0, -1, boltA), 0);
}

// Remembered source, combat: the creature's damage to its victim is prevented, the Effect's controller gains life.
TEST_F(EffectOncePreventBodyTest, RememberedSourceCombatGainsLifeThenEndsAndUndoRestores)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *aegis = put(players[1], "Test Aegis", ZoneNames::STACK);
    ASSERT_TRUE(bear && aegis);
    ASSERT_EQ(arrowTo(aegis, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[1], aegis, ges), Response::RespOk);
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    const EffectStatic entry = game->getEffectStatics().first();

    GameEventStorage dealt;
    ASSERT_EQ(attackAndDeal(game, players[0], {bear}, 1, dealt), Response::RespOk);
    EXPECT_EQ(life(players[1]), 42); // 2 prevented, 2 gained by the Effect's controller
    EXPECT_EQ(game->getEffectStatics().size(), 0);

    ASSERT_EQ(undoResolve(players[0], dealt), Response::RespOk);
    EXPECT_EQ(life(players[1]), 40);
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    EXPECT_EQ(game->getEffectStatics().first().id, entry.id);
}

// With automation off nothing is made, so nothing gains life or ends.
TEST_F(EffectOncePreventBodyTest, AutomationOffLeavesTheLineAlone)
{
    startGame(false, false);
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *aegis = put(players[1], "Test Aegis", ZoneNames::STACK);
    ASSERT_TRUE(bear && aegis);
    ASSERT_EQ(arrowTo(aegis, bear), Response::RespOk);
    GameEventStorage ges;
    resolve(players[1], aegis, ges);
    EXPECT_EQ(game->getEffectStatics().size(), 0);
    EXPECT_EQ(life(players[1]), 40);
}

} // namespace
