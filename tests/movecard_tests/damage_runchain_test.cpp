/** @file damage_runchain_test.cpp
 *  @brief C3b: combat damage replaced by a `ReplaceWith$ Mill/GainLife` body that reads the damage amount.
 *         Uses made-up scripts only.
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
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_deal_combat_damage.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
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
    {"mind", "Name:Test Mind\nManaCost:1\nTypes:Creature Bear\nPT:1/1\n"
             "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidSource$ Card.YouCtrl | ValidTarget$ Opponent | "
             "ReplaceWith$ Hit | AlwaysReplace$ True | PreventionEffect$ True | ExecuteMode$ PerSource\n"
             "SVar:Hit:DB$ Mill | Defined$ Opponent | NumCards$ X\nSVar:X:ReplaceCount$DamageAmount\n"},
    {"soother", "Name:Test Soother\nManaCost:1\nTypes:Creature Bear\nPT:1/1\n"
                "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ You | ReplaceWith$ Hit | "
                "PreventionEffect$ True\n"
                "SVar:Hit:DB$ GainLife | Defined$ ReplacedTarget | LifeAmount$ X\nSVar:X:ReplaceCount$DamageAmount\n"},
    {"bubble", "Name:Test Bubble\nManaCost:1\nTypes:Enchantment\n"
               "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ You | ReplaceWith$ Hit\n"
               "SVar:Hit:DB$ PutCounter | Defined$ Self | CounterType$ DEPLETION | CounterNum$ X\n"
               "SVar:X:ReplaceCount$DamageAmount\n"},
    {"lives", "Name:Test Lives\nManaCost:1\nTypes:Enchantment\n"
              "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ You | ReplaceWith$ Hit | "
              "PreventionEffect$ True | AlwaysReplace$ True | ExecuteMode$ PerSource\n"
              "SVar:Hit:DB$ PutCounter | Defined$ Self | CounterType$ INCARNATION | CounterNum$ 1\n"},
    {"chain", "Name:Test Chain\nManaCost:1\nTypes:Creature Bear\nPT:1/1\n"
              "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidSource$ Card.YouCtrl | ValidTarget$ Opponent | "
              "ReplaceWith$ Hit | AlwaysReplace$ True | PreventionEffect$ True\n"
              "SVar:Hit:DB$ Mill | Defined$ Opponent | NumCards$ X | SubAbility$ Next\n"
              "SVar:X:ReplaceCount$DamageAmount\nSVar:Next:DB$ Draw | Defined$ You | NumCards$ 1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Mind", "Test Soother", "Test Chain", "Test Bubble", "Test Lives"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 25; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class DamageRunchainTest : public ::testing::Test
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

    static QString noticeText(const GameEventStorage &ges)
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
};

/// Player 0's @p attackers attack player 1 and deal damage; any refusal is in @p ges.
Response::ResponseCode fight(Server_Game *game,
                             Server_Player *attacker,
                             Server_Player *defender,
                             const QList<Server_Card *> &attackers,
                             GameEventStorage &ges)
{
    ResponseContainer rc(0);
    Command_ConfirmCombat confirm;
    game->setActivePhase(5);
    for (Server_Card *card : attackers) {
        Command_DeclareAttacker attack;
        attack.set_card_id(card->getId());
        attack.set_defender_player_id(defender->getPlayerId());
        attack.set_defender_card_id(-1);
        EXPECT_EQ(attacker->cmdDeclareAttacker(attack, rc, ges), Response::RespOk);
    }
    confirm.set_step(Command_ConfirmCombat::ATTACKERS);
    EXPECT_EQ(attacker->cmdConfirmCombat(confirm, rc, ges), Response::RespOk);
    game->setActivePhase(6);
    confirm.set_step(Command_ConfirmCombat::BLOCKERS);
    EXPECT_EQ(defender->cmdConfirmCombat(confirm, rc, ges), Response::RespOk);
    Command_DealCombatDamage deal;
    return attacker->cmdDealCombatDamage(deal, rc, ges);
}

int size(Server_Player *p, const char *name)
{
    return int(p->getZones().value(name)->getCards().size());
}

TEST_F(DamageRunchainTest, CombatDamageMillsEachOpponentForTheDamageAndUndoes)
{
    startGame();
    put(players[0], "Test Mind");
    Server_Card *bear = put(players[0], "Test Bear");
    bear->setPT("3/3");
    const int deck0 = size(players[0], ZoneNames::DECK);
    const int deck1 = size(players[1], ZoneNames::DECK);
    const int deck2 = size(players[2], ZoneNames::DECK);
    GameEventStorage ges;
    ASSERT_EQ(fight(game, players[0], players[1], {bear}, ges), Response::RespOk);
    ASSERT_EQ(size(players[1], ZoneNames::DECK), deck1 - 3);
    EXPECT_EQ(size(players[2], ZoneNames::DECK), deck2 - 3);
    EXPECT_EQ(size(players[1], ZoneNames::GRAVE), 3);
    EXPECT_EQ(size(players[2], ZoneNames::GRAVE), 3);
    EXPECT_EQ(size(players[0], ZoneNames::DECK), deck0);
    // The damage was replaced, not dealt.
    EXPECT_EQ(players[1]->getZones().value(ZoneNames::TABLE)->getCards().size(), 0);
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(size(players[1], ZoneNames::DECK), deck1);
    EXPECT_EQ(size(players[2], ZoneNames::DECK), deck2);
    EXPECT_EQ(size(players[1], ZoneNames::GRAVE), 0);
    EXPECT_EQ(size(players[2], ZoneNames::GRAVE), 0);
}

TEST_F(DamageRunchainTest, LifeIsNotLostAndTheVictimGainsInstead)
{
    startGame();
    put(players[1], "Test Soother");
    Server_Card *bear = put(players[0], "Test Bear");
    bear->setPT("2/2");
    GameEventStorage ges;
    auto lifeOf = [](Server_Player *p) { return p->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount(); };
    const int before = lifeOf(players[1]);
    ASSERT_EQ(fight(game, players[0], players[1], {bear}, ges), Response::RespOk);
    EXPECT_EQ(lifeOf(players[1]), before + 2);
    ASSERT_EQ(undoResolve(players[0], ges), Response::RespOk);
    EXPECT_EQ(lifeOf(players[1]), before);
}

int countersOn(Server_Card *card, const QString &type)
{
    return card->getCounter(card->counterIdForType(type));
}

TEST_F(DamageRunchainTest, DamageToYouPutsThatManyCountersOnTheHolderAndUndoes)
{
    startGame();
    Server_Card *bubble = put(players[1], "Test Bubble");
    Server_Card *bear = put(players[0], "Test Bear");
    bear->setPT("3/3");
    auto lifeOf = [](Server_Player *p) { return p->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount(); };
    const int before = lifeOf(players[1]);
    GameEventStorage ges;
    ASSERT_EQ(fight(game, players[0], players[1], {bear}, ges), Response::RespOk);
    EXPECT_EQ(lifeOf(players[1]), before); // "instead": the damage is not dealt
    EXPECT_EQ(countersOn(bubble, QStringLiteral("depletion")), 3);
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(lifeOf(players[1]), before);
    EXPECT_EQ(countersOn(bubble, QStringLiteral("depletion")), 0);
}

TEST_F(DamageRunchainTest, OneCounterPerSourceNoMatterTheDamage)
{
    startGame();
    Server_Card *lives = put(players[1], "Test Lives");
    Server_Card *bear = put(players[0], "Test Bear");
    bear->setPT("5/5");
    GameEventStorage ges;
    ASSERT_EQ(fight(game, players[0], players[1], {bear}, ges), Response::RespOk);
    EXPECT_EQ(countersOn(lives, QStringLiteral("incarnation")), 1);
    EXPECT_EQ(players[1]->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount(), 40);
}

TEST_F(DamageRunchainTest, BodyWithAFurtherLinkStaysRefused)
{
    startGame();
    put(players[0], "Test Chain");
    Server_Card *bear = put(players[0], "Test Bear");
    bear->setPT("2/2");
    const int deck1 = size(players[1], ZoneNames::DECK);
    GameEventStorage ges;
    fight(game, players[0], players[1], {bear}, ges);
    EXPECT_EQ(size(players[1], ZoneNames::DECK), deck1);
    EXPECT_EQ(players[1]->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount(), 40);
}

TEST_F(DamageRunchainTest, AutomationOffLeavesTheDamageToThePlayers)
{
    startGame(false, false);
    put(players[0], "Test Mind");
    Server_Card *bear = put(players[0], "Test Bear");
    bear->setPT("2/2");
    const int deck1 = size(players[1], ZoneNames::DECK);
    GameEventStorage ges;
    ResponseContainer rc(0);
    Command_DealCombatDamage deal;
    players[0]->cmdDealCombatDamage(deal, rc, ges);
    EXPECT_EQ(size(players[1], ZoneNames::DECK), deck1);
}

} // namespace
