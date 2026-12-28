/** @file condition_remembered_test.cpp
 *  @brief Effect | RememberObjects$ Targeted keeps the parent link's target (F1, was `targets:none`); with
 *         automation off nothing is applied. Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_arrow.h"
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
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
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
    // F1: the Effect link after a targeted Pump keeps the Pump's target and buffs only it.
    {"chain", "Name:Test Chain\nManaCost:1 G\nTypes:Sorcery\n"
              "A:SP$ Pump | ValidTgts$ Creature | NumAtt$ 1 | NumDef$ 1 | SubAbility$ DBFx\n"
              "SVar:DBFx:DB$ Effect | RememberObjects$ Targeted | StaticAbilities$ Big | Duration$ EndOfTurn\n"
              "SVar:Big:Mode$ Continuous | Affected$ Card.IsRemembered | AddPower$ 2 | AddToughness$ 2\n"},
    // DR2g: RememberDamaged$ True fills the chain's Remembered list with the permanents the link damaged.
    {"hit", "Name:Test Hit\nManaCost:R\nTypes:Instant\n"
            "A:SP$ DealDamage | ValidTgts$ Creature | NumDmg$ 1 | RememberDamaged$ True | SubAbility$ DBPump\n"
            "SVar:DBPump:DB$ Pump | Defined$ Remembered | NumAtt$ 3 | NumDef$ 3 | SubAbility$ DBClean\n"
            "SVar:DBClean:DB$ Cleanup | ClearRemembered$ True\n"},
    {"sweep",
     "Name:Test Sweep\nManaCost:R\nTypes:Sorcery\n"
     "A:SP$ DamageAll | ValidCards$ Creature.YouCtrl | NumDmg$ 1 | RememberDamaged$ True | SubAbility$ DBPump\n"
     "SVar:DBPump:DB$ Pump | Defined$ Remembered | NumAtt$ 1 | NumDef$ 1 | SubAbility$ DBClean\n"
     "SVar:DBClean:DB$ Cleanup | ClearRemembered$ True\n"},
    // F3-5: the first ability remembers a card onto the permanent; the second one's gate reads that stored
    // memory in a later resolve, where this resolve's RememberedCards has no producer.
    {"recall", "Name:Test Recall\nManaCost:2\nTypes:Artifact\n"
               "A:AB$ ChangeZone | Cost$ T | Origin$ Graveyard | Destination$ Exile | ChangeType$ Creature | "
               "ChangeNum$ 1 | Mandatory$ True | RememberChanged$ True\n"
               "A:AB$ GainLife | Cost$ 0 | LifeAmount$ 1 | ConditionCheckSVar$ X | ConditionSVarCompare$ GE1\n"
               "SVar:X:Remembered$Amount\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 30; ++i) {
        static const char *const names[] = {"Test Bear", "Test Chain", "Test Hit", "Test Sweep", "Test Recall"};
        deck.addCard(names[i % 5], "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ConditionRememberedTest : public ::testing::Test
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

    static Response::ResponseCode activate(Server_Player *player, Server_Card *card, int index, GameEventStorage &ges)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(card->getId());
        cmd.set_ability_index(index);
        ResponseContainer rc(0);
        return player->cmdActivateAbility(cmd, rc, ges);
    }

    static int life(Server_Player *player)
    {
        const Server_Counter *counter = player->getCounters().value(Server_Player::LIFE_COUNTER_ID, nullptr);
        return counter ? counter->getCount() : 0;
    }

    static Server_Card *stackTop(Server_Player *player)
    {
        const QList<Server_Card *> cards = zone(player, ZoneNames::STACK)->getCards();
        return cards.isEmpty() ? nullptr : cards.last();
    }

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, Server_Card *target)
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

    static QString noticeText(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                return QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
            }
        }
        return {};
    }
};

TEST_F(ConditionRememberedTest, EffectAfterATargetedLinkKeepsThatTarget)
{
    startGame();
    Server_Card *mine = put(players[0], "Test Bear");
    Server_Card *other = put(players[0], "Test Bear");
    Server_Card *spell = put(players[0], "Test Chain", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, mine), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << noticeText(ges).toStdString();
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    GameEventStorage ges2;
    game->recomputeStatics(ges2);
    EXPECT_EQ(mine->getPT(), QString("5/5")); // 2/2 + Pump 1/1 + static 2/2
    EXPECT_EQ(other->getPT(), QString("2/2"));
}

TEST_F(ConditionRememberedTest, UndoResolveTakesTheKeptTargetEffectBack)
{
    startGame();
    Server_Card *mine = put(players[0], "Test Bear");
    Server_Card *spell = put(players[0], "Test Chain", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, mine), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    ASSERT_EQ(undoResolve(players[0], ges), Response::RespOk);
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
    GameEventStorage ges2;
    game->recomputeStatics(ges2);
    EXPECT_EQ(mine->getPT(), QString("2/2"));
}

TEST_F(ConditionRememberedTest, DealDamageRemembersOnlyTheCreatureItDamaged)
{
    startGame();
    Server_Card *hurt = put(players[0], "Test Bear");
    Server_Card *other = put(players[0], "Test Bear");
    Server_Card *spell = put(players[0], "Test Hit", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, hurt), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << noticeText(ges).toStdString();
    GameEventStorage ges2;
    game->recomputeStatics(ges2);
    EXPECT_EQ(hurt->getDamage(), 1);
    EXPECT_EQ(hurt->getPT(), QString("5/5")); // the Pump after the damage read the Remembered list
    EXPECT_EQ(other->getPT(), QString("2/2"));
    EXPECT_EQ(other->getDamage(), 0);
    // Undo takes the damage and the Pump back as one unit.
    ASSERT_EQ(undoResolve(players[0], ges), Response::RespOk);
    GameEventStorage ges3;
    game->recomputeStatics(ges3);
    EXPECT_EQ(hurt->getDamage(), 0);
    EXPECT_EQ(hurt->getPT(), QString("2/2"));
}

TEST_F(ConditionRememberedTest, DamageAllRemembersEveryCreatureItDamaged)
{
    startGame();
    Server_Card *mine = put(players[0], "Test Bear");
    Server_Card *theirs = put(players[1], "Test Bear");
    Server_Card *spell = put(players[0], "Test Sweep", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << noticeText(ges).toStdString();
    GameEventStorage ges2;
    game->recomputeStatics(ges2);
    EXPECT_EQ(mine->getDamage(), 1);
    EXPECT_EQ(mine->getPT(), QString("3/3"));
    EXPECT_EQ(theirs->getDamage(), 0); // YouCtrl: not damaged, not remembered
    EXPECT_EQ(theirs->getPT(), QString("2/2"));
    ASSERT_EQ(undoResolve(players[0], ges), Response::RespOk);
    GameEventStorage ges3;
    game->recomputeStatics(ges3);
    EXPECT_EQ(mine->getDamage(), 0);
    EXPECT_EQ(mine->getPT(), QString("2/2"));
}

TEST_F(ConditionRememberedTest, StoredMemoryCountsForALaterActivatedAbility)
{
    startGame();
    Server_Card *artifact = put(players[0], "Test Recall");
    ASSERT_NE(artifact, nullptr);
    ASSERT_NE(put(players[0], "Test Bear", ZoneNames::GRAVE), nullptr);
    const int lifeBefore = life(players[0]);
    // The first ability exiles the graveyard creature and remembers it on the artifact.
    GameEventStorage ges;
    ASSERT_EQ(activate(players[0], artifact, 0, ges), Response::RespOk);
    Server_Card *first = stackTop(players[0]);
    ASSERT_NE(first, nullptr);
    GameEventStorage ges2;
    ASSERT_EQ(resolve(players[0], first, ges2), Response::RespOk) << noticeText(ges2).toStdString();
    // The second ability's gate reads Remembered$Amount in a later resolve: the stored card is the only producer.
    GameEventStorage ges3;
    ASSERT_EQ(activate(players[0], artifact, 1, ges3), Response::RespOk);
    Server_Card *second = stackTop(players[0]);
    ASSERT_NE(second, nullptr);
    GameEventStorage ges4;
    ASSERT_EQ(resolve(players[0], second, ges4), Response::RespOk) << noticeText(ges4).toStdString();
    EXPECT_EQ(life(players[0]), lifeBefore + 1);
}

TEST_F(ConditionRememberedTest, AutomationOffAppliesNothing)
{
    startGame(false, false);
    Server_Card *mine = put(players[0], "Test Bear");
    Server_Card *spell = put(players[0], "Test Chain", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, mine), Response::RespOk);
    GameEventStorage ges;
    const QString before = mine->getPT();
    // With automation off the server refuses the resolve outright, so neither the Pump nor the static is applied.
    EXPECT_EQ(resolve(players[0], spell, ges), Response::RespFunctionNotAllowed);
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
    GameEventStorage ges2;
    game->recomputeStatics(ges2);
    EXPECT_EQ(mine->getPT(), before);
    EXPECT_NE(mine->getPT(), QString("5/5"));
    EXPECT_EQ(spell->getZone()->getName(), QString(ZoneNames::STACK));
}

} // namespace
