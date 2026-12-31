/** @file t8_4369_layer2_control_face_down_phasing_test.cpp
 *  @brief #4369: Layer 2 control keeps applying to a face-down permanent and a phased-out permanent keeps its
 *         controller (and Aura) until it phases in; a borrowed phased-out permanent still returns to its owner
 *         when its controller leaves.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_gap_recorder.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <QList>
#include <QProcessEnvironment>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_set_designation.pb.h>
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
    {"legend", "Name:Test Legend\nManaCost:1 G\nTypes:Legendary Creature Bear\nPT:2/2\n"},
    {"flyer", "Name:Test Flyer\nManaCost:1 U\nTypes:Creature Bird\nPT:1/1\nK:Flying\n"},
    {"nonlegend_aura", "Name:Test Nonlegendary Aura\nManaCost:2 U\nTypes:Enchantment Aura\nK:Enchant:Creature\n"
                       "S:Mode$ Continuous | AffectedDefined$ Enchanted | Affected$ Creature.nonLegendary | "
                       "GainControl$ You\n"},
    {"flying_aura", "Name:Test Flying Aura\nManaCost:2 U\nTypes:Enchantment Aura\nK:Enchant:Creature\n"
                    "S:Mode$ Continuous | AffectedDefined$ Enchanted | Affected$ Creature.withFlying | "
                    "GainControl$ You\n"},
};

/// The real script of @p file ("c/control_magic.txt"), or an empty string.
QString realScript(const QString &file)
{
    const QString folder = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    QFile f(folder + "/" + file);
    return !folder.isEmpty() && f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
}

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Bear", "Test Legend", "Test Flyer", "Test Nonlegendary Aura", "Test Flying Aura",
                             "Control Magic", "Breezekeeper", "Garland, Royal Kidnapper"}) {
        for (int i = 0; i < 4; ++i) {
            deck.addCard(name, "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

class T8_4369Layer2ControlTest : public ::testing::Test
{
protected:
    QuietRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};
    bool forgeLoaded = false;

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        const std::pair<const char *, const char *> realFiles[] = {
            {"c/control_magic.txt", "Control Magic"},
            {"b/breezekeeper.txt", "Breezekeeper"},
            {"g/garland_royal_kidnapper.txt", "Garland, Royal Kidnapper"},
        };
        forgeLoaded = true;
        for (const auto &[file, name] : realFiles) {
            const QString text = realScript(file);
            if (text.isEmpty()) {
                forgeLoaded = false;
                continue;
            }
            server.library.addScript(name, text);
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

    void startGame(int maxPlayers = 2, bool commander = false, bool automate = true)
    {
        GameConfig config{.creatorInfo = users[0],
                          .gameId = 1,
                          .description = QString(),
                          .password = QString(),
                          .maxPlayers = maxPlayers,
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
        for (int i = 0; i < maxPlayers; ++i) {
            game->addPlayer(uis[i], rc, GameRoleInfo{}, false);
        }
        const auto all = game->getPlayers();
        for (int i = 0; i < maxPlayers; ++i) {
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

    static Response::ResponseCode attachCmd(Server_Player *owner, const Server_Card *child, const Server_Card *host)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_AttachCard::ext);
        cmd->set_start_zone(ZoneNames::TABLE);
        cmd->set_card_id(child->getId());
        cmd->set_target_player_id(host->getZone()->getPlayer()->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        cmd->set_target_card_id(host->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return owner->processGameCommand(command, rc, ges);
    }

    Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        ResponseContainer rc(0);
        GameEventStorage ges;
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    static Response::ResponseCode nextTurnOf(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_NextTurn::ext);
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->processGameCommand(command, rc, ges);
    }

    static Response::ResponseCode setPhasedOut(Server_Player *player, Server_Card *card, bool phasedOut)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_SetCardAttr::ext);
        cmd->set_zone(ZoneNames::TABLE);
        cmd->set_card_id(card->getId());
        cmd->set_attribute(AttrPhasedOut);
        cmd->set_attr_value(phasedOut ? "1" : "0");
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->processGameCommand(command, rc, ges);
    }

    static Response::ResponseCode concede(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_Concede::ext);
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->processGameCommand(command, rc, ges);
    }

    void setMonarch(Server_Player *holder, Server_Player *by)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_SetDesignation::ext);
        cmd->set_designation(Command_SetDesignation::MONARCH);
        cmd->set_player_id(holder->getPlayerId());
        ASSERT_EQ(send(by, command), Response::RespOk);
    }

    Server_Card *offerOf(Server_Player *player)
    {
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger() && !card->isOfferedAbility()) {
                return card;
            }
        }
        return nullptr;
    }

    /// Players[1] becomes the monarch and Garland's offered trigger is aimed at @p victim and resolved.
    void stealWithGarland(Server_Card *victim)
    {
        setMonarch(players[1], players[0]);
        Server_Card *offer = offerOf(players[0]);
        ASSERT_NE(offer, nullptr);
        GameCommand arrow;
        auto *a = arrow.MutableExtension(Command_CreateArrow::ext);
        a->set_start_player_id(players[0]->getPlayerId());
        a->set_start_zone(ZoneNames::STACK);
        a->set_start_card_id(offer->getId());
        a->set_target_player_id(players[1]->getPlayerId());
        a->set_target_zone(ZoneNames::TABLE);
        a->set_target_card_id(victim->getId());
        ASSERT_EQ(send(players[0], arrow), Response::RespOk);
        GameCommand resolveCmd;
        resolveCmd.MutableExtension(Command_ResolveCard::ext)->set_card_id(offer->getId());
        ASSERT_EQ(send(players[0], resolveCmd), Response::RespOk);
    }

    static bool onTable(Server_Player *player, Server_Card *card)
    {
        return zone(player, ZoneNames::TABLE)->getCards().contains(card);
    }

    static int controllerOf(const Server_Card *card)
    {
        return card && card->getZone() && card->getZone()->getPlayer() ? card->getZone()->getPlayer()->getPlayerId()
                                                                       : -1;
    }

    void recompute()
    {
        GameEventStorage ges;
        game->recomputeStatics(ges);
    }
};

TEST_F(T8_4369Layer2ControlTest, ControlMagicStaysWhenItsCreatureIsTurnedFaceDown)
{
    if (!forgeLoaded) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGame(2);
    Server_Card *bear = put(players[1], "Test Bear");
    Server_Card *aura = put(players[0], "Control Magic");
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(aura, nullptr);
    ASSERT_EQ(attachCmd(players[0], aura, bear), Response::RespOk);
    ASSERT_EQ(controllerOf(bear), players[0]->getPlayerId());

    // As Ixidron enters, it turns every other nontoken creature face down. Its mass SetState is not automated, so
    // the creature is turned down directly, as the replacement does.
    bear->setFaceDown(true);
    recompute();
    EXPECT_TRUE(bear->getFaceDown());
    EXPECT_EQ(controllerOf(bear), players[0]->getPlayerId()) << "Control Magic keeps the face-down creature";
    EXPECT_EQ(aura->getParentCard(), bear);
    EXPECT_FALSE(game->getControlEffects().isEmpty());
}

TEST_F(T8_4369Layer2ControlTest, GarlandControlStaysWhenItsCreatureIsTurnedFaceDown)
{
    if (!forgeLoaded) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGame(3, true);
    Server_Card *garland = put(players[0], "Garland, Royal Kidnapper");
    Server_Card *bear = put(players[1], "Test Bear");
    ASSERT_NE(garland, nullptr);
    ASSERT_NE(bear, nullptr);
    stealWithGarland(bear);
    ASSERT_EQ(controllerOf(bear), players[0]->getPlayerId());

    bear->setFaceDown(true);
    recompute();
    EXPECT_TRUE(bear->getFaceDown());
    EXPECT_EQ(controllerOf(bear), players[0]->getPlayerId()) << "Garland keeps the face-down creature";
    EXPECT_FALSE(game->getControlEffects().isEmpty());

    // When the remembered player stops being the monarch, the face-down creature still returns to its owner.
    setMonarch(players[2], players[0]); // CR 724, #4680: the active player moves the monarch
    EXPECT_EQ(controllerOf(bear), players[1]->getPlayerId());
}

TEST_F(T8_4369Layer2ControlTest, FaceDownCreatureIsANamelessNonLegendaryTwoTwoForAffected)
{
    startGame(2);
    Server_Card *legend = put(players[1], "Test Legend");
    Server_Card *aura = put(players[0], "Test Nonlegendary Aura");
    ASSERT_NE(legend, nullptr);
    ASSERT_NE(aura, nullptr);
    ASSERT_EQ(attachCmd(players[0], aura, legend), Response::RespOk);
    EXPECT_EQ(controllerOf(legend), players[1]->getPlayerId()) << "a legendary creature doesn't match";

    legend->setFaceDown(true);
    recompute();
    EXPECT_TRUE(legend->getFaceDown());
    EXPECT_EQ(controllerOf(legend), players[0]->getPlayerId())
        << "the face-down creature is a nameless 2/2 nonlegendary creature";
    EXPECT_EQ(aura->getParentCard(), legend);
}

TEST_F(T8_4369Layer2ControlTest, UnreadableFaceDownAffectedLeavesControlAsItIsAndRecordsTheGap)
{
    startGame(2);
    Server_Card *flyer = put(players[1], "Test Flyer");
    Server_Card *aura = put(players[0], "Test Flying Aura");
    ASSERT_NE(flyer, nullptr);
    ASSERT_NE(aura, nullptr);
    ASSERT_EQ(attachCmd(players[0], aura, flyer), Response::RespOk);
    ASSERT_EQ(controllerOf(flyer), players[0]->getPlayerId());

    const int gapsBefore = game->gapRecorder().total();
    flyer->setFaceDown(true);
    recompute();
    EXPECT_EQ(controllerOf(flyer), players[0]->getPlayerId())
        << "with the keywords unreadable face down, control is left as it is";
    EXPECT_GT(game->gapRecorder().total(), gapsBefore);
    const int gapsAfterFirst = game->gapRecorder().total();
    recompute();
    recompute();
    EXPECT_EQ(game->gapRecorder().total(), gapsAfterFirst) << "the same situation records the gap only once";
    bool recorded = false;
    for (const gaplog::GapRecord &gap : game->gapRecorder().snapshot().gaps) {
        if (gap.code == QLatin1String("manual:control-facedown")) {
            recorded = true;
            EXPECT_EQ(gap.count, 1) << "recomputing while the situation lasts doesn't inflate the count";
        }
    }
    EXPECT_TRUE(recorded);
}

TEST_F(T8_4369Layer2ControlTest, ControlMagicOnBreezekeeperStaysOnItsControllerAcrossPhasing)
{
    if (!forgeLoaded) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGame(2);
    const int active = game->getActivePlayer();
    Server_Player *controller = players[active];
    Server_Player *owner = players[1 - active];
    Server_Card *breezekeeper = put(owner, "Breezekeeper");
    Server_Card *aura = put(controller, "Control Magic");
    ASSERT_NE(breezekeeper, nullptr);
    ASSERT_NE(aura, nullptr);
    ASSERT_EQ(attachCmd(controller, aura, breezekeeper), Response::RespOk);
    ASSERT_EQ(controllerOf(breezekeeper), controller->getPlayerId());
    ASSERT_EQ(controllerOf(aura), controller->getPlayerId());

    // The owner's untap step: the controller's Breezekeeper doesn't phase out.
    ASSERT_EQ(nextTurnOf(controller), Response::RespOk);
    EXPECT_FALSE(breezekeeper->getPhasedOut());
    EXPECT_EQ(controllerOf(breezekeeper), controller->getPlayerId());

    // The controller's untap step: both Breezekeeper (Phasing) and its Control Magic phase out, still on that side.
    ASSERT_EQ(nextTurnOf(owner), Response::RespOk);
    EXPECT_TRUE(breezekeeper->getPhasedOut());
    EXPECT_TRUE(aura->getPhasedOut());
    EXPECT_TRUE(aura->getPhasedOutIndirectly());
    EXPECT_EQ(controllerOf(breezekeeper), controller->getPlayerId());
    EXPECT_EQ(controllerOf(aura), controller->getPlayerId());
    ASSERT_EQ(game->getControlEffects().size(), 1);
    EXPECT_EQ(game->getControlEffects().first().kind, ControlEffect::Kind::StaticAura);
    EXPECT_EQ(game->getControlEffects().first().controllerId, controller->getPlayerId());
    EXPECT_EQ(game->getControlEffects().first().subject.data(), breezekeeper);

    // The owner's next untap step: still phased out, still on the same side.
    ASSERT_EQ(nextTurnOf(controller), Response::RespOk);
    EXPECT_TRUE(breezekeeper->getPhasedOut());
    EXPECT_EQ(controllerOf(breezekeeper), controller->getPlayerId());

    // The controller's next untap step: it phases back in under that controller.
    ASSERT_EQ(nextTurnOf(owner), Response::RespOk);
    EXPECT_FALSE(breezekeeper->getPhasedOut());
    EXPECT_FALSE(aura->getPhasedOut());
    EXPECT_EQ(controllerOf(breezekeeper), controller->getPlayerId());
    EXPECT_EQ(aura->getParentCard(), breezekeeper);
    EXPECT_FALSE(game->getControlEffects().isEmpty());
}

TEST_F(T8_4369Layer2ControlTest, ControlMagicPhasedOutAloneLetsTheCreatureReturnUntilItPhasesIn)
{
    if (!forgeLoaded) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGame(2);
    Server_Card *bear = put(players[1], "Test Bear");
    Server_Card *aura = put(players[0], "Control Magic");
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(aura, nullptr);
    ASSERT_EQ(attachCmd(players[0], aura, bear), Response::RespOk);
    ASSERT_EQ(controllerOf(bear), players[0]->getPlayerId());

    // Only the Aura phases out (e.g. Clever Concealment targeting Control Magic but not the creature). A phased-out
    // permanent is treated as though it doesn't exist (CR 702.26b), so control ends while the host stays.
    ASSERT_EQ(setPhasedOut(players[0], aura, true), Response::RespOk);
    ASSERT_TRUE(aura->getPhasedOut());
    ASSERT_FALSE(bear->getPhasedOut());
    EXPECT_EQ(controllerOf(bear), players[1]->getPlayerId())
        << "the owner gets the creature back while the Aura is out";
    EXPECT_EQ(aura->getParentCard(), bear);

    recompute();
    EXPECT_EQ(controllerOf(bear), players[1]->getPlayerId()) << "recomputing keeps the Aura's effect off the creature";

    // The Aura phases back in attached to the creature, so it takes control again.
    ASSERT_EQ(setPhasedOut(players[0], aura, false), Response::RespOk);
    ASSERT_FALSE(aura->getPhasedOut());
    EXPECT_EQ(controllerOf(bear), players[0]->getPlayerId());
    EXPECT_EQ(aura->getParentCard(), bear);
}

TEST_F(T8_4369Layer2ControlTest, BorrowedPhasedOutPermanentReturnsToOwnerWhenControllerConcedes)
{
    if (!forgeLoaded) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGame(3);
    Server_Card *breezekeeper = put(players[1], "Breezekeeper");
    Server_Card *aura = put(players[0], "Control Magic");
    ASSERT_NE(breezekeeper, nullptr);
    ASSERT_NE(aura, nullptr);
    ASSERT_EQ(attachCmd(players[0], aura, breezekeeper), Response::RespOk);
    ASSERT_EQ(controllerOf(breezekeeper), players[0]->getPlayerId());
    ASSERT_EQ(setPhasedOut(players[0], breezekeeper, true), Response::RespOk);
    ASSERT_TRUE(breezekeeper->getPhasedOut());
    ASSERT_TRUE(aura->getPhasedOutIndirectly());

    ASSERT_EQ(concede(players[0]), Response::RespOk);
    EXPECT_EQ(controllerOf(breezekeeper), players[1]->getPlayerId()) << "the borrowed permanent goes back to owner";
    EXPECT_TRUE(onTable(players[1], breezekeeper));
}

} // namespace
