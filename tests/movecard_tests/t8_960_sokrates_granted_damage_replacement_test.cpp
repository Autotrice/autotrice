/** @file t8_960_sokrates_granted_damage_replacement_test.cpp
 *  @brief An Animate-granted "prevent this creature's combat damage to a player; its controller and that player each
 *         draw half that many cards, rounded down" line (Sokrates, Athenian Teacher), held by the buff until end of
 * turn.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/effect_support.h"
#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_card_effects.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "player_edit_helpers.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <QProcessEnvironment>
#include <algorithm>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deal_combat_damage.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_declare_blocker.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (this test is in grouped-tests.cmake).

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

const char *kScripts[][2] = {
    {"ogre", "Name:Test Ogre\nManaCost:4 R\nTypes:Creature Ogre\nPT:5/5\n"},
    {"dressdown", "Name:Test Dress Down\nManaCost:1 U\nTypes:Enchantment\n"
                  "S:Mode$ Continuous | Affected$ Creature | RemoveAllAbilities$ True\n"},
    {"dialogue", "Name:Test Dialogue\nManaCost:1 W\nTypes:Instant\n"
                 "A:SP$ Animate | ValidTgts$ Creature | Replacements$ RPrevent\n"
                 "SVar:RPrevent:Event$ DamageDone | ValidTarget$ Player | Prevent$ True | IsCombat$ True | "
                 "ValidSource$ Card.Self | "
                 "ReplaceWith$ Draw | Description$ x\n"
                 "SVar:Draw:DB$ Draw | Defined$ CardController & ReplacedTarget | NumCards$ X\n"
                 "SVar:X:ReplaceCount$DamageAmount/HalfDown\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 4; ++i) {
        for (const char *name : {"Test Ogre", "Test Dialogue", "Test Dress Down"}) {
            deck.addCard(name, "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

class SokratesGrantTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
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

    /// Moves the first card called @p name from the library to @p zone.
    static Server_Card *put(Server_Player *player, const QString &name, const char *zone)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *to = player->getZones().value(zone);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, to, 0, 0), Response::RespOk);
                return to->getCards().last();
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    void addShield(int playerId, int cardId, int amount)
    {
        EndOfTurnBuff shield;
        shield.targetPlayerId = playerId;
        shield.targetCardId = cardId;
        shield.preventAmount = amount;
        shield.sourceName = "Test Ward";
        game->addEotBuffs({shield});
    }
    static int countOf(const Server_Card *card, const char *type)
    {
        return card->getCounter(card->counterIdForType(QString::fromLatin1(type)));
    }
    static int life(Server_Player *player)
    {
        return player->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
    }

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, Server_ArrowTarget *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        if (const auto *card = dynamic_cast<Server_Card *>(target)) {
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

    static int count(Server_Player *player, const char *zone, const QString &name)
    {
        int n = 0;
        for (const Server_Card *card : player->getZones().value(zone)->getCards()) {
            n += card->getName() == name ? 1 : 0;
        }
        return n;
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static bool hasNotice(const GameEventStorage &ges, Event_GameLogNotice::NoticeType type)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext) &&
                event.GetExtension(Event_GameLogNotice::ext).notice_type() == type) {
                return true;
            }
        }
        return false;
    }

    static QString refusalOf(const GameEventStorage &ges)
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

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }
    /// Casts the card called @p name from @p caster at @p target and resolves it.
    Response::ResponseCode boltTo(Server_Player *caster, const QString &name, Server_ArrowTarget *target)
    {
        Server_Card *bolt = put(caster, name, ZoneNames::STACK);
        EXPECT_EQ(arrow(caster, bolt, target), Response::RespOk);
        GameEventStorage ges;
        const Response::ResponseCode code = resolve(caster, bolt, ges);
        EXPECT_EQ(code, Response::RespOk) << refusalOf(ges).toStdString();
        return code;
    }

    /// @p attacker (player 0's) attacks player @p defender; nobody blocks; combat damage is dealt.
    void combatHit(Server_Card *attacker, int defender)
    {
        game->setActivePhase(5);
        Command_DeclareAttacker attack;
        attack.set_card_id(attacker->getId());
        attack.set_defender_player_id(defender);
        attack.set_defender_card_id(-1);
        {
            ResponseContainer rc(0);
            GameEventStorage ges;
            ASSERT_EQ(players[0]->cmdDeclareAttacker(attack, rc, ges), Response::RespOk);
            Command_ConfirmCombat confirm;
            confirm.set_step(Command_ConfirmCombat::ATTACKERS);
            ASSERT_EQ(players[0]->cmdConfirmCombat(confirm, rc, ges), Response::RespOk);
        }
        game->setActivePhase(6);
        {
            ResponseContainer rc(0);
            GameEventStorage ges;
            Command_ConfirmCombat confirm;
            confirm.set_step(Command_ConfirmCombat::BLOCKERS);
            ASSERT_EQ(players[defender]->cmdConfirmCombat(confirm, rc, ges), Response::RespOk);
        }
        ResponseContainer rc(0);
        GameEventStorage dealt;
        Command_DealCombatDamage deal;
        ASSERT_EQ(players[0]->cmdDealCombatDamage(deal, rc, dealt), Response::RespOk);
    }
};

} // namespace

static int handSize(Server_Player *player)
{
    return int(player->getZones().value(ZoneNames::HAND)->getCards().size());
}

TEST_F(SokratesGrantTest, GrantedLinePreventsCombatDamageAndBothPlayersDrawHalf)
{
    startGame();
    Server_Card *ogre = put(players[0], "Test Ogre", ZoneNames::TABLE);
    ASSERT_NE(ogre, nullptr);
    ASSERT_EQ(boltTo(players[0], "Test Dialogue", ogre), Response::RespOk);
    const int mine = handSize(players[0]);
    const int theirs = handSize(players[1]);
    combatHit(ogre, 1);
    EXPECT_EQ(life(players[1]), 40);           // all 5 prevented
    EXPECT_EQ(handSize(players[0]), mine + 2); // 5 / 2 rounded down
    EXPECT_EQ(handSize(players[1]), theirs + 2);
}

TEST_F(SokratesGrantTest, TheGrantEndsWithTheTurn)
{
    startGame();
    Server_Card *ogre = put(players[0], "Test Ogre", ZoneNames::TABLE);
    ASSERT_EQ(boltTo(players[0], "Test Dialogue", ogre), Response::RespOk);
    const QList<EndOfTurnBuff> held = game->getEotBuffs();
    game->removeEotBuffs(held);
    const int theirs = handSize(players[1]);
    combatHit(ogre, 1);
    EXPECT_EQ(life(players[1]), 35);
    EXPECT_EQ(handSize(players[1]), theirs);
}

TEST_F(SokratesGrantTest, ADressDownAfterTheGrantEndsItsPrevention)
{
    startGame();
    Server_Card *ogre = put(players[0], "Test Ogre", ZoneNames::TABLE);
    ASSERT_NE(ogre, nullptr);
    ASSERT_EQ(boltTo(players[0], "Test Dialogue", ogre), Response::RespOk);
    // Dress Down enters after the grant: the creature loses all abilities, including the granted prevention line.
    ASSERT_NE(put(players[1], "Test Dress Down", ZoneNames::TABLE), nullptr);
    const int mine = handSize(players[0]);
    const int theirs = handSize(players[1]);
    combatHit(ogre, 1);
    EXPECT_EQ(life(players[1]), 35); // 5 damage dealt, no prevention
    EXPECT_EQ(handSize(players[0]), mine);
    EXPECT_EQ(handSize(players[1]), theirs);
}
