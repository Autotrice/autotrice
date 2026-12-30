/** @file timestamp_test.cpp
 *  @brief F3 PR 4: TIMESTAMPS counter and base P/T timestamp ordering.
 *         Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_effect_statics.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_pt_statics.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QSet>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_flip_card.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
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

// RNG_Abstract *rng is provided by movecard_rng.cpp (this test is in grouped-tests.cmake).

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
    {"sliver", "Name:Test Sliver\nManaCost:1 G\nTypes:Creature Sliver\nPT:2/2\n"},
    {"set_one", "Name:Test Set One\nManaCost:1 U\nTypes:Enchantment\n"
                "S:Mode$ Continuous | Affected$ Creature | SetPower$ 1 | SetToughness$ 1\n"},
    {"set_four", "Name:Test Set Four\nManaCost:2 U\nTypes:Enchantment\n"
                 "S:Mode$ Continuous | Affected$ Creature | SetPower$ 4 | SetToughness$ 4\n"},
    {"set_four_b", "Name:Test Set Four B\nManaCost:2 W\nTypes:Enchantment\n"
                   "S:Mode$ Continuous | Affected$ Creature | SetPower$ 4 | SetToughness$ 4\n"},
    {"set_five_equip", "Name:Test Set Five Equip\nManaCost:2\nTypes:Artifact Equipment\n"
                       "A:AB$ Attach | Cost$ 0 | ValidTgts$ Creature\n"
                       "S:Mode$ Continuous | Affected$ Creature.EquippedBy | SetPower$ 5 | SetToughness$ 5\n"},
    {"set_six_equip", "Name:Test Set Six Equip\nManaCost:2\nTypes:Artifact Equipment\n"
                      "A:AB$ Attach | Cost$ 0 | ValidTgts$ Creature\n"
                      "S:Mode$ Continuous | Affected$ Creature.EquippedBy | SetPower$ 6 | SetToughness$ 6\n"},
    {"set_seven_aura", "Name:Test Set Seven Aura\nManaCost:1 U\nTypes:Enchantment Aura\n"
                       "K:Enchant:Creature\n"
                       "S:Mode$ Continuous | Affected$ Creature.EnchantedBy | SetPower$ 7 | SetToughness$ 7\n"},
    {"animate", "Name:Test Animate\nManaCost:1 U\nTypes:Instant\n"
                "A:SP$ Animate | ValidTgts$ Creature | Power$ 3 | Toughness$ 3\n"},
    {"shatter", "Name:Test Shatter\nManaCost:1 R\nTypes:Instant\n"
                "A:SP$ Destroy | ValidTgts$ Permanent\n"},
    {"morph_setter", "Name:Test Morph Setter\nManaCost:2 U\nTypes:Enchantment\n"
                     "S:Mode$ Continuous | Affected$ Creature | SetPower$ 8 | SetToughness$ 8\n"},
    {"dfc_setter", "Name:Test DFC Setter\nManaCost:2 U\nTypes:Enchantment\n"
                   "S:Mode$ Continuous | Affected$ Creature | SetPower$ 1 | SetToughness$ 1\n"
                   "AlternateMode:DoubleFaced\n\nALTERNATE\n\n"
                   "Name:Test DFC Back\nTypes:Enchantment\n"
                   "S:Mode$ Continuous | Affected$ Creature | SetPower$ 9 | SetToughness$ 9\n"},
    {"effect_setter", "Name:Test Effect Setter\nManaCost:1 U\nTypes:Instant\n"
                      "A:SP$ Effect | StaticAbilities$ EffPumpST\n"
                      "SVar:EffPumpST:Mode$ Continuous | Affected$ Creature | AddPower$ 1 | AddToughness$ 1\n"},
    {"effect_set_pt_source", "Name:Test Effect Set Pt Source\nManaCost:1 U\nTypes:Instant\n"
                             "SVar:EffSetST:Mode$ Continuous | Affected$ Creature | SetPower$ 5 | SetToughness$ 5\n"},
    {"station_setter", "Name:Test Station Setter\nManaCost:3\nTypes:Artifact Spacecraft\n"
                       "S:Mode$ Continuous | Station$ 2 | AddStaticAbility$ StPt\n"
                       "SVar:StPt:Mode$ Continuous | Affected$ Creature | SetPower$ 6 | SetToughness$ 6\n"},
    {"grant_six", "Name:Test Grant Six\nManaCost:2 G\nTypes:Enchantment\n"
                  "S:Mode$ Continuous | Affected$ Creature.Sliver | AddStaticAbility$ GrantSixST\n"
                  "SVar:GrantSixST:Mode$ Continuous | Affected$ Creature.Bear | SetPower$ 6 | SetToughness$ 6\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Bear", "Test Bear", "Test Sliver", "Test Set One", "Test Set Four", "Test Set Four B",
          "Test Set Five Equip", "Test Set Six Equip", "Test Set Seven Aura", "Test Animate", "Test Animate",
          "Test Shatter", "Test Shatter", "Test Morph Setter", "Test DFC Setter", "Test Station Setter",
          "Test Grant Six", "Test Effect Setter", "Test Effect Set Pt Source"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 13; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class TimestampTest : public ::testing::Test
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
        game->setActivePhase(3);
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    static Server_Card *findCard(Server_Player *player, const QString &name, const char *from = ZoneNames::DECK)
    {
        for (Server_Card *card : zone(player, from)->getCards()) {
            if (card->getName() == name) {
                return card;
            }
        }
        return nullptr;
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

    static void moveCard(Server_Player *fromPlayer,
                         Server_Card *card,
                         const char *fromZone,
                         Server_Player *toPlayer,
                         const char *toZone,
                         int x = 0,
                         int y = 0)
    {
        Server_CardZone *src = zone(fromPlayer, fromZone);
        Server_CardZone *dst = zone(toPlayer, toZone);
        const int idx = src->getCards().indexOf(card);
        ASSERT_GE(idx, 0);
        CardToMove move;
        move.set_card_id(qstrcmp(fromZone, ZoneNames::DECK) == 0 ? idx : card->getId());
        GameEventStorage ges;
        ASSERT_EQ(fromPlayer->moveCard(ges, src, {&move}, dst, x, y), Response::RespOk);
    }

    static void attachCard(Server_Player *owner, Server_Card *attacher, Server_Player *hostPlayer, Server_Card *host)
    {
        Command_AttachCard cmd;
        cmd.set_start_zone(ZoneNames::TABLE);
        cmd.set_card_id(attacher->getId());
        if (host) {
            cmd.set_target_player_id(hostPlayer->getPlayerId());
            cmd.set_target_zone(ZoneNames::TABLE);
            cmd.set_target_card_id(host->getId());
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(owner->cmdAttachCard(cmd, rc, ges), Response::RespOk);
    }

    static void
    drawTargetArrow(Server_Player *caster, Server_Card *spell, Server_Player *targetPlayer, Server_Card *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(caster->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(targetPlayer->getPlayerId());
        cmd.set_target_zone(ZoneNames::TABLE);
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(caster->cmdCreateArrow(cmd, rc, ges), Response::RespOk);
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

    static Response::ResponseCode
    activateAndResolve(Server_Player *player, Server_Card *source, Server_Player *targetPlayer, Server_Card *target)
    {
        Command_ActivateAbility cmd;
        cmd.set_zone(ZoneNames::TABLE);
        cmd.set_card_id(source->getId());
        cmd.set_ability_index(0);
        ResponseContainer rc(0);
        GameEventStorage ges;
        const Response::ResponseCode actCode = player->cmdActivateAbility(cmd, rc, ges);
        if (actCode != Response::RespOk) {
            return actCode;
        }
        Server_Card *token = zone(player, ZoneNames::STACK)->getCards().last();
        drawTargetArrow(player, token, targetPlayer, target);
        return resolve(player, token, ges);
    }

    QSet<const Server_Card *> recompute()
    {
        QSet<const Server_Card *> uncertain;
        GameEventStorage ges;
        recomputePtStatics(game, server.library, ges, &uncertain);
        return uncertain;
    }
};

TEST_F(TimestampTest, LaterSetterWins)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *setOne = put(players[0], "Test Set One");
    Server_Card *setFour = put(players[0], "Test Set Four");
    ASSERT_TRUE(bear && setOne && setFour);

    // Test Set Four entered after Test Set One, so 4/4 wins.
    EXPECT_FALSE(recompute().contains(bear));
    EXPECT_EQ(bear->getPT(), "4/4");

    // Moving Test Set One off the battlefield and back gives it a newer timestamp, so 1/1 now wins.
    moveCard(players[0], setOne, ZoneNames::TABLE, players[0], ZoneNames::GRAVE);
    moveCard(players[0], setOne, ZoneNames::GRAVE, players[0], ZoneNames::TABLE);
    EXPECT_FALSE(recompute().contains(bear));
    EXPECT_EQ(bear->getPT(), "1/1");
}

TEST_F(TimestampTest, DraggingDoesNotRestamp)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *setOne = put(players[0], "Test Set One");
    Server_Card *setFour = put(players[0], "Test Set Four");
    ASSERT_TRUE(bear && setOne && setFour);

    EXPECT_FALSE(recompute().contains(bear));
    EXPECT_EQ(bear->getPT(), "4/4");

    // Dragging Test Set One on the same table must not give it a newer timestamp.
    moveCard(players[0], setOne, ZoneNames::TABLE, players[0], ZoneNames::TABLE, 3, 1);
    EXPECT_FALSE(recompute().contains(bear));
    EXPECT_EQ(bear->getPT(), "4/4");
}

TEST_F(TimestampTest, ControlChangeDoesNotRestamp)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *setOne = put(players[0], "Test Set One");
    Server_Card *setFour = put(players[0], "Test Set Four");
    ASSERT_TRUE(bear && setOne && setFour);

    EXPECT_FALSE(recompute().contains(bear));
    EXPECT_EQ(bear->getPT(), "4/4");

    // Changing controller of Test Set One (TABLE -> opponent TABLE) must not restamp it.
    moveCard(players[0], setOne, ZoneNames::TABLE, players[1], ZoneNames::TABLE, 0, 1);
    EXPECT_FALSE(recompute().contains(bear));
    EXPECT_EQ(bear->getPT(), "4/4");
}

TEST_F(TimestampTest, ReattachingRestamps)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *equipFive = put(players[0], "Test Set Five Equip");
    Server_Card *equipSix = put(players[0], "Test Set Six Equip");
    ASSERT_TRUE(bear && equipFive && equipSix);

    // Attach equipSix first, then equipFive: equipFive becomes attached later and wins.
    attachCard(players[0], equipSix, players[0], bear);
    attachCard(players[0], equipFive, players[0], bear);
    EXPECT_FALSE(recompute().contains(bear));
    EXPECT_EQ(bear->getPT(), "5/5");

    // Unattaching and re-attaching equipSix stamps equipSix again, so 6/6 wins.
    attachCard(players[0], equipSix, nullptr, nullptr);
    attachCard(players[0], equipSix, players[0], bear);
    EXPECT_FALSE(recompute().contains(bear));
    EXPECT_EQ(bear->getPT(), "6/6");

    // Attaching an Aura to the creature does NOT restamp the creature or its existing Equipment.
    Server_Card *bear2 = put(players[0], "Test Bear");
    Server_Card *auraSeven = put(players[0], "Test Set Seven Aura");
    ASSERT_TRUE(bear2 && auraSeven);
    const quint64 bearStampBefore = bear->getTimestamp();
    attachCard(players[0], auraSeven, players[0], bear);
    EXPECT_EQ(bear->getTimestamp(), bearStampBefore);
    EXPECT_FALSE(recompute().contains(bear));
    EXPECT_EQ(bear->getPT(), "7/7");
    // Unattach auraSeven: bear still has equipSix (later) over equipFive (earlier).
    attachCard(players[0], auraSeven, nullptr, nullptr);
    EXPECT_FALSE(recompute().contains(bear));
    EXPECT_EQ(bear->getPT(), "6/6");
}

TEST_F(TimestampTest, UndoRestoresTheStamp)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *otherBear = put(players[0], "Test Bear");
    Server_Card *equipFive = put(players[0], "Test Set Five Equip");
    Server_Card *equipSix = put(players[0], "Test Set Six Equip");
    ASSERT_TRUE(bear && otherBear && equipFive && equipSix);

    attachCard(players[0], equipFive, players[0], otherBear);
    attachCard(players[0], equipSix, players[0], bear);
    EXPECT_FALSE(recompute().contains(bear));
    EXPECT_EQ(bear->getPT(), "6/6");

    // Equip equipFive onto bear via activated AB$ Attach: equipFive becomes newer -> 5/5.
    ASSERT_EQ(activateAndResolve(players[0], equipFive, players[0], bear), Response::RespOk);
    EXPECT_FALSE(recompute().contains(bear));
    EXPECT_EQ(bear->getPT(), "5/5");

    // Undoing the activated Equip puts equipFive back on otherBear with its old stamp.
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(equipFive->getParentCard(), otherBear);
    EXPECT_FALSE(recompute().contains(bear));
    EXPECT_EQ(bear->getPT(), "6/6");

    // Attach equipFive to bear, then re-attach equipSix (equipSix is newest -> 6/6),
    // then move equipFive from bear to otherBear via Equip and undo it: equipFive must NOT become newer than equipSix!
    attachCard(players[0], equipFive, players[0], bear);
    EXPECT_FALSE(recompute().contains(bear));
    EXPECT_EQ(bear->getPT(), "5/5");
    attachCard(players[0], equipSix, nullptr, nullptr);
    attachCard(players[0], equipSix, players[0], bear);
    EXPECT_FALSE(recompute().contains(bear));
    EXPECT_EQ(bear->getPT(), "6/6");
    ASSERT_EQ(activateAndResolve(players[0], equipFive, players[0], otherBear), Response::RespOk);
    EXPECT_FALSE(recompute().contains(bear));
    EXPECT_EQ(bear->getPT(), "6/6");
    GameEventStorage undoGes2;
    ASSERT_EQ(undoResolve(players[0], undoGes2), Response::RespOk);
    EXPECT_EQ(equipFive->getParentCard(), bear);
    EXPECT_FALSE(recompute().contains(bear));
    EXPECT_EQ(bear->getPT(), "6/6") << "undoing Equip must restore equipFive's older timestamp";

    // Undoing a LeaveBattlefield resolve restores the permanent's old timestamp via CardRulesState::restore.
    Server_Card *setOne = put(players[0], "Test Set One");
    Server_Card *setFour = put(players[0], "Test Set Four");
    ASSERT_TRUE(setOne && setFour);
    EXPECT_FALSE(recompute().contains(bear));
    EXPECT_EQ(bear->getPT(), "4/4");
    Server_Card *shatter = put(players[0], "Test Shatter", ZoneNames::STACK);
    ASSERT_NE(shatter, nullptr);
    drawTargetArrow(players[0], shatter, players[0], setOne);
    GameEventStorage resGes;
    ASSERT_EQ(resolve(players[0], shatter, resGes), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCard(setOne->getId()), nullptr);
    GameEventStorage undoDestroyGes;
    ASSERT_EQ(undoResolve(players[0], undoDestroyGes), Response::RespOk);
    EXPECT_NE(zone(players[0], ZoneNames::TABLE)->getCard(setOne->getId()), nullptr);
    EXPECT_FALSE(recompute().contains(bear));
    EXPECT_EQ(bear->getPT(), "4/4") << "undoing destruction must restore setOne's older timestamp";
}

TEST_F(TimestampTest, TiedSettersStayManual)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *s1 = findCard(players[0], "Test Set One");
    Server_Card *s4 = findCard(players[0], "Test Set Four");
    ASSERT_TRUE(bear && s1 && s4);

    // Move two differing setters onto the battlefield in a single moveCard call: they share a timestamp.
    Server_CardZone *deck = zone(players[0], ZoneNames::DECK);
    Server_CardZone *table = zone(players[0], ZoneNames::TABLE);
    CardToMove m1;
    m1.set_card_id(deck->getCards().indexOf(s1));
    CardToMove m2;
    m2.set_card_id(deck->getCards().indexOf(s4));
    GameEventStorage ges;
    ASSERT_EQ(players[0]->moveCard(ges, deck, {&m1, &m2}, table, 0, 0), Response::RespOk);

    EXPECT_TRUE(recompute().contains(bear));

    // A later setter that overwrites both resolves the tie.
    Server_Card *anim = put(players[0], "Test Animate", ZoneNames::STACK);
    ASSERT_NE(anim, nullptr);
    drawTargetArrow(players[0], anim, players[0], bear);
    GameEventStorage animGes;
    ASSERT_EQ(resolve(players[0], anim, animGes), Response::RespOk);
    EXPECT_FALSE(recompute().contains(bear));
    EXPECT_EQ(bear->getPT(), "3/3");

    // Undoing Animate removes its EndOfTurnBuff by value (operator== ignores timestamp) and restores manual tie.
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
    EXPECT_TRUE(recompute().contains(bear));
}

TEST_F(TimestampTest, TiedSettersWithSameResultAreNotManual)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *s4a = findCard(players[0], "Test Set Four");
    Server_Card *s4b = findCard(players[0], "Test Set Four B");
    ASSERT_TRUE(bear && s4a && s4b);

    Server_CardZone *deck = zone(players[0], ZoneNames::DECK);
    Server_CardZone *table = zone(players[0], ZoneNames::TABLE);
    CardToMove m1;
    m1.set_card_id(deck->getCards().indexOf(s4a));
    CardToMove m2;
    m2.set_card_id(deck->getCards().indexOf(s4b));
    GameEventStorage ges;
    ASSERT_EQ(players[0]->moveCard(ges, deck, {&m1, &m2}, table, 0, 0), Response::RespOk);

    EXPECT_FALSE(recompute().contains(bear));
    EXPECT_EQ(bear->getPT(), "4/4");
}

TEST_F(TimestampTest, StaticAfterAnimateWins)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *anim = put(players[0], "Test Animate", ZoneNames::STACK);
    ASSERT_TRUE(bear && anim);
    drawTargetArrow(players[0], anim, players[0], bear);
    GameEventStorage resGes;
    ASSERT_EQ(resolve(players[0], anim, resGes), Response::RespOk);
    EXPECT_FALSE(recompute().contains(bear));
    EXPECT_EQ(bear->getPT(), "3/3");

    // A static entering AFTER Animate resolved has a later timestamp and wins over Animate.
    Server_Card *setFour = put(players[0], "Test Set Four");
    ASSERT_NE(setFour, nullptr);
    EXPECT_FALSE(recompute().contains(bear));
    EXPECT_EQ(bear->getPT(), "4/4");

    // A second Animate resolving AFTER Test Set Four has an even later timestamp and wins.
    Server_Card *anim2 = put(players[0], "Test Animate", ZoneNames::STACK);
    ASSERT_NE(anim2, nullptr);
    drawTargetArrow(players[0], anim2, players[0], bear);
    GameEventStorage resGes2;
    ASSERT_EQ(resolve(players[0], anim2, resGes2), Response::RespOk);
    EXPECT_FALSE(recompute().contains(bear));
    EXPECT_EQ(bear->getPT(), "3/3");
}

TEST_F(TimestampTest, EffectStaticHasTimestampOrdering)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *eff = put(players[0], "Test Effect Setter", ZoneNames::STACK);
    ASSERT_TRUE(bear && eff);
    GameEventStorage effGes;
    ASSERT_EQ(resolve(players[0], eff, effGes), Response::RespOk);
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    EXPECT_GT(game->getEffectStatics().first().timestamp, 0u);
    EXPECT_FALSE(recompute().contains(bear));
    EXPECT_EQ(bear->getPT(), "3/3");

    // Undoing the Effect removes it cleanly even though it was stamped on addEffectStatic.
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_TRUE(game->getEffectStatics().isEmpty());

    // An EffectStatic that sets base P/T is ordered by timestamp against permanent statics.
    Server_Card *src = put(players[0], "Test Effect Set Pt Source", ZoneNames::GRAVE);
    ASSERT_NE(src, nullptr);
    EffectStatic ptEntry;
    ptEntry.controllerId = players[0]->getPlayerId();
    ptEntry.sourcePlayerId = players[0]->getPlayerId();
    ptEntry.sourceCardId = src->getId();
    ptEntry.sourceCard = src;
    ptEntry.statics = {QStringLiteral("EffSetST")};
    game->addEffectStatic(ptEntry);
    EXPECT_FALSE(recompute().contains(bear));
    EXPECT_EQ(bear->getPT(), "5/5");

    // Static entering after EffectStatic beats it.
    Server_Card *setOne = put(players[0], "Test Set One");
    ASSERT_NE(setOne, nullptr);
    EXPECT_FALSE(recompute().contains(bear));
    EXPECT_EQ(bear->getPT(), "1/1");
}

TEST_F(TimestampTest, TurningFaceUpDownAndTransformingRestamp)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *morphSetter = put(players[0], "Test Morph Setter");
    Server_Card *setFour = put(players[0], "Test Set Four");
    ASSERT_TRUE(bear && morphSetter && setFour);
    EXPECT_FALSE(recompute().contains(bear));
    EXPECT_EQ(bear->getPT(), "4/4");

    // Turn morphSetter face down, then face up: it gets a new timestamp > setFour, so 8/8 wins.
    ResponseContainer rc(0);
    GameEventStorage ges;
    Command_FlipCard flipDown;
    flipDown.set_zone(ZoneNames::TABLE);
    flipDown.set_card_id(morphSetter->getId());
    flipDown.set_face_down(true);
    ASSERT_EQ(players[0]->cmdFlipCard(flipDown, rc, ges), Response::RespOk);
    EXPECT_FALSE(recompute().contains(bear));
    EXPECT_EQ(bear->getPT(), "4/4");

    Command_FlipCard flipUp;
    flipUp.set_zone(ZoneNames::TABLE);
    flipUp.set_card_id(morphSetter->getId());
    flipUp.set_face_down(false);
    ASSERT_EQ(players[0]->cmdFlipCard(flipUp, rc, ges), Response::RespOk);
    EXPECT_FALSE(recompute().contains(bear));
    EXPECT_EQ(bear->getPT(), "8/8");

    // Transforming a permanent via AttrActiveFace stamps it, so its back face beats morphSetter.
    Server_Card *dfc = put(players[0], "Test DFC Setter");
    ASSERT_NE(dfc, nullptr);
    EXPECT_FALSE(recompute().contains(bear));
    EXPECT_EQ(bear->getPT(), "1/1");
    // Re-flip morphSetter so morphSetter (8/8) is newer than dfc (1/1).
    ASSERT_EQ(players[0]->cmdFlipCard(flipDown, rc, ges), Response::RespOk);
    ASSERT_EQ(players[0]->cmdFlipCard(flipUp, rc, ges), Response::RespOk);
    EXPECT_FALSE(recompute().contains(bear));
    EXPECT_EQ(bear->getPT(), "8/8");

    Command_SetCardAttr transformCmd;
    transformCmd.set_zone(ZoneNames::TABLE);
    transformCmd.set_card_id(dfc->getId());
    transformCmd.set_attribute(AttrActiveFace);
    transformCmd.set_attr_value("Test DFC Back");
    ASSERT_EQ(players[0]->cmdSetCardAttr(transformCmd, rc, ges), Response::RespOk);
    EXPECT_FALSE(recompute().contains(bear));
    EXPECT_EQ(bear->getPT(), "9/9");
}

TEST_F(TimestampTest, TokenReplaceInPlaceCopiesOldStamps)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *setFour = put(players[0], "Test Set Four");
    Server_Card *equipFive = put(players[0], "Test Set Five Equip");
    ASSERT_TRUE(bear && setFour && equipFive);
    attachCard(players[0], equipFive, players[0], bear);
    EXPECT_FALSE(recompute().contains(bear));
    EXPECT_EQ(bear->getPT(), "5/5");

    // Put setOne on table AFTER equipFive so setOne (1/1) is newest.
    Server_Card *setOne = put(players[0], "Test Set One");
    ASSERT_NE(setOne, nullptr);
    EXPECT_FALSE(recompute().contains(bear));
    EXPECT_EQ(bear->getPT(), "1/1");

    // Replace setFour (older than setOne) in place with a Test Set Four token: must copy setFour's old
    // timestamp, so setOne (1/1) STILL wins over the replacement token!
    const quint64 setFourStamp = setFour->getTimestamp();
    const quint64 equipStamp = equipFive->getTimestamp();
    Command_CreateToken replaceCmd;
    replaceCmd.set_zone(ZoneNames::TABLE);
    replaceCmd.set_card_name("Test Set Four");
    replaceCmd.set_target_zone(ZoneNames::TABLE);
    replaceCmd.set_target_card_id(setFour->getId());
    replaceCmd.set_target_mode(Command_CreateToken::TRANSFORM_INTO);
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdCreateToken(replaceCmd, rc, ges), Response::RespOk);
    Server_Card *replacementSetFour = zone(players[0], ZoneNames::TABLE)->getCards().last();
    EXPECT_EQ(replacementSetFour->getTimestamp(), setFourStamp);
    EXPECT_FALSE(recompute().contains(bear));
    EXPECT_EQ(bear->getPT(), "1/1") << "token replacing a card in place must keep the old stamp";

    // Also verify replacing bear in place keeps bear's and equipFive's old stamps.
    const quint64 bearStamp = bear->getTimestamp();
    Command_CreateToken replaceBear;
    replaceBear.set_zone(ZoneNames::TABLE);
    replaceBear.set_card_name("Test Bear");
    replaceBear.set_pt("2/2");
    replaceBear.set_target_zone(ZoneNames::TABLE);
    replaceBear.set_target_card_id(bear->getId());
    replaceBear.set_target_mode(Command_CreateToken::TRANSFORM_INTO);
    ASSERT_EQ(players[0]->cmdCreateToken(replaceBear, rc, ges), Response::RespOk);
    Server_Card *newBear = zone(players[0], ZoneNames::TABLE)->getCards().last();
    ASSERT_NE(newBear, nullptr);
    EXPECT_EQ(newBear->getTimestamp(), bearStamp);
    EXPECT_EQ(equipFive->getTimestamp(), equipStamp);
    EXPECT_EQ(equipFive->getParentCard(), newBear);
    EXPECT_FALSE(recompute().contains(newBear));
    EXPECT_EQ(newBear->getPT(), "1/1");
}

TEST_F(TimestampTest, StationChargeDoesNotRestamp)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *station = put(players[0], "Test Station Setter");
    Server_Card *setOne = put(players[0], "Test Set One");
    ASSERT_TRUE(bear && station && setOne);
    const quint64 stationStamp = station->getTimestamp();

    // Putting charge counters on station later does NOT restamp it, so setOne (T3 > T2) still wins!
    ASSERT_TRUE(station->setCounterByType(QStringLiteral("charge"), 2));
    EXPECT_EQ(station->getTimestamp(), stationStamp);
    EXPECT_FALSE(recompute().contains(bear));
    EXPECT_EQ(bear->getPT(), "1/1");
}

TEST_F(TimestampTest, GrantedStaticUsesMaxOfReceiverAndGrantor)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *grantSix = put(players[0], "Test Grant Six");
    Server_Card *sliver = put(players[0], "Test Sliver");
    Server_Card *setFour = put(players[0], "Test Set Four");
    ASSERT_TRUE(bear && grantSix && sliver && setFour);

    // max(receiver=sliver, grantor=grantSix) < setFour, so setFour (4/4) wins.
    EXPECT_FALSE(recompute().contains(bear));
    EXPECT_EQ(bear->getPT(), "4/4");

    // Re-entering the receiver (sliver) advances max(receiver, grantor) past setFour, even with an older grantor.
    moveCard(players[0], sliver, ZoneNames::TABLE, players[0], ZoneNames::GRAVE);
    moveCard(players[0], sliver, ZoneNames::GRAVE, players[0], ZoneNames::TABLE);
    EXPECT_FALSE(recompute().contains(bear));
    EXPECT_EQ(bear->getPT(), "6/6");

    // A newer static (setOne) beats the granted static until the grantor re-enters.
    Server_Card *setOne = put(players[0], "Test Set One");
    ASSERT_NE(setOne, nullptr);
    EXPECT_FALSE(recompute().contains(bear));
    EXPECT_EQ(bear->getPT(), "1/1");

    // Re-entering the grantor (grantSix) advances max(receiver, grantor) past setOne, even with an older receiver.
    moveCard(players[0], grantSix, ZoneNames::TABLE, players[0], ZoneNames::GRAVE);
    moveCard(players[0], grantSix, ZoneNames::GRAVE, players[0], ZoneNames::TABLE);
    EXPECT_FALSE(recompute().contains(bear));
    EXPECT_EQ(bear->getPT(), "6/6");
}

TEST_F(TimestampTest, UndoLeaveBattlefieldRestoresTransformedTimestamp)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *dfc = put(players[0], "Test DFC Setter");
    ASSERT_TRUE(bear && dfc);

    // Transform dfc to its back face (9/9), then put morphSetter (8/8) later so morphSetter is newer.
    ResponseContainer rc(0);
    GameEventStorage ges;
    Command_SetCardAttr transformCmd;
    transformCmd.set_zone(ZoneNames::TABLE);
    transformCmd.set_card_id(dfc->getId());
    transformCmd.set_attribute(AttrActiveFace);
    transformCmd.set_attr_value("Test DFC Back");
    ASSERT_EQ(players[0]->cmdSetCardAttr(transformCmd, rc, ges), Response::RespOk);

    Server_Card *morphSetter = put(players[0], "Test Morph Setter");
    ASSERT_NE(morphSetter, nullptr);
    EXPECT_FALSE(recompute().contains(bear));
    EXPECT_EQ(bear->getPT(), "8/8");

    const quint64 dfcStampBefore = dfc->getTimestamp();
    Server_Card *shatter = put(players[0], "Test Shatter", ZoneNames::STACK);
    ASSERT_NE(shatter, nullptr);
    drawTargetArrow(players[0], shatter, players[0], dfc);
    GameEventStorage resGes;
    ASSERT_EQ(resolve(players[0], shatter, resGes), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCard(dfc->getId()), nullptr);

    // Undoing destruction restores dfc's back face without giving it a newer timestamp than morphSetter.
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    Server_Card *restoredDfc = zone(players[0], ZoneNames::TABLE)->getCard(dfc->getId());
    ASSERT_NE(restoredDfc, nullptr);
    EXPECT_EQ(restoredDfc->getActiveFace(), "Test DFC Back");
    EXPECT_EQ(restoredDfc->getTimestamp(), dfcStampBefore);
    EXPECT_FALSE(recompute().contains(bear));
    EXPECT_EQ(bear->getPT(), "8/8");
}

TEST_F(TimestampTest, UndoLeaveBattlefieldRestoresAttachmentTimestamps)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *equipFive = put(players[0], "Test Set Five Equip");
    Server_Card *auraSeven = put(players[0], "Test Set Seven Aura");
    ASSERT_TRUE(bear && equipFive && auraSeven);

    attachCard(players[0], equipFive, players[0], bear);
    attachCard(players[0], auraSeven, players[0], bear);

    // Put setOne AFTER both attachments so setOne (1/1) is newest.
    Server_Card *setOne = put(players[0], "Test Set One");
    ASSERT_NE(setOne, nullptr);
    EXPECT_FALSE(recompute().contains(bear));
    EXPECT_EQ(bear->getPT(), "1/1");

    // 1. Destroy the host (bear): equipFive is detached (detachedAttachments); undoing must keep equipFive's stamp.
    const quint64 bearStampBefore = bear->getTimestamp();
    const quint64 equipStampBefore = equipFive->getTimestamp();
    const quint64 auraStampBefore = auraSeven->getTimestamp();
    Server_Card *shatterHost = put(players[0], "Test Shatter", ZoneNames::STACK);
    ASSERT_NE(shatterHost, nullptr);
    drawTargetArrow(players[0], shatterHost, players[0], bear);
    GameEventStorage resHostGes;
    ASSERT_EQ(resolve(players[0], shatterHost, resHostGes), Response::RespOk);

    GameEventStorage undoHostGes;
    ASSERT_EQ(undoResolve(players[0], undoHostGes), Response::RespOk);
    Server_Card *restoredBear = zone(players[0], ZoneNames::TABLE)->getCard(bear->getId());
    ASSERT_NE(restoredBear, nullptr);
    EXPECT_EQ(restoredBear->getTimestamp(), bearStampBefore);
    EXPECT_EQ(equipFive->getParentCard(), restoredBear);
    EXPECT_EQ(equipFive->getTimestamp(), equipStampBefore);
    EXPECT_FALSE(recompute().contains(restoredBear));
    EXPECT_EQ(restoredBear->getPT(), "1/1") << "re-attaching detached Equipment on undo must keep its old timestamp";

    // 2. Destroy the Aura (auraSeven): auraSeven returns in leftBattlefield and re-attaches; undoing must keep its
    // stamp.
    Server_Card *shatterAura = put(players[0], "Test Shatter", ZoneNames::STACK);
    ASSERT_NE(shatterAura, nullptr);
    drawTargetArrow(players[0], shatterAura, players[0], auraSeven);
    GameEventStorage resAuraGes;
    ASSERT_EQ(resolve(players[0], shatterAura, resAuraGes), Response::RespOk);

    GameEventStorage undoAuraGes;
    ASSERT_EQ(undoResolve(players[0], undoAuraGes), Response::RespOk);
    Server_Card *restoredAura = zone(players[0], ZoneNames::TABLE)->getCard(auraSeven->getId());
    ASSERT_NE(restoredAura, nullptr);
    EXPECT_EQ(restoredAura->getParentCard(), restoredBear);
    EXPECT_EQ(restoredAura->getTimestamp(), auraStampBefore);
    EXPECT_FALSE(recompute().contains(restoredBear));
    EXPECT_EQ(restoredBear->getPT(), "1/1") << "re-attaching returned Aura on undo must keep its old timestamp";
}

} // namespace
