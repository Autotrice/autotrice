/** @file t5_repl_dmg_body_a_test.cpp
 *  @brief t5b-repl-dmg-body-a: a DamageDone run chain binds `ReplaceCount$DamageAmount` as X, names
 *         `ReplacedTarget` / `ReplacedSourceController` and runs PutCounter/GainLife/Draw/Token/Dig/Mill bodies.
 *         Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "player_edit_helpers.h"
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
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_draw.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/replacement_spec.h>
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
    // Damage to you runs a chain: you gain that much life.
    {"gainer", "Name:Test Gainer\nManaCost:1 W\nTypes:Enchantment\n"
               "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ You | ReplaceWith$ Gain | "
               "PreventionEffect$ True\n"
               "SVar:Gain:DB$ GainLife | Defined$ You | LifeAmount$ X\nSVar:X:ReplaceCount$DamageAmount\n"},
    // Damage to you is milled by the damaged player instead.
    {"miller", "Name:Test Miller\nManaCost:1 U\nTypes:Enchantment\n"
               "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ You | ReplaceWith$ Hit | "
               "PreventionEffect$ True\n"
               "SVar:Hit:DB$ Mill | Defined$ ReplacedTarget | NumCards$ X\nSVar:X:ReplaceCount$DamageAmount\n"},
    // Damage to you is replaced by a draw for the controller of the damage's source.
    {"drawer", "Name:Test Drawer\nManaCost:1 U\nTypes:Enchantment\n"
               "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ You | ReplaceWith$ Hit | "
               "PreventionEffect$ True\n"
               "SVar:Hit:DB$ Draw | Defined$ ReplacedSourceController | NumCards$ X\n"
               "SVar:X:ReplaceCount$DamageAmount\n"},
    // Laboratory Maniac's shape: a draw from an empty library wins instead.
    {"maniac", "Name:Test Maniac\nManaCost:2 U\nTypes:Creature Human Wizard\nPT:2/2\n"
               "R:Event$ Draw | ActiveZones$ Battlefield | ValidPlayer$ You | IsPresent$ Card.YouOwn | "
               "PresentZone$ Library | PresentCompare$ EQ0 | ReplaceWith$ Win\n"
               "SVar:Win:DB$ WinsGame | Defined$ You\n"},
    // Damage to you puts that many counters on the holder instead.
    {"bubble", "Name:Test Bubble\nManaCost:1 G\nTypes:Enchantment\n"
               "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ You | ReplaceWith$ Hit | "
               "PreventionEffect$ True\n"
               "SVar:Hit:DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ X\n"
               "SVar:X:ReplaceCount$DamageAmount\n"},
    // Two links: that many counters on the holder, then that player mills that many (Szadek's shape).
    {"szadek", "Name:Test Szadek\nManaCost:2 U B\nTypes:Creature Vampire\nPT:2/2\n"
               "R:Event$ DamageDone | ActiveZones$ Battlefield | IsCombat$ True | ValidSource$ Card.Self | "
               "ValidTarget$ Player | ReplaceWith$ CountersAndMill | ExecuteMode$ PerTarget\n"
               "SVar:X:ReplaceCount$DamageAmount\n"
               "SVar:CountersAndMill:DB$ PutCounter | Defined$ Self | CounterNum$ X | CounterType$ P1P1 | "
               "SubAbility$ Mill\n"
               "SVar:Mill:DB$ Mill | Defined$ ReplacedTarget | NumCards$ X\n"},
    // A spell you control damages an opponent: that many tokens instead (Hostility's shape).
    {"hostility", "Name:Test Hostility\nManaCost:3 R\nTypes:Enchantment\n"
                  "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidSource$ Spell.YouCtrl | "
                  "ValidTarget$ Opponent | PreventionEffect$ True | ReplaceWith$ Tokens\n"
                  "SVar:Tokens:DB$ Token | TokenAmount$ X | TokenScript$ t_1_1_mite | TokenOwner$ You\n"
                  "SVar:X:ReplaceCount$DamageAmount\n"},
    // Damage to you digs that many cards.
    {"digger", "Name:Test Digger\nManaCost:1 U\nTypes:Enchantment\n"
               "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ You | ReplaceWith$ Hit | "
               "PreventionEffect$ True\n"
               "SVar:Hit:DB$ Dig | Defined$ You | DigNum$ X | ChangeNum$ All | ChangeValid$ Creature | "
               "DestinationZone2$ Graveyard\n"
               "SVar:X:ReplaceCount$DamageAmount\n"},
    // Mill each opponent, then draw (the old "further link" boundary now runs).
    {"chain", "Name:Test Chain\nManaCost:1\nTypes:Creature Bear\nPT:1/1\n"
              "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidSource$ Card.YouCtrl | "
              "ValidTarget$ Opponent | ReplaceWith$ Hit | AlwaysReplace$ True | PreventionEffect$ True\n"
              "SVar:Hit:DB$ Mill | Defined$ Opponent | NumCards$ X | SubAbility$ Next\n"
              "SVar:X:ReplaceCount$DamageAmount\nSVar:Next:DB$ Draw | Defined$ You | NumCards$ 1\n"},
    {"bolt", "Name:Test Bolt\nManaCost:R\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Any | NumDmg$ 3\n"},
    // A card that would go to a graveyard is exiled instead (Rest in Peace's shape).
    {"voidstone",
     "Name:Test Voidstone\nManaCost:2\nTypes:Enchantment\n"
     "R:Event$ Moved | ActiveZones$ Battlefield | ValidCard$ Card | Destination$ Graveyard | ReplaceWith$ Exiled\n"
     "SVar:Exiled:DB$ ChangeZone | Origin$ All | Destination$ Exile | Defined$ ReplacedCard\n"},
    // A card that would go to a graveyard goes to the bottom of its owner's library instead.
    {"sunstone",
     "Name:Test Sunstone\nManaCost:2\nTypes:Enchantment\n"
     "R:Event$ Moved | ActiveZones$ Battlefield | ValidCard$ Card | Destination$ Graveyard | ReplaceWith$ Moved\n"
     "SVar:Moved:DB$ ChangeZone | Origin$ All | Destination$ Library | LibraryPosition$ -1 | Defined$ ReplacedCard\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Gainer", "Test Miller", "Test Drawer", "Test Bubble", "Test Szadek", "Test Hostility", "Test Digger",
          "Test Chain", "Test Voidstone", "Test Sunstone", "Test Bolt", "Test Bolt"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    deck.addCard("Test Maniac", "main");
    return deck.writeToString_Native().toStdString();
}

class DamageRunChainTest : public ::testing::Test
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
        server.library.addTokenScript("t_1_1_mite", "Name:Test Mite Token\nTypes:Artifact Creature Mite\nPT:1/1\n");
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

    void startGame()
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
                          .automateCardEffects = true};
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

    static int lifeOf(Server_Player *player)
    {
        return player->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
    }

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, Server_ArrowTarget *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        if (auto *card = dynamic_cast<Server_Card *>(target)) {
            cmd.set_target_player_id(card->getZone()->getPlayer()->getPlayerId());
            cmd.set_target_zone(card->getZone()->getName().toStdString());
            cmd.set_target_card_id(card->getId());
        } else {
            cmd.set_target_player_id(dynamic_cast<Server_Player *>(target)->getPlayerId());
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    /// Casts a Test Bolt from @p caster at @p target and resolves it.
    Response::ResponseCode bolt(Server_Player *caster, Server_ArrowTarget *target, GameEventStorage &ges)
    {
        Server_Card *spell = put(caster, "Test Bolt", ZoneNames::STACK);
        EXPECT_EQ(arrow(caster, spell, target), Response::RespOk);
        return resolve(caster, spell, ges);
    }

    static QString noticeText(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext) &&
                (event.GetExtension(Event_GameLogNotice::ext).notice_type() == Event_GameLogNotice::RESOLVE_REFUSED ||
                 event.GetExtension(Event_GameLogNotice::ext).notice_type() == Event_GameLogNotice::COMBAT_REFUSED)) {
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

QList<int> topOfLibrary(Server_Player *p, int n)
{
    QList<int> ids;
    const Server_CardZone *deck = p->getZones().value(ZoneNames::DECK);
    for (int i = 0; deck && i < qMin(n, int(deck->getCards().size())); ++i) {
        ids.append(deck->getCards().at(i)->getId());
    }
    return ids;
}

int countersOn(Server_Card *card, const QString &type)
{
    return card->getCounter(card->counterIdForType(type));
}

TEST_F(DamageRunChainTest, GainLifeBodyGainsTheDamageAndUndoes)
{
    startGame();
    put(players[1], "Test Gainer");
    Server_Card *bear = put(players[0], "Test Bear");
    bear->setPT("2/2");
    const int before = lifeOf(players[1]);
    GameEventStorage ges;
    ASSERT_EQ(fight(game, players[0], players[1], {bear}, ges), Response::RespOk);
    EXPECT_EQ(lifeOf(players[1]), before + 2);
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(lifeOf(players[1]), before);
}

TEST_F(DamageRunChainTest, MillBodyMillsTheDamagedPlayerAndUndoes)
{
    startGame();
    put(players[1], "Test Miller");
    Server_Card *bear = put(players[0], "Test Bear");
    bear->setPT("2/2");
    const int deck1 = size(players[1], ZoneNames::DECK);
    GameEventStorage ges;
    ASSERT_EQ(fight(game, players[0], players[1], {bear}, ges), Response::RespOk);
    EXPECT_EQ(size(players[1], ZoneNames::DECK), deck1 - 2);
    EXPECT_EQ(size(players[1], ZoneNames::GRAVE), 2);
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(size(players[1], ZoneNames::DECK), deck1);
    EXPECT_EQ(size(players[1], ZoneNames::GRAVE), 0);
}

TEST_F(DamageRunChainTest, MillLinkInAChainFollowsAGraveyardRedirectAndUndoes)
{
    startGame();
    Server_Card *szadek = put(players[0], "Test Szadek"); // counters, then mill the damaged player
    szadek->setPT("2/2");
    put(players[1], "Test Voidstone"); // graveyard moves become exiles
    const int deck1 = size(players[1], ZoneNames::DECK);
    const int grave1 = size(players[1], ZoneNames::GRAVE);
    const int exile1 = size(players[1], ZoneNames::EXILE);
    GameEventStorage ges;
    ASSERT_EQ(fight(game, players[0], players[1], {szadek}, ges), Response::RespOk) << noticeText(ges).toStdString();
    EXPECT_EQ(size(players[1], ZoneNames::DECK), deck1 - 2);
    EXPECT_EQ(size(players[1], ZoneNames::GRAVE), grave1);
    EXPECT_EQ(size(players[1], ZoneNames::EXILE), exile1 + 2);
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(size(players[1], ZoneNames::DECK), deck1);
    EXPECT_EQ(size(players[1], ZoneNames::GRAVE), grave1);
    EXPECT_EQ(size(players[1], ZoneNames::EXILE), exile1);
}

TEST_F(DamageRunChainTest, MillLinkInAChainFollowsALibraryRedirectAndUndoes)
{
    startGame();
    Server_Card *szadek = put(players[0], "Test Szadek");
    szadek->setPT("2/2");
    put(players[1], "Test Sunstone"); // graveyard moves go to the library's bottom
    const int deck1 = size(players[1], ZoneNames::DECK);
    const int grave1 = size(players[1], ZoneNames::GRAVE);
    const QList<int> top = topOfLibrary(players[1], 3);
    GameEventStorage ges;
    ASSERT_EQ(fight(game, players[0], players[1], {szadek}, ges), Response::RespOk) << noticeText(ges).toStdString();
    EXPECT_EQ(size(players[1], ZoneNames::DECK), deck1);
    EXPECT_EQ(size(players[1], ZoneNames::GRAVE), grave1);
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(topOfLibrary(players[1], 3), top);
}

TEST_F(DamageRunChainTest, DrawBodyDrawsForTheSourceControllerAndUndoes)
{
    startGame();
    put(players[1], "Test Drawer");
    Server_Card *bear = put(players[0], "Test Bear");
    bear->setPT("2/2");
    const int hand0 = size(players[0], ZoneNames::HAND);
    const int hand1 = size(players[1], ZoneNames::HAND);
    GameEventStorage ges;
    ASSERT_EQ(fight(game, players[0], players[1], {bear}, ges), Response::RespOk);
    EXPECT_EQ(size(players[0], ZoneNames::HAND), hand0 + 2);
    EXPECT_EQ(size(players[1], ZoneNames::HAND), hand1);
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(size(players[0], ZoneNames::HAND), hand0);
    // The undo forgets the drawn cards: a manual Undo Draw has nothing left to take.
    Command_UndoDraw cmd;
    ResponseContainer rc(0);
    GameEventStorage after;
    EXPECT_EQ(players[0]->cmdUndoDraw(cmd, rc, after), Response::RespContextError);
}

// #4432: the draws of one combat damage step share the library: with two cards both attackers' draws are made, with one
// the second would be from an empty library, which Laboratory Maniac changes, so the damage is left to the players.
TEST_F(DamageRunChainTest, DrawBodiesOfOneCombatStepShareTheLibrary)
{
    for (const int left : {2, 1}) {
        SCOPED_TRACE(left);
        delete game;
        game = nullptr;
        startGame();
        put(players[1], "Test Drawer");
        put(players[0], "Test Maniac");
        Server_Card *first = put(players[0], "Test Bear");
        Server_Card *second = put(players[0], "Test Bear");
        typePt(first, "1/1");
        typePt(second, "1/1");
        GameEventStorage setup;
        ASSERT_EQ(players[0]->drawCards(setup, size(players[0], ZoneNames::DECK) - left), Response::RespOk);
        const int hand = size(players[0], ZoneNames::HAND);
        GameEventStorage ges;
        const Response::ResponseCode code = fight(game, players[0], players[1], {first, second}, ges);
        if (left == 2) {
            EXPECT_EQ(code, Response::RespOk) << noticeText(ges).toStdString();
            EXPECT_EQ(size(players[0], ZoneNames::HAND), hand + 2);
        } else {
            EXPECT_NE(noticeText(ges).indexOf(QLatin1String("Test Maniac")), -1) << noticeText(ges).toStdString();
            EXPECT_EQ(size(players[0], ZoneNames::HAND), hand);
            EXPECT_EQ(size(players[0], ZoneNames::DECK), 1);
        }
    }
}

TEST_F(DamageRunChainTest, PutCounterBodyPutsThatManyOnTheHolderAndUndoes)
{
    startGame();
    Server_Card *bubble = put(players[1], "Test Bubble");
    Server_Card *bear = put(players[0], "Test Bear");
    typePt(bear, "3/3");
    const int before = lifeOf(players[1]);
    GameEventStorage ges;
    ASSERT_EQ(fight(game, players[0], players[1], {bear}, ges), Response::RespOk);
    EXPECT_EQ(lifeOf(players[1]), before); // replaced, not dealt
    EXPECT_EQ(countersOn(bubble, QStringLiteral("+1/+1")), 3);
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(countersOn(bubble, QStringLiteral("+1/+1")), 0);
}

TEST_F(DamageRunChainTest, TwoLinksRunInOrderAndUndo)
{
    startGame();
    Server_Card *szadek = put(players[0], "Test Szadek");
    szadek->setPT("2/2");
    GameEventStorage ges;
    const int deck1 = size(players[1], ZoneNames::DECK);
    const int before1 = lifeOf(players[1]);
    ASSERT_EQ(fight(game, players[0], players[1], {szadek}, ges), Response::RespOk) << noticeText(ges).toStdString();
    EXPECT_EQ(lifeOf(players[1]), before1); // replaced, not dealt
    EXPECT_EQ(countersOn(szadek, QStringLiteral("+1/+1")), 2);
    EXPECT_EQ(size(players[1], ZoneNames::DECK), deck1 - 2);
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(countersOn(szadek, QStringLiteral("+1/+1")), 0);
    EXPECT_EQ(size(players[1], ZoneNames::DECK), deck1);
}

TEST_F(DamageRunChainTest, TokenBodyMakesThatManyTokensAndUndoes)
{
    startGame();
    put(players[0], "Test Hostility");
    const int before = lifeOf(players[1]);
    GameEventStorage ges;
    ASSERT_EQ(bolt(players[0], players[1], ges), Response::RespOk) << noticeText(ges).toStdString();
    EXPECT_EQ(lifeOf(players[1]), before);
    EXPECT_EQ(size(players[0], ZoneNames::TABLE), 4); // Hostility plus three Mites
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(size(players[0], ZoneNames::TABLE), 1);
}

TEST_F(DamageRunChainTest, DigBodyLooksAtThatManyAndUndoes)
{
    startGame();
    put(players[1], "Test Digger");
    Server_Card *bear = put(players[0], "Test Bear");
    bear->setPT("2/2");
    const int deck1 = size(players[1], ZoneNames::DECK);
    const int hand1 = size(players[1], ZoneNames::HAND);
    const int grave1 = size(players[1], ZoneNames::GRAVE);
    GameEventStorage ges;
    ASSERT_EQ(fight(game, players[0], players[1], {bear}, ges), Response::RespOk);
    EXPECT_EQ(size(players[1], ZoneNames::DECK), deck1 - 2);
    EXPECT_EQ(size(players[1], ZoneNames::HAND) + size(players[1], ZoneNames::GRAVE), hand1 + grave1 + 2);
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(size(players[1], ZoneNames::DECK), deck1);
    EXPECT_EQ(size(players[1], ZoneNames::HAND), hand1);
    EXPECT_EQ(size(players[1], ZoneNames::GRAVE), grave1);
}

TEST_F(DamageRunChainTest, MillEachOpponentThenDrawRunsAndUndoes)
{
    startGame();
    put(players[0], "Test Chain");
    Server_Card *bear = put(players[0], "Test Bear");
    bear->setPT("2/2");
    const int deck1 = size(players[1], ZoneNames::DECK);
    const int deck2 = size(players[2], ZoneNames::DECK);
    const int hand0 = size(players[0], ZoneNames::HAND);
    GameEventStorage ges;
    ASSERT_EQ(fight(game, players[0], players[1], {bear}, ges), Response::RespOk) << noticeText(ges).toStdString();
    EXPECT_EQ(size(players[1], ZoneNames::DECK), deck1 - 2);
    EXPECT_EQ(size(players[2], ZoneNames::DECK), deck2 - 2);
    EXPECT_EQ(size(players[0], ZoneNames::HAND), hand0 + 1);
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(size(players[1], ZoneNames::DECK), deck1);
    EXPECT_EQ(size(players[2], ZoneNames::DECK), deck2);
    EXPECT_EQ(size(players[0], ZoneNames::HAND), hand0);
}

// The rules side: a DamageDone line whose body is a run chain is applied and its body is on the allow-list.
namespace
{
rules::ReplacementSpec parseLine(const QString &line, const QString &svars)
{
    const QString text =
        QStringLiteral("Name:Test\nManaCost:1\nTypes:Creature Bear\nPT:1/1\nR:") + line + QLatin1Char('\n') + svars;
    const rules::CardScript script = rules::CardScript::parse(text);
    const rules::CardFace &face = script.faces[0];
    return rules::ReplacementSpec::parse(face, face.replacements.first());
}

bool bodySupported(const QString &line, const QString &svars)
{
    const QString text =
        QStringLiteral("Name:Test\nManaCost:1\nTypes:Creature Bear\nPT:1/1\nR:") + line + QLatin1Char('\n') + svars;
    const rules::CardScript script = rules::CardScript::parse(text);
    const rules::CardFace &face = script.faces[0];
    return rules::ReplacementSpec::parse(face, face.replacements.first()).bodySupported(face);
}
} // namespace

TEST(DamageRunChainSpec, BodiesTheServerRunsAreApplied)
{
    const QString line = QStringLiteral("Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ You | "
                                        "ReplaceWith$ Hit | PreventionEffect$ True");
    for (const QString &body :
         {QStringLiteral("SVar:Hit:DB$ GainLife | Defined$ You | LifeAmount$ X\nSVar:X:ReplaceCount$DamageAmount"),
          QStringLiteral("SVar:Hit:DB$ Mill | Defined$ ReplacedTarget | NumCards$ X\n"
                         "SVar:X:ReplaceCount$DamageAmount"),
          QStringLiteral("SVar:Hit:DB$ Draw | Defined$ ReplacedSourceController | NumCards$ X\n"
                         "SVar:X:ReplaceCount$DamageAmount"),
          QStringLiteral("SVar:Hit:DB$ PutCounter | Defined$ Self | CounterType$ OIL | CounterNum$ X\n"
                         "SVar:X:ReplaceCount$DamageAmount"),
          QStringLiteral("SVar:Hit:DB$ Dig | DigNum$ X | ChangeNum$ All | ChangeValid$ Creature\n"
                         "SVar:X:ReplaceCount$DamageAmount")}) {
        const rules::ReplacementSpec spec = parseLine(line, body);
        EXPECT_EQ(spec.kind, rules::ReplacementSpec::DamageBodyLine) << body.toStdString();
        EXPECT_TRUE(spec.isApplied()) << body.toStdString();
        if (spec.damageBody.api == rules::ReplacementSpec::DamageBody::Chain) {
            EXPECT_TRUE(bodySupported(line, body)) << body.toStdString();
        }
    }
}

TEST(DamageRunChainSpec, MoreLinksAndTokenBodiesAreApplied)
{
    const rules::ReplacementSpec twoLinks = parseLine(
        QStringLiteral("Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ Player | ReplaceWith$ Hit"),
        QStringLiteral("SVar:Hit:DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ X | "
                       "SubAbility$ Mill\nSVar:X:ReplaceCount$DamageAmount\n"
                       "SVar:Mill:DB$ Mill | Defined$ ReplacedTarget | NumCards$ X\n"));
    EXPECT_EQ(twoLinks.kind, rules::ReplacementSpec::DamageBodyLine);
    const rules::ReplacementSpec token = parseLine(
        QStringLiteral("Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ Opponent | ReplaceWith$ Tokens"),
        QStringLiteral("SVar:Tokens:DB$ Token | TokenAmount$ X | TokenScript$ t_1_1_test | TokenOwner$ You\n"
                       "SVar:X:ReplaceCount$DamageAmount\n"));
    EXPECT_EQ(token.kind, rules::ReplacementSpec::DamageBodyLine);
}

TEST(DamageRunChainSpec, LaterSlicesReadTheseShapes)
{
    const QString amount = QStringLiteral("\nSVar:X:ReplaceCount$DamageAmount");
    // A card victim (#2810).
    EXPECT_EQ(parseLine(QStringLiteral("Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ Card.Self | "
                                       "ReplaceWith$ Hit"),
                        QStringLiteral("SVar:Hit:DB$ GainLife | Defined$ You | LifeAmount$ X") + amount)
                  .kind,
              rules::ReplacementSpec::DamageBodyLine);
    // A fixed number.
    EXPECT_EQ(parseLine(QStringLiteral("Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ You | "
                                       "ReplaceWith$ Hit | PreventionEffect$ True"),
                        QStringLiteral("SVar:Hit:DB$ Mill | Defined$ ReplacedTarget | NumCards$ 3"))
                  .kind,
              rules::ReplacementSpec::DamageBodyLine);
}

TEST(DamageRunChainSpec, ShapesTheServerDoesNotRunStayUnsupported)
{
    const QString line = QStringLiteral("Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ You | "
                                        "ReplaceWith$ Hit | PreventionEffect$ True");
    // The body is really there, so each of these is refused for its own shape.
    for (const char *body : {
             "DB$ Sacrifice | Defined$ ReplacedTarget",          // an API the chain doesn't run
             "DB$ Mill | Defined$ Targeted | NumCards$ X",       // a player the body can't name
             "DB$ Mill | Defined$ ReplacedTarget | NumCards$ Y", // an amount that isn't the damage
             "DB$ Draw | ValidTgts$ Player | NumCards$ X",       // a target of its own
             "DB$ Draw | Optional$ True | NumCards$ X",          // an optional link
         }) {
        const QString svars = QStringLiteral("SVar:Hit:") + QLatin1String(body) +
                              QStringLiteral("\nSVar:X:ReplaceCount$DamageAmount\nSVar:Y:Count$CardsInYourHand");
        EXPECT_EQ(parseLine(line, svars).kind, rules::ReplacementSpec::Unsupported) << body;
    }
    // A line naming a remembered card is read only when an Effect holds it (Gatta and Luzzu, #2823), not as the
    // permanent's own.
    EXPECT_EQ(parseLine(QStringLiteral("Event$ DamageDone | ActiveZones$ Command | ValidTarget$ Card.IsRemembered | "
                                       "ReplaceWith$ Hit | PreventionEffect$ True"),
                        QStringLiteral("SVar:Hit:DB$ PutCounter | Defined$ ReplacedTarget | CounterType$ P1P1 | "
                                       "CounterNum$ X\nSVar:X:ReplaceCount$DamageAmount"))
                  .kind,
              rules::ReplacementSpec::Unsupported);
    // The first line with a body the server runs is read.
    EXPECT_EQ(parseLine(line, QStringLiteral("SVar:Hit:DB$ Draw | NumCards$ X\nSVar:X:ReplaceCount$DamageAmount")).kind,
              rules::ReplacementSpec::DamageBodyLine);
}

} // namespace
