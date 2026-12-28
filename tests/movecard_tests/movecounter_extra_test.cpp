/** @file movecounter_extra_test.cpp
 *  @brief W23-4 MoveCounter extras: TargetUnique$, RememberAmount$, omitted CounterNum$=1, Source$ Self with Defined$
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
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/commands.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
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
    {"unique_pair", "Name:Test Unique Pair\nManaCost:U\nTypes:Sorcery\n"
                    "A:SP$ MoveCounter | ValidTgts$ Creature | TargetMin$ 2 | TargetMax$ 2 | TargetUnique$ True | "
                    "CounterType$ P1P1\n"},
    {"unique_chain", "Name:Test Unique Chain\nManaCost:U\nTypes:Sorcery\n"
                     "A:SP$ Untap | ValidTgts$ Creature | SubAbility$ DBMove\n"
                     "SVar:DBMove:DB$ MoveCounter | Source$ ParentTarget | ValidTgts$ Creature | "
                     "TargetUnique$ True | CounterType$ P1P1\n"},
    {"remember_move", "Name:Test Remember Move\nManaCost:2\nTypes:Artifact Creature Construct\nPT:1/1\n"
                      "A:AB$ MoveCounter | Cost$ 0 | Source$ Self | ValidTgts$ Creature.Other | CounterType$ P1P1 | "
                      "CounterNum$ Any | RememberAmount$ True | SubAbility$ DBDraw\n"
                      "SVar:DBDraw:DB$ Draw | Defined$ You | NumCards$ X\n"
                      "SVar:X:Remembered$Amount\n"},
    {"beacon", "Name:Test Counter Beacon\nManaCost:3\nTypes:Artifact Creature Golem\nPT:2/2\n"
               "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Creature.Other | "
               "TriggerZones$ Battlefield | Execute$ TrigMove\n"
               "SVar:TrigMove:DB$ MoveCounter | Source$ Self | Defined$ TriggeredCardLKICopy | CounterType$ Any\n"},
    {"aura", "Name:Test Counter Aura\nManaCost:1 W\nTypes:Enchantment Aura\n"
             "K:Enchant:Creature\n"
             "A:AB$ MoveCounter | Cost$ 0 | Source$ Self | Defined$ Enchanted | CounterType$ P1P1\n"},
    {"targeted_move", "Name:Test Targeted Receiver\nManaCost:2\nTypes:Artifact\n"
                      "A:AB$ Pump | Cost$ 0 | ValidTgts$ Creature | NumAtt$ 1 | SubAbility$ DBMove\n"
                      "SVar:DBMove:DB$ MoveCounter | Source$ Self | Defined$ Targeted | CounterType$ P1P1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const auto &script : kScripts) {
        const QString name = QString::fromLatin1(script[1]).section('\n', 0, 0).mid(5);
        if (name != QLatin1String("Test Bear")) {
            deck.addCard(name, "main");
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class MovecounterExtraTest : public ::testing::Test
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

    static void setCounter(Server_Player *controller, Server_Card *card, const char *type, int value)
    {
        Command_SetCardCounter cmd;
        cmd.set_zone(ZoneNames::TABLE);
        cmd.set_card_id(card->getId());
        cmd.set_counter_type(type);
        cmd.set_counter_value(value);
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(controller->cmdSetCardCounter(cmd, rc, ges), Response::RespOk);
    }

    static int countOf(const Server_Card *card, const char *type)
    {
        return card->getCounter(card->counterIdForType(QString::fromLatin1(type)));
    }

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *from, const Server_Card *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(from->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(from->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(target->getZone()->getName().toStdString());
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    static Server_Card *activate(Server_Player *player, Server_Card *card, int index)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(card->getId());
        cmd.set_ability_index(index);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->cmdActivateAbility(cmd, rc, ges), Response::RespOk);
        return zone(player, ZoneNames::STACK)->getCards().last();
    }

    static Server_Card *enter(Server_Player *player, const QString &name)
    {
        Server_Card *card = put(player, name, ZoneNames::HAND);
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(ZoneNames::HAND);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        cmd->set_x(0);
        cmd->set_y(0);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
        return zone(player, ZoneNames::TABLE)->getCard(card->getId());
    }

    static Response::ResponseCode
    answerAmounts(Server_Player *player, unsigned promptId, std::initializer_list<int> amounts, GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(promptId);
        for (int amount : amounts) {
            cmd.add_amount(amount);
        }
        ResponseContainer rc(0);
        return player->cmdPromptResponse(cmd, rc, ges);
    }

    static Response::ResponseCode answerOptions(Server_Player *player,
                                                unsigned promptId,
                                                std::initializer_list<unsigned> options,
                                                GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(promptId);
        for (unsigned opt : options) {
            cmd.add_option(opt);
        }
        ResponseContainer rc(0);
        return player->cmdPromptResponse(cmd, rc, ges);
    }

    unsigned pendingId() const
    {
        return game->getPendingResolve() ? game->getPendingResolve()->promptId : 0;
    }
};

TEST_F(MovecounterExtraTest, TargetUniqueTwoTargetsAndParentTarget)
{
    startGame();
    Server_Card *giver = put(players[0], "Test Bear");
    Server_Card *receiver = put(players[0], "Test Bear");
    setCounter(players[0], giver, "P1P1", 2);

    Server_Card *pair = put(players[0], "Test Unique Pair", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], pair, giver), Response::RespOk);
    ASSERT_EQ(arrow(players[0], pair, receiver), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], pair, ges), Response::RespOk);
    EXPECT_EQ(countOf(giver, "P1P1"), 1);
    EXPECT_EQ(countOf(receiver, "P1P1"), 1);
    ASSERT_EQ(undoResolve(players[0], ges), Response::RespOk);
    EXPECT_EQ(countOf(giver, "P1P1"), 2);
    EXPECT_EQ(countOf(receiver, "P1P1"), 0);

    // ParentTarget with TargetUnique$ True: same target twice is refused; distinct targets move 1 counter.
    Server_Card *chainSame = put(players[0], "Test Unique Chain", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], chainSame, giver), Response::RespOk);
    const Response::ResponseCode second = arrow(players[0], chainSame, giver);
    const Response::ResponseCode resolved = resolve(players[0], chainSame, ges);
    EXPECT_TRUE(second != Response::RespOk || resolved != Response::RespOk);
    EXPECT_EQ(countOf(giver, "P1P1"), 2);

    giver->setTapped(true);
    Server_Card *chain = put(players[0], "Test Unique Chain", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], chain, giver), Response::RespOk);
    ASSERT_EQ(arrow(players[0], chain, receiver), Response::RespOk);
    ASSERT_EQ(resolve(players[0], chain, ges), Response::RespOk);
    EXPECT_FALSE(giver->getTapped());
    EXPECT_EQ(countOf(giver, "P1P1"), 1);
    EXPECT_EQ(countOf(receiver, "P1P1"), 1);
    ASSERT_EQ(undoResolve(players[0], ges), Response::RespOk);
    EXPECT_TRUE(giver->getTapped());
    EXPECT_EQ(countOf(giver, "P1P1"), 2);
    EXPECT_EQ(countOf(receiver, "P1P1"), 0);
}

TEST_F(MovecounterExtraTest, RememberAmountFeedsLaterDrawAndUndoes)
{
    startGame();
    Server_Card *mover = put(players[0], "Test Remember Move");
    Server_Card *bear = put(players[0], "Test Bear");
    setCounter(players[0], mover, "P1P1", 3);
    const int handBefore = zone(players[0], ZoneNames::HAND)->getCards().size();

    Server_Card *ability = activate(players[0], mover, 0);
    ASSERT_EQ(arrow(players[0], ability, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], ability, ges), Response::RespOk);
    ASSERT_NE(pendingId(), 0u);
    ASSERT_EQ(answerAmounts(players[0], pendingId(), {2}, ges), Response::RespOk);
    EXPECT_EQ(countOf(mover, "P1P1"), 1);
    EXPECT_EQ(countOf(bear, "P1P1"), 2);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), handBefore + 2);

    ASSERT_EQ(undoResolve(players[0], ges), Response::RespOk);
    EXPECT_EQ(countOf(mover, "P1P1"), 3);
    EXPECT_EQ(countOf(bear, "P1P1"), 0);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), handBefore);
}

TEST_F(MovecounterExtraTest, SourceSelfDefinedTriggeredCardLkiCopyOmittedNum)
{
    startGame();
    Server_Card *beacon = put(players[0], "Test Counter Beacon");
    setCounter(players[0], beacon, "P1P1", 2);
    setCounter(players[0], beacon, "CHARGE", 1);

    Server_Card *bear = enter(players[0], "Test Bear");
    ASSERT_NE(bear, nullptr);
    ASSERT_FALSE(zone(players[0], ZoneNames::STACK)->getCards().isEmpty());
    Server_Card *offer = zone(players[0], ZoneNames::STACK)->getCards().last();

    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offer, ges), Response::RespOk);
    ASSERT_NE(pendingId(), 0u);
    ASSERT_EQ(answerOptions(players[0], pendingId(), {0}, ges), Response::RespOk); // +1/+1 sorts before charge
    EXPECT_EQ(countOf(beacon, "P1P1"), 1);
    EXPECT_EQ(countOf(beacon, "CHARGE"), 1);
    EXPECT_EQ(countOf(bear, "P1P1"), 1);

    ASSERT_EQ(undoResolve(players[0], ges), Response::RespOk);
    EXPECT_EQ(countOf(beacon, "P1P1"), 2);
    EXPECT_EQ(countOf(bear, "P1P1"), 0);
}

TEST_F(MovecounterExtraTest, SourceSelfDefinedEnchantedAndTargeted)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *aura = put(players[0], "Test Counter Aura");
    aura->setParentCard(bear);
    setCounter(players[0], aura, "P1P1", 2);

    Server_Card *auraAb = activate(players[0], aura, 0);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], auraAb, ges), Response::RespOk);
    EXPECT_EQ(countOf(aura, "P1P1"), 1);
    EXPECT_EQ(countOf(bear, "P1P1"), 1);
    ASSERT_EQ(undoResolve(players[0], ges), Response::RespOk);
    EXPECT_EQ(countOf(aura, "P1P1"), 2);
    EXPECT_EQ(countOf(bear, "P1P1"), 0);

    Server_Card *rod = put(players[0], "Test Targeted Receiver");
    setCounter(players[0], rod, "P1P1", 1);
    Server_Card *rodAb = activate(players[0], rod, 0);
    ASSERT_EQ(arrow(players[0], rodAb, bear), Response::RespOk);
    ASSERT_EQ(resolve(players[0], rodAb, ges), Response::RespOk);
    EXPECT_EQ(countOf(rod, "P1P1"), 0);
    EXPECT_EQ(countOf(bear, "P1P1"), 1);
    ASSERT_EQ(undoResolve(players[0], ges), Response::RespOk);
    EXPECT_EQ(countOf(rod, "P1P1"), 1);
    EXPECT_EQ(countOf(bear, "P1P1"), 0);
}

TEST_F(MovecounterExtraTest, ManualWhenAutomateCardEffectsOff)
{
    startGame(false, false);
    Server_Card *giver = put(players[0], "Test Bear");
    Server_Card *receiver = put(players[0], "Test Bear");
    setCounter(players[0], giver, "P1P1", 2);

    Server_Card *pair = put(players[0], "Test Unique Pair", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], pair, giver), Response::RespOk);
    ASSERT_EQ(arrow(players[0], pair, receiver), Response::RespOk);
    GameEventStorage ges;
    EXPECT_NE(resolve(players[0], pair, ges), Response::RespOk);
    EXPECT_EQ(countOf(giver, "P1P1"), 2);
    EXPECT_EQ(countOf(receiver, "P1P1"), 0);
}

} // namespace
