/** @file phasing_test.cpp
 *  @brief PHASING: Phases effect, phased-out permanents ignored by targeting, untap and statics, phase-in at the controller's turn start, undo, the reconnect flag. Real Forge scripts need FORGE_CARDSFOLDER.
 */

#include "game/effect_handler.h"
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

#include <QFile>
#include <QProcessEnvironment>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/event_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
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
    {"mist", "Name:Test Mist\nManaCost:1 U\nTypes:Instant\n"
             "A:SP$ Phases | ValidTgts$ Creature | TargetMin$ 0 | TargetMax$ 2\n"},
    {"veil", "Name:Test Veil\nManaCost:2 W\nTypes:Instant\n"
             "A:SP$ Phases | Defined$ Valid Permanent.YouCtrl\n"},
    {"zap", "Name:Test Zap\nManaCost:1 R\nTypes:Instant\n"
            "A:SP$ DealDamage | ValidTgts$ Creature | NumDmg$ 1\n"},
    {"mirror", "Name:Test Mirror\nManaCost:0\nTypes:Artifact Creature Golem\nPT:1/1\n"
               "A:AB$ ExchangePower | Cost$ 0 | ValidTgts$ Creature | Defined$ Self | Duration$ UntilEndOfCombat\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"cloak", "Name:Test Cloak\nManaCost:1\nTypes:Artifact Equipment\n"},
    {"lord", "Name:Test Lord\nManaCost:2\nTypes:Creature Elf\nPT:1/1\n"
             "S:Mode$ Continuous | Affected$ Creature.YouCtrl+Other | AddPower$ 1 | AddToughness$ 1\n"},
};

/// The real script of @p file ("d/devoted_druid.txt"), or an empty string.
QString realScript(const QString &file)
{
    const QString folder = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    QFile f(folder + "/" + file);
    return !folder.isEmpty() && f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
}

const char *kRealScripts[][2] = {
    {"s/slip_out_the_back.txt", "slip"},
    {"t/teferis_protection.txt", "protection"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Mist", "Test Veil", "Test Zap", "Test Cloak", "Test Lord", "Test Mirror",
                             "Slip Out the Back", "Teferi's Protection"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 12; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class PhasingTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
        }
        for (const auto &[file, name] : kRealScripts) {
            const QString text = realScript(file);
            if (!text.isEmpty()) {
                server.library.addScript(name, text);
            }
        }
        for (int i = 0; i < 2; ++i) {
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
                          .maxPlayers = 2,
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
        for (int i = 0; i < 2; ++i) {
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
                const QList<Server_Card *> before = to->getCards();
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, to, 0, 0), Response::RespOk);
                for (Server_Card *moved : to->getCards()) {
                    if (!before.contains(moved)) {
                        return moved;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static int life(Server_Player *player)
    {
        return player->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
    }

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, Server_ArrowTarget *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(spell->getZone()->getName().toStdString());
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
};

bool phasedInfo(Server_Card *card)
{
    ServerInfo_Card info;
    card->getInfo(&info);
    return info.phased_out();
}

Response::ResponseCode nextTurnOf(Server_Player *player)
{
    GameCommand command;
    command.MutableExtension(Command_NextTurn::ext);
    ResponseContainer rc(0);
    GameEventStorage ges;
    return player->processGameCommand(command, rc, ges);
}

Response::ResponseCode setAttr(Server_Player *player, int cardId, CardAttribute attr, const char *value, GameEventStorage &ges)
{
    Command_SetCardAttr cmd;
    cmd.set_zone(ZoneNames::TABLE);
    cmd.set_card_id(cardId);
    cmd.set_attribute(attr);
    cmd.set_attr_value(value);
    ResponseContainer rc(0);
    return player->cmdSetCardAttr(cmd, rc, ges);
}

Response::ResponseCode setAttr(Server_Player *player, int cardId, CardAttribute attr, const char *value)
{
    GameEventStorage ges;
    return setAttr(player, cardId, attr, value, ges);
}

QList<int> deletedArrowIds(const GameEventStorage &ges)
{
    QList<int> ids;
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_DeleteArrow::ext)) {
            ids.append(event.GetExtension(Event_DeleteArrow::ext).arrow_id());
        }
    }
    return ids;
}

#define NEED_FORGE()                                                                                                   \
    if (realScript("s/slip_out_the_back.txt").isEmpty()) {                                                             \
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";                                                                   \
    }

TEST_F(PhasingTest, SupportCheckNamesTheRefusedParameters)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("SP$ Phases | ValidTgts$ Creature | TargetMin$ 0 | TargetMax$ 2")), QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ Phases | Defined$ Valid Permanent.YouCtrl")), QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ Phases | Defined$ Enchanted")), QStringList{});
    // #2190: RememberAffected$ is read (the phased permanents become the resolve's remembered cards).
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ Phases | Defined$ Self | RememberAffected$ True")),
              QStringList{});
    // t8-691 v2: "phases out until ..." is run now.
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ Phases | Defined$ Self | WontPhaseInNormal$ True")),
              QStringList{});
    for (const char *param : {"AllValid$ Creature", "PhaseInOrOut$ True"}) {
        EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse(QString("DB$ Phases | Defined$ Self | ") + param)).isEmpty()) << param;
    }
}

TEST_F(PhasingTest, TargetsPhaseOutWithAttachmentsAndUndo)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *cloak = put(players[1], "Test Cloak", ZoneNames::TABLE);
    cloak->setParentCard(bear);
    bear->setTapped(true);
    ASSERT_TRUE(bear->setCounter(100, 2));
    Server_Card *mist = put(players[0], "Test Mist", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], mist, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], mist, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_TRUE(bear->getPhasedOut());
    EXPECT_FALSE(bear->getPhasedOutIndirectly());
    EXPECT_TRUE(cloak->getPhasedOut());
    EXPECT_TRUE(cloak->getPhasedOutIndirectly());
    EXPECT_TRUE(phasedInfo(bear));
    EXPECT_TRUE(bear->getTapped()); // nothing else changed
    EXPECT_EQ(bear->getCounter(100), 2);
    EXPECT_EQ(cloak->getParentCard(), bear);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_FALSE(bear->getPhasedOut());
    EXPECT_FALSE(cloak->getPhasedOut());
    EXPECT_FALSE(phasedInfo(bear));
}

TEST_F(PhasingTest, UndoRefusedAfterItPhasedIn)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *mist = put(players[0], "Test Mist", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], mist, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], mist, ges), Response::RespOk);
    ASSERT_TRUE(bear->getPhasedOut());
    ASSERT_EQ(setAttr(players[1], bear->getId(), AttrPhasedOut, "0"), Response::RespOk);
    EXPECT_NE(undoResolve(players[0]), Response::RespOk);
}

TEST_F(PhasingTest, PhasedOutPermanentIsNotATargetNorACardForDamage)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_EQ(setAttr(players[1], bear->getId(), AttrPhasedOut, "1"), Response::RespOk);
    Server_Card *zap = put(players[0], "Test Zap", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], zap, bear), Response::RespOk);
    GameEventStorage ges;
    EXPECT_NE(resolve(players[0], zap, ges), Response::RespOk);
    EXPECT_EQ(bear->getDamage(), 0);
}

TEST_F(PhasingTest, MassPhaseOutTakesYourPermanentsOnly)
{
    startGame();
    Server_Card *mine = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *theirs = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *veil = put(players[0], "Test Veil", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], veil, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_TRUE(mine->getPhasedOut());
    EXPECT_FALSE(theirs->getPhasedOut());
}

TEST_F(PhasingTest, PhasesInAtItsControllersTurnStartNotTheOpponents)
{
    startGame();
    const int active = game->getActivePlayer();
    Server_Player *mine = players[active];
    Server_Player *other = players[1 - active];
    Server_Card *bear = put(mine, "Test Bear", ZoneNames::TABLE);
    Server_Card *cloak = put(mine, "Test Cloak", ZoneNames::TABLE);
    cloak->setParentCard(bear);
    bear->setTapped(true);
    ASSERT_EQ(setAttr(mine, bear->getId(), AttrPhasedOut, "1"), Response::RespOk);
    ASSERT_TRUE(cloak->getPhasedOutIndirectly());
    ASSERT_EQ(nextTurnOf(mine), Response::RespOk); // the opponent's turn
    EXPECT_TRUE(bear->getPhasedOut());
    ASSERT_EQ(nextTurnOf(other), Response::RespOk); // back to the controller
    EXPECT_FALSE(bear->getPhasedOut());
    EXPECT_FALSE(cloak->getPhasedOut());
    EXPECT_EQ(cloak->getParentCard(), bear);
    // Phasing in (CR 502.1) comes before the untap (CR 502.3), and the server now runs the untap step (#2013).
    EXPECT_FALSE(bear->getTapped());
}

TEST_F(PhasingTest, AutomationOffNothingPhasesInAndManualToggleWorks)
{
    startGame(false);
    const int active = game->getActivePlayer();
    Server_Card *bear = put(players[active], "Test Bear", ZoneNames::TABLE);
    ASSERT_EQ(setAttr(players[active], bear->getId(), AttrPhasedOut, "1"), Response::RespOk);
    ASSERT_TRUE(bear->getPhasedOut());
    ASSERT_EQ(nextTurnOf(players[active]), Response::RespOk);
    ASSERT_EQ(nextTurnOf(players[1 - active]), Response::RespOk);
    EXPECT_TRUE(bear->getPhasedOut());
    ASSERT_EQ(setAttr(players[active], bear->getId(), AttrPhasedOut, "0"), Response::RespOk);
    EXPECT_FALSE(bear->getPhasedOut());
}

TEST_F(PhasingTest, PhasingOutClearsArrowsBothWaysAndFromOpponentsEmittingDeleteArrow)
{
    startGame(false);
    const int active = game->getActivePlayer();
    const int other = 1 - active;
    Server_Card *source = put(players[active], "Test Bear", ZoneNames::STACK);
    Server_Card *bear = put(players[active], "Test Bear", ZoneNames::TABLE);
    Server_Card *oppBear = put(players[other], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(source, nullptr);
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(oppBear, nullptr);
    // Arrows TO the phasing-out card (same player and opponent) and FROM the phasing-out card.
    ASSERT_EQ(arrow(players[active], source, bear), Response::RespOk);
    ASSERT_EQ(arrow(players[other], oppBear, bear), Response::RespOk);
    ASSERT_EQ(arrow(players[active], bear, oppBear), Response::RespOk);
    ASSERT_EQ(players[active]->getArrows().size(), 2);
    ASSERT_EQ(players[other]->getArrows().size(), 1);
    QList<int> expectedIds;
    for (const Server_Arrow *a : players[active]->getArrows()) {
        expectedIds.append(a->getId());
    }
    for (const Server_Arrow *a : players[other]->getArrows()) {
        expectedIds.append(a->getId());
    }
    GameEventStorage ges;
    ASSERT_EQ(setAttr(players[active], bear->getId(), AttrPhasedOut, "1", ges), Response::RespOk);
    EXPECT_TRUE(bear->getPhasedOut());
    EXPECT_TRUE(players[active]->getArrows().isEmpty());
    EXPECT_TRUE(players[other]->getArrows().isEmpty());
    const QList<int> deleted = deletedArrowIds(ges);
    for (int id : expectedIds) {
        EXPECT_TRUE(deleted.contains(id)) << "missing Event_DeleteArrow for arrow_id " << id;
    }
}

TEST_F(PhasingTest, IndirectPhasingOutClearsArrowsOnAttachment)
{
    startGame(false);
    const int active = game->getActivePlayer();
    const int other = 1 - active;
    Server_Card *bear = put(players[active], "Test Bear", ZoneNames::TABLE);
    Server_Card *cloak = put(players[active], "Test Cloak", ZoneNames::TABLE);
    Server_Card *oppBear = put(players[other], "Test Bear", ZoneNames::TABLE);
    cloak->setParentCard(bear);
    ASSERT_EQ(arrow(players[other], oppBear, cloak), Response::RespOk);
    ASSERT_EQ(arrow(players[active], cloak, oppBear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(setAttr(players[active], bear->getId(), AttrPhasedOut, "1", ges), Response::RespOk);
    EXPECT_TRUE(cloak->getPhasedOutIndirectly());
    EXPECT_TRUE(players[active]->getArrows().isEmpty());
    EXPECT_TRUE(players[other]->getArrows().isEmpty());
    EXPECT_EQ(deletedArrowIds(ges).size(), 2);
}

TEST_F(PhasingTest, AutomatedPhasesClearsArrowsAndUndoPhasesInAndFizzlesSingleTargetSpell)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *zap = put(players[0], "Test Zap", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], zap, bear), Response::RespOk);
    ASSERT_EQ(players[0]->getArrows().size(), 1);
    Server_Card *mist = put(players[0], "Test Mist", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], mist, bear), Response::RespOk);

    GameEventStorage mistGes;
    ASSERT_EQ(resolve(players[0], mist, mistGes), Response::RespOk) << refusalOf(mistGes).toStdString();
    EXPECT_TRUE(bear->getPhasedOut());
    EXPECT_TRUE(players[0]->getArrows().isEmpty());
    EXPECT_GE(deletedArrowIds(mistGes).size(), 2);

    // Zap lost its single legal target when the bear phased out -> it fizzles per CR 608.2b / 702.26b.
    GameEventStorage zapGes;
    ASSERT_EQ(resolve(players[0], zap, zapGes), Response::RespOk) << refusalOf(zapGes).toStdString();
    EXPECT_TRUE(players[0]->getZones().value(ZoneNames::STACK)->getCards().isEmpty());
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, QStringLiteral("Test Zap")), 1);
    EXPECT_EQ(bear->getDamage(), 0);

    // Undoing Zap leaves the resolved mist top-of-history; undoing Mist phases Bear back in.
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_FALSE(bear->getPhasedOut());
}

TEST_F(PhasingTest, UntapAllSkipsPhasedOutAndLeavingTheBattlefieldClearsIt)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *other = put(players[0], "Test Bear", ZoneNames::TABLE);
    bear->setTapped(true);
    other->setTapped(true);
    ASSERT_EQ(setAttr(players[0], bear->getId(), AttrPhasedOut, "1"), Response::RespOk);
    ASSERT_EQ(setAttr(players[0], -1, AttrTapped, "0"), Response::RespOk);
    EXPECT_TRUE(bear->getTapped());
    EXPECT_FALSE(other->getTapped());
    CardToMove move;
    move.set_card_id(bear->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->moveCard(ges, players[0]->getZones().value(ZoneNames::TABLE), {&move},
                                   players[0]->getZones().value(ZoneNames::GRAVE), 0, 0),
              Response::RespOk);
    EXPECT_FALSE(bear->getPhasedOut());
    EXPECT_FALSE(phasedInfo(bear));
}

TEST_F(PhasingTest, PhasedOutLordStopsItsAnthem)
{
    startGame();
    Server_Card *lord = put(players[0], "Test Lord", ZoneNames::TABLE);
    Server_Card *cloak = put(players[0], "Test Cloak", ZoneNames::TABLE);
    ASSERT_NE(lord, nullptr);
    ASSERT_NE(cloak, nullptr);
    // the Lord (1/1) gives other creatures +1/+1: a bear is 3/3
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    GameEventStorage ges;
    game->recomputeStatics(ges);
    const QString withLord = bear->getPT();
    ASSERT_EQ(setAttr(players[0], lord->getId(), AttrPhasedOut, "1"), Response::RespOk);
    game->recomputeStatics(ges);
    EXPECT_NE(bear->getPT(), withLord);
    ASSERT_EQ(setAttr(players[0], lord->getId(), AttrPhasedOut, "0"), Response::RespOk);
    game->recomputeStatics(ges);
    EXPECT_EQ(bear->getPT(), withLord);
}

TEST_F(PhasingTest, RealSlipOutTheBackPutsACounterThenPhasesItOut)
{
    NEED_FORGE();
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *slip = put(players[0], "Slip Out the Back", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], slip, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], slip, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(bear->getCounter(100), 1);
    EXPECT_TRUE(bear->getPhasedOut());
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_FALSE(bear->getPhasedOut());
    EXPECT_EQ(bear->getCounter(100), 0);
}

// CantChangeLife, self protection from everything, Phases, and Stack->Exile are all automated, so Teferi's Protection
// resolves cleanly and undo restores the phased-in state.
TEST_F(PhasingTest, RealTeferisProtectionPhasesOutYourPermanentsAndExilesItself)
{
    NEED_FORGE();
    startGame();
    Server_Card *mine = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *protection = put(players[0], "Teferi's Protection", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], protection, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_TRUE(mine->getPhasedOut());
    EXPECT_EQ(count(players[0], ZoneNames::EXILE, QStringLiteral("Teferi's Protection")), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_FALSE(mine->getPhasedOut());
}

// An ability still on the stack whose source phased out does nothing that needs the source (CR 702.26: it doesn't
// exist).
TEST_F(PhasingTest, ExchangePowerDoesNothingWhenItsSourcePhasedOut)
{
    startGame();
    Server_Card *golem = put(players[0], "Test Mirror", ZoneNames::TABLE);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(golem, nullptr);
    ASSERT_NE(bear, nullptr);
    GameEventStorage ges;
    Command_ActivateAbility cmd;
    cmd.set_card_id(golem->getId());
    cmd.set_ability_index(0);
    ResponseContainer rc(0);
    ASSERT_EQ(players[0]->cmdActivateAbility(cmd, rc, ges), Response::RespOk);
    Server_Card *spell = players[0]->getZones().value(ZoneNames::STACK)->getCards().last();
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    ASSERT_EQ(setAttr(players[0], golem->getId(), AttrPhasedOut, "1"), Response::RespOk);
    resolve(players[0], spell, ges); // with no effect left to apply the resolve is refused as not automated
    game->recomputeStatics(ges);
    EXPECT_EQ(bear->getPT(), QStringLiteral("2/2"));
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
}

} // namespace
