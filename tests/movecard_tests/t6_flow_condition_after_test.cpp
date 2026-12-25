/** @file t6_flow_condition_after_test.cpp
 *  @brief T6: a link condition behind an earlier board change is re-read when its step runs. A guard is allowed
 *         when the earlier link cannot change what the condition reads, or when it reads only what survives the
 *         change; the later step is then measured against the live board. Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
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
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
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

// Shapes copied from Forge cards that were still blocked by condition:after-<api>, with made-up names.
const char *kScripts[][2] = {
    // A move of the target, then a gate on a property the move cannot change (the card's mana value).
    {"mover", "Name:Test Mover\nManaCost:4 B G\nTypes:Creature Troll\nPT:4/4\n"
              "A:SP$ ChangeZone | ValidTgts$ Creature.YouOwn | Origin$ Graveyard | Destination$ Battlefield | "
              "ConditionDefined$ Targeted | ConditionPresent$ Card.cmcLEX | SubAbility$ DBMove2\n"
              "SVar:DBMove2:DB$ ChangeZone | Defined$ Targeted | Origin$ Graveyard | Destination$ Hand | "
              "ConditionDefined$ Targeted | ConditionPresent$ Card.cmcGTX\n"
              "SVar:X:Count$Domain\n"},
    // Damage, then a gate on the marked damage: only the guard's fresh read sees it.
    {"sniper", "Name:Test Sniper\nManaCost:1 R\nTypes:Instant\n"
               "A:SP$ DealDamage | ValidTgts$ Creature | NumDmg$ 1 | SubAbility$ DBDraw\n"
               "SVar:DBDraw:DB$ Draw | NumCards$ 1 | ConditionDefined$ Targeted | "
               "ConditionPresent$ Creature.isDamaged\n"},
    // A move that remembers, then a gate on the remembered card whose SubAbility text also says Remembered.
    {"trapper", "Name:Test Trapper\nManaCost:1 B\nTypes:Sorcery\n"
                "A:SP$ ChangeZone | ValidTgts$ Opponent | Origin$ Hand | Destination$ Exile | "
                "DefinedPlayer$ Targeted | Chooser$ You | ChangeType$ Card.nonLand | ChangeNum$ 1 | "
                "Mandatory$ True | RememberChanged$ True | SubAbility$ TheyLose\n"
                "SVar:TheyLose:DB$ LoseLife | Defined$ Targeted | LifeAmount$ 1 | "
                "ConditionDefined$ Remembered | ConditionPresent$ Instant,Card.withFlash | SubAbility$ YouLose\n"
                "SVar:YouLose:DB$ LoseLife | LifeAmount$ 1 | ConditionDefined$ Remembered | "
                "ConditionPresent$ Instant,Card.withFlash | ConditionCompare$ EQ0\n"},
    // A destroy, then a gate on the destroyed card's damage history: the move loses it, so it stays manual.
    {"breaker", "Name:Test Breaker\nManaCost:2 B\nTypes:Sorcery\n"
                "A:SP$ Destroy | ValidTgts$ Creature | SubAbility$ DBDraw\n"
                "SVar:DBDraw:DB$ Draw | NumCards$ 2 | Defined$ TargetedController | "
                "ConditionDefined$ Targeted | ConditionPresent$ Card.!wasDealtDamageThisTurn\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Mover", "Test Sniper", "Test Trapper", "Test Breaker"}) {
        for (int i = 0; i < 4; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 40; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class FlowConditionAfterTest : public ::testing::Test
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

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, const Server_Card *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(target->getZone()->getName().toStdString());
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    /// Casts @p spell at @p target: puts it on the stack with an arrow and resolves it.
    Response::ResponseCode castAt(Server_Player *caster, const QString &spell, Server_Card *target)
    {
        Server_Card *onStack = put(caster, spell, ZoneNames::STACK);
        (void)arrow(caster, onStack, target);
        return resolve(caster, onStack);
    }

    static int handSize(Server_Player *player)
    {
        return int(player->getZones().value(ZoneNames::HAND)->getCards().size());
    }

    /// The support reasons of the face named @p name.
    QStringList reasonsOf(const QString &name)
    {
        const auto found = server.library.find(name);
        QStringList reasons;
        if (!found.script) {
            ADD_FAILURE() << name.toStdString();
            return reasons;
        }
        for (const rules::CardFace &face : found.script->faces) {
            for (const auto &ability : rules::checkSupport(face).abilities) {
                reasons += ability.reasons;
            }
        }
        reasons.removeDuplicates();
        return reasons;
    }
};

TEST_F(FlowConditionAfterTest, ATargetGateReadsWhatSurvivesTheMove)
{
    // The later move reads its target's mana value. A card keeps it in every zone, so the guard may re-read it.
    EXPECT_TRUE(reasonsOf("Test Mover").isEmpty()) << reasonsOf("Test Mover").join(' ').toStdString();
}

TEST_F(FlowConditionAfterTest, DamageDoesNotCountAsAMove)
{
    // Marked damage stays on the permanent: the guard reads it after the earlier damage applied.
    EXPECT_TRUE(reasonsOf("Test Sniper").isEmpty()) << reasonsOf("Test Sniper").join(' ').toStdString();
}

TEST_F(FlowConditionAfterTest, ASubAbilityTextIsNotAnAmount)
{
    // YouLose is the next link, checked on its own; the Remembered in its text must not make TheyLose unguardable.
    EXPECT_TRUE(reasonsOf("Test Trapper").isEmpty()) << reasonsOf("Test Trapper").join(' ').toStdString();
}

TEST_F(FlowConditionAfterTest, AGateOnWhatADestroyLosesReadsTheTargetAsItWas)
{
    // T8-643: "was dealt damage this turn" is gone once the card leaves, so the gate is measured at plan time, before
    // the Destroy runs (CR 608.2h), instead of by a guard that would read the graveyard card.
    EXPECT_FALSE(reasonsOf("Test Breaker").contains(QStringLiteral("condition:after-destroy")))
        << reasonsOf("Test Breaker").join(' ').toStdString();
}

TEST_F(FlowConditionAfterTest, DamageThenGateRunsAtApplyTimeAndUndoes)
{
    startGame();
    Server_Card *victim = put(players[1], "Test Bear", ZoneNames::TABLE);
    const int before = handSize(players[0]);
    ASSERT_EQ(castAt(players[0], "Test Sniper", victim), Response::RespOk);
    EXPECT_EQ(victim->getDamage(), 1);
    EXPECT_EQ(handSize(players[0]), before + 1)
        << "the gate sees the marked damage only when its step runs, after the damage";
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(victim->getDamage(), 0);
    EXPECT_EQ(handSize(players[0]), before);
}

TEST_F(FlowConditionAfterTest, DestroyThenGateOnTheTargetReadsItBeforeTheDestroyAndUndoes)
{
    // T8-643: the gate is read before the Destroy runs, so a creature that was damaged draws nothing and an undamaged
    // one draws two, both for its controller.
    startGame();
    Server_Card *clean = put(players[1], "Test Bear", ZoneNames::TABLE);
    const int before = handSize(players[1]);
    ASSERT_EQ(castAt(players[0], "Test Breaker", clean), Response::RespOk);
    EXPECT_EQ(handSize(players[1]), before + 2);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(handSize(players[1]), before);
}

TEST_F(FlowConditionAfterTest, DestroyThenGateOnADamagedTargetDrawsNothing)
{
    startGame();
    const int before = handSize(players[1]);
    Server_Card *hurt = put(players[1], "Test Bear", ZoneNames::TABLE);
    hurt->setDamage(1);
    ASSERT_EQ(castAt(players[0], "Test Breaker", hurt), Response::RespOk);
    EXPECT_EQ(handSize(players[1]), before) << "the target was damaged before it was destroyed";
}

} // namespace
