/** @file changezone_diff_cmc_test.cpp
 *  @brief W23-5 ChangeZone TargetsWithDifferentCMC: Distinct mana value target enforcement on targeted ChangeZone
 *         Uses made-up scripts only.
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
    {"imp", "Name:Test Imp\nManaCost:B\nTypes:Creature Imp\nPT:1/1\n"},
    {"elf", "Name:Test Elf\nManaCost:G\nTypes:Creature Elf\nPT:1/1\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"zombie", "Name:Test Zombie\nManaCost:1 B\nTypes:Creature Zombie\nPT:2/1\n"},
    {"ogre", "Name:Test Ogre\nManaCost:2 R\nTypes:Creature Ogre\nPT:3/3\n"},
    {"xguy", "Name:Test XGuy\nManaCost:X R\nTypes:Creature Elemental\nPT:1/1\n"},
    {"modal", "Name:Test Modal\nManaCost:1 W\nTypes:Creature Soldier\nPT:2/1\nAlternateMode:Modal\n"
              "ALTERNATE\nName:Test Modal Land\nManaCost:no cost\nTypes:Land\n"},
    {"fixed", "Name:Test FixedDiff\nManaCost:1 B\nTypes:Sorcery\n"
              "A:SP$ ChangeZone | Origin$ Graveyard | Destination$ Battlefield | TargetMin$ 0 | TargetMax$ 3 | "
              "TargetsWithDifferentCMC$ True | ValidTgts$ Creature.YouOwn\n"},
    {"awakening", "Name:Test Awakening\nManaCost:X B B B\nTypes:Sorcery\n"
                  "A:SP$ ChangeZone | Origin$ Graveyard | Destination$ Battlefield | TargetMin$ 0 | TargetMax$ Y | "
                  "ValidTgts$ Creature.YouOwn+cmcLEX | TargetsWithDifferentCMC$ True\n"
                  "SVar:X:Count$xPaid\nSVar:Y:Count$ValidGraveyard Creature.YouOwn\n"},
    {"longrest", "Name:Test LongRest\nManaCost:X G G G\nTypes:Sorcery\n"
                 "A:SP$ ChangeZone | Origin$ Graveyard | Destination$ Hand | TargetMin$ X | TargetMax$ X | "
                 "TargetsWithDifferentCMC$ True | ValidTgts$ Card.YouOwn | RememberChanged$ True\n"
                 "SVar:X:Count$xPaid\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Imp", "Test Elf", "Test Bear", "Test Zombie", "Test Ogre", "Test XGuy", "Test Modal",
                             "Test FixedDiff", "Test Awakening", "Test LongRest", "Test Unscripted"}) {
        for (int i = 0; i < 3; ++i) {
            deck.addCard(name, "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

class ChangezoneDiffCmcTest : public ::testing::Test
{
protected:
    QuietRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};
    Server_Card *lastSpell = nullptr;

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

    Response::ResponseCode castAtAll(Server_Player *caster,
                                     const QString &spellName,
                                     const QList<Server_Card *> &targets,
                                     GameEventStorage &ges,
                                     int xPaid = -1)
    {
        Server_Card *onStack = put(caster, spellName, ZoneNames::STACK);
        if (!onStack) {
            return Response::RespInvalidData;
        }
        if (xPaid >= 0) {
            onStack->setXPaid(xPaid);
        }
        for (Server_Card *target : targets) {
            EXPECT_EQ(arrow(caster, onStack, target), Response::RespOk);
        }
        lastSpell = onStack;
        return resolve(caster, onStack, ges);
    }

    static QString zoneOf(const Server_Card *card)
    {
        return card->getZone()->getName();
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

TEST_F(ChangezoneDiffCmcTest, DistinctCmcsMoveAllTargets)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *imp = put(p, QStringLiteral("Test Imp"), ZoneNames::GRAVE);
    Server_Card *bear = put(p, QStringLiteral("Test Bear"), ZoneNames::GRAVE);
    Server_Card *ogre = put(p, QStringLiteral("Test Ogre"), ZoneNames::GRAVE);
    ASSERT_TRUE(imp && bear && ogre);

    GameEventStorage ges;
    ASSERT_EQ(castAtAll(p, QStringLiteral("Test FixedDiff"), {imp, bear, ogre}, ges), Response::RespOk);
    EXPECT_EQ(zoneOf(imp), QString(ZoneNames::TABLE));
    EXPECT_EQ(zoneOf(bear), QString(ZoneNames::TABLE));
    EXPECT_EQ(zoneOf(ogre), QString(ZoneNames::TABLE));
}

TEST_F(ChangezoneDiffCmcTest, SharedCmcRefusesCleanlyAndMovesNothing)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *imp = put(p, QStringLiteral("Test Imp"), ZoneNames::GRAVE);
    Server_Card *bear = put(p, QStringLiteral("Test Bear"), ZoneNames::GRAVE);
    Server_Card *zombie = put(p, QStringLiteral("Test Zombie"), ZoneNames::GRAVE);
    ASSERT_TRUE(imp && bear && zombie);

    GameEventStorage ges;
    (void)castAtAll(p, QStringLiteral("Test FixedDiff"), {bear, zombie}, ges);
    EXPECT_NE(noticeText(ges).indexOf(QStringLiteral("different mana values")), -1) << noticeText(ges).toStdString();
    EXPECT_EQ(zoneOf(bear), QString(ZoneNames::GRAVE));
    EXPECT_EQ(zoneOf(zombie), QString(ZoneNames::GRAVE));
    EXPECT_EQ(zoneOf(lastSpell), QString(ZoneNames::STACK));

    GameEventStorage gesOk;
    ASSERT_EQ(castAtAll(p, QStringLiteral("Test FixedDiff"), {imp, bear}, gesOk), Response::RespOk);
    EXPECT_EQ(zoneOf(imp), QString(ZoneNames::TABLE));
    EXPECT_EQ(zoneOf(bear), QString(ZoneNames::TABLE));
}

TEST_F(ChangezoneDiffCmcTest, AgadeemAndLongRestShapesWorkWithXPaid)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *imp = put(p, QStringLiteral("Test Imp"), ZoneNames::GRAVE);
    Server_Card *elf = put(p, QStringLiteral("Test Elf"), ZoneNames::GRAVE);
    Server_Card *bear = put(p, QStringLiteral("Test Bear"), ZoneNames::GRAVE);
    Server_Card *zombie = put(p, QStringLiteral("Test Zombie"), ZoneNames::GRAVE);
    ASSERT_TRUE(imp && elf && bear && zombie);

    // Agadeem shape: X=2 allows CMC 1 and 2, refuses shared CMC 2 and 2
    GameEventStorage gesAwakenBad;
    (void)castAtAll(p, QStringLiteral("Test Awakening"), {bear, zombie}, gesAwakenBad, 2);
    EXPECT_NE(noticeText(gesAwakenBad).indexOf(QStringLiteral("different mana values")), -1);
    EXPECT_EQ(zoneOf(bear), QString(ZoneNames::GRAVE));

    GameEventStorage gesAwakenOk;
    ASSERT_EQ(castAtAll(p, QStringLiteral("Test Awakening"), {imp, bear}, gesAwakenOk, 2), Response::RespOk);
    EXPECT_EQ(zoneOf(imp), QString(ZoneNames::TABLE));
    EXPECT_EQ(zoneOf(bear), QString(ZoneNames::TABLE));

    // Long Rest shape: X=2 returns 2 targets with different CMCs to hand, refuses same CMC
    Server_Card *imp2 = put(p, QStringLiteral("Test Imp"), ZoneNames::GRAVE);
    ASSERT_TRUE(imp2);
    GameEventStorage gesRestBad;
    (void)castAtAll(p, QStringLiteral("Test LongRest"), {elf, imp2}, gesRestBad, 2);
    EXPECT_NE(noticeText(gesRestBad).indexOf(QStringLiteral("different mana values")), -1);
    EXPECT_EQ(zoneOf(elf), QString(ZoneNames::GRAVE));
    EXPECT_EQ(zoneOf(imp2), QString(ZoneNames::GRAVE));

    GameEventStorage gesRestOk;
    ASSERT_EQ(castAtAll(p, QStringLiteral("Test LongRest"), {elf, zombie}, gesRestOk, 2), Response::RespOk);
    EXPECT_EQ(zoneOf(elf), QString(ZoneNames::HAND));
    EXPECT_EQ(zoneOf(zombie), QString(ZoneNames::HAND));
}

TEST_F(ChangezoneDiffCmcTest, XInCostAndModalFrontFaceCmcChecked)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *xguy = put(p, QStringLiteral("Test XGuy"), ZoneNames::GRAVE);   // X R -> CMC 1
    Server_Card *imp = put(p, QStringLiteral("Test Imp"), ZoneNames::GRAVE);     // B -> CMC 1
    Server_Card *modal = put(p, QStringLiteral("Test Modal"), ZoneNames::GRAVE); // 1 W -> CMC 2
    Server_Card *bear = put(p, QStringLiteral("Test Bear"), ZoneNames::GRAVE);   // 1 G -> CMC 2
    ASSERT_TRUE(xguy && imp && modal && bear);

    GameEventStorage gesSameX;
    (void)castAtAll(p, QStringLiteral("Test FixedDiff"), {xguy, imp}, gesSameX);
    EXPECT_EQ(zoneOf(xguy), QString(ZoneNames::GRAVE));

    GameEventStorage gesSameModal;
    (void)castAtAll(p, QStringLiteral("Test FixedDiff"), {modal, bear}, gesSameModal);
    EXPECT_EQ(zoneOf(modal), QString(ZoneNames::GRAVE));

    GameEventStorage gesOk;
    ASSERT_EQ(castAtAll(p, QStringLiteral("Test FixedDiff"), {xguy, modal}, gesOk), Response::RespOk);
    EXPECT_EQ(zoneOf(xguy), QString(ZoneNames::TABLE));
    EXPECT_EQ(zoneOf(modal), QString(ZoneNames::TABLE));
}

TEST_F(ChangezoneDiffCmcTest, UnreadableCmcRefusesCleanly)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *imp = put(p, QStringLiteral("Test Imp"), ZoneNames::GRAVE);
    Server_Card *unscripted = put(p, QStringLiteral("Test Unscripted"), ZoneNames::GRAVE);
    ASSERT_TRUE(imp && unscripted);

    GameEventStorage ges;
    (void)castAtAll(p, QStringLiteral("Test LongRest"), {imp, unscripted}, ges, 2);
    EXPECT_NE(noticeText(ges).indexOf(QStringLiteral("mana value")), -1) << noticeText(ges).toStdString();
    EXPECT_EQ(zoneOf(imp), QString(ZoneNames::GRAVE));
    EXPECT_EQ(zoneOf(unscripted), QString(ZoneNames::GRAVE));
}

TEST_F(ChangezoneDiffCmcTest, DroppedIllegalTargetLeavesDistinctLegalTargets)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *imp = put(p, QStringLiteral("Test Imp"), ZoneNames::GRAVE);
    Server_Card *bear = put(p, QStringLiteral("Test Bear"), ZoneNames::GRAVE);
    Server_Card *zombie = put(p, QStringLiteral("Test Zombie"), ZoneNames::GRAVE);
    ASSERT_TRUE(imp && bear && zombie);

    Server_Card *spell = put(p, QStringLiteral("Test FixedDiff"), ZoneNames::STACK);
    ASSERT_TRUE(spell);
    ASSERT_EQ(arrow(p, spell, imp), Response::RespOk);
    ASSERT_EQ(arrow(p, spell, bear), Response::RespOk);
    ASSERT_EQ(arrow(p, spell, zombie), Response::RespOk);

    // Move zombie out of graveyard before resolve so it becomes an illegal target and is dropped.
    CardToMove move;
    move.set_card_id(zombie->getId());
    GameEventStorage moveGes;
    ASSERT_EQ(p->moveCard(moveGes, zone(p, ZoneNames::GRAVE), {&move}, zone(p, ZoneNames::EXILE), 0, 0),
              Response::RespOk);

    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    EXPECT_EQ(zoneOf(imp), QString(ZoneNames::TABLE));
    EXPECT_EQ(zoneOf(bear), QString(ZoneNames::TABLE));
    EXPECT_EQ(zoneOf(zombie), QString(ZoneNames::EXILE));
}

TEST_F(ChangezoneDiffCmcTest, UndoResolvePutsEverythingBack)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *imp = put(p, QStringLiteral("Test Imp"), ZoneNames::GRAVE);
    Server_Card *bear = put(p, QStringLiteral("Test Bear"), ZoneNames::GRAVE);
    ASSERT_TRUE(imp && bear);

    GameEventStorage ges;
    ASSERT_EQ(castAtAll(p, QStringLiteral("Test FixedDiff"), {imp, bear}, ges), Response::RespOk);
    ASSERT_EQ(zone(p, ZoneNames::TABLE)->getCards().size(), 2);

    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(p, undoGes), Response::RespOk);
    EXPECT_TRUE(zone(p, ZoneNames::TABLE)->getCards().isEmpty());
    EXPECT_EQ(zoneOf(imp), QString(ZoneNames::GRAVE));
    EXPECT_EQ(zoneOf(bear), QString(ZoneNames::GRAVE));
}

TEST_F(ChangezoneDiffCmcTest, AutomateOffLeavesEffectsManual)
{
    startGame(false, false);
    Server_Player *p = players[0];
    Server_Card *imp = put(p, QStringLiteral("Test Imp"), ZoneNames::GRAVE);
    Server_Card *bear = put(p, QStringLiteral("Test Bear"), ZoneNames::GRAVE);
    ASSERT_TRUE(imp && bear);

    GameEventStorage ges;
    const Response::ResponseCode rc = castAtAll(p, QStringLiteral("Test FixedDiff"), {imp, bear}, ges);
    EXPECT_NE(rc, Response::RespOk);
    EXPECT_EQ(zoneOf(imp), QString(ZoneNames::GRAVE));
    EXPECT_EQ(zoneOf(bear), QString(ZoneNames::GRAVE));
    EXPECT_EQ(zoneOf(lastSpell), QString(ZoneNames::STACK));
}

} // namespace
