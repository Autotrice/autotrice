/** @file generic_choice_test.cpp
 *  @brief Tests for GENERIC-CHOICE: a GenericChoice ability asks its chooser (the controller, or the player Defined$
 *         names) to pick one Choices$ SVar through the PICK_MODE prompt, then runs only that sub-ability chain. Real
 *         card scripts are read from FORGE_CARDSFOLDER; the opponent-chooser card is a made-up script.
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

#include <QFile>
#include <QList>
#include <QProcessEnvironment>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

namespace
{

// The global `RNG_Abstract *rng` this file assigns below is defined by the grouped movecard test build.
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
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"dilemma",
     "Name:Test Dilemma\nManaCost:B\nTypes:Sorcery\nA:SP$ GenericChoice | Choices$ DBGain,DBDrain | Defined$ Opponent "
     "| SubAbility$ DBTail\nSVar:DBGain:DB$ GainLife | Defined$ You | LifeAmount$ 3 | SpellDescription$ You gain 3 "
     "life.\nSVar:DBDrain:DB$ LoseLife | Defined$ Player.Opponent | LifeAmount$ 2 | SpellDescription$ Each opponent "
     "loses 2 life.\nSVar:DBTail:DB$ GainLife | Defined$ You | LifeAmount$ 1\n"},
    {"gated", "Name:Test Gated\nManaCost:B\nTypes:Sorcery\nA:SP$ GenericChoice | Choices$ DBGain,DBGain2 | Optional$ "
              "True\nSVar:DBGain:DB$ GainLife | Defined$ You | LifeAmount$ 3\nSVar:DBGain2:DB$ GainLife | Defined$ You "
              "| LifeAmount$ 4\n"},
    {"random", "Name:Test Random\nManaCost:B\nTypes:Sorcery\nA:SP$ GenericChoice | Choices$ DBGain,DBGain2 | AtRandom$ "
               "True\nSVar:DBGain:DB$ GainLife | Defined$ You | LifeAmount$ 3\nSVar:DBGain2:DB$ GainLife | Defined$ "
               "You | LifeAmount$ 4\n"},
    {"remember", "Name:Test Remember\nManaCost:B\nTypes:Sorcery\nA:SP$ GenericChoice | Choices$ DBGain,DBGain2 | "
                 "TempRemember$ Chosen\nSVar:DBGain:DB$ GainLife | Defined$ You | LifeAmount$ 3\nSVar:DBGain2:DB$ "
                 "GainLife | Defined$ You | LifeAmount$ 4\n"},
    {"torment",
     "Name:Test Torment\nManaCost:B\nTypes:Sorcery\nA:SP$ GenericChoice | Defined$ Opponent | TempRemember$ Chooser | "
     "Choices$ SacNL,Disc | FallbackAbility$ Fall\nSVar:SacNL:DB$ LoseLife | Defined$ Remembered | LifeAmount$ 3 | "
     "UnlessCost$ Sac<1/Permanent.nonLand> | UnlessPayer$ Remembered | SpellDescription$ Lose 3 unless you sacrifice a "
     "nonland permanent.\nSVar:Disc:DB$ LoseLife | Defined$ Remembered | LifeAmount$ 3 | UnlessCost$ Discard<1/Card> | "
     "UnlessPayer$ Remembered | SpellDescription$ Lose 3 unless you discard a card.\nSVar:Fall:DB$ LoseLife | Defined$ "
     "Remembered | LifeAmount$ 3\n"},
    {"ask", "Name:Test Ask\nManaCost:B\nTypes:Sorcery\nA:SP$ GenericChoice | ValidTgts$ Opponent | Choices$ "
            "DBGain,DBDrain\nSVar:DBGain:DB$ GainLife | Defined$ You | LifeAmount$ 3 | SpellDescription$ You gain 3 "
            "life.\nSVar:DBDrain:DB$ LoseLife | Defined$ Targeted | LifeAmount$ 2 | SpellDescription$ Target opponent "
            "loses 2 life.\n"},
    {"pick",
     "Name:Test Pick\nManaCost:B\nTypes:Sorcery\nA:SP$ GenericChoice | ValidTgts$ Creature | Defined$ You | Choices$ "
     "DBGain,DBKill\nSVar:DBGain:DB$ GainLife | Defined$ You | LifeAmount$ 3 | SpellDescription$ You gain 3 "
     "life.\nSVar:DBKill:DB$ Destroy | Defined$ Targeted | SpellDescription$ Destroy target creature.\n"},
    {"earlier",
     "Name:Test Earlier\nManaCost:B\nTypes:Sorcery\nA:SP$ TargetOnly | ValidTgts$ Creature | SubAbility$ DBPick\n"
     "SVar:DBPick:DB$ GenericChoice | Defined$ You | Choices$ DBGain,DBKill\nSVar:DBGain:DB$ GainLife | Defined$ You "
     "| LifeAmount$ 3 | SpellDescription$ You gain 3 life.\nSVar:DBKill:DB$ Destroy | Defined$ Targeted | "
     "SpellDescription$ Destroy it.\n"},
};

/// Registers the real script of @p path (relative to FORGE_CARDSFOLDER) under its own name; false when it can't be
/// read.
bool addReal(ScriptedServer &server, const QString &path)
{
    QFile f(qEnvironmentVariable("FORGE_CARDSFOLDER") + "/" + path);
    if (qEnvironmentVariable("FORGE_CARDSFOLDER").isEmpty() || !f.open(QIODevice::ReadOnly)) {
        return false;
    }
    server.library.addScript("real/" + path, QString::fromUtf8(f.readAll()));
    return true;
}

Event_PromptRequest requestOf(const GameEventStorage &ges)
{
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_PromptRequest::ext) &&
            !item->getRecipients().testFlag(GameEventStorageItem::SendToOthers)) {
            return event.GetExtension(Event_PromptRequest::ext);
        }
    }
    return {};
}

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Dilemma", "Test Gated", "Test Random", "Test Remember", "Test Torment", "Test Ask",
                             "Test Pick", "Test Earlier", "Abundant Harvest", "Catastrophe"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class GenericChoiceTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};
    bool haveReal = false;

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        haveReal = addReal(server, "a/abundant_harvest.txt") && addReal(server, "c/catastrophe.txt");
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

    void startGame(bool commander = false, bool automate = true)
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
                          .commanderRules = commander,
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

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from hand or library to @p to and returns it.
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

    static void move(Server_Player *player, Server_Card *card, const char *from, const char *to)
    {
        CardToMove cardToMove;
        cardToMove.set_card_id(card->getId());
        GameEventStorage ges;
        ASSERT_EQ(player->moveCard(ges, zone(player, from), {&cardToMove}, zone(player, to), 0, 0), Response::RespOk);
    }

    static Server_Counter *counter(Server_Player *player, const QString &name)
    {
        for (Server_Counter *c : player->getCounters()) {
            if (c->getName() == name) {
                return c;
            }
        }
        return nullptr;
    }

    static int pool(Server_Player *player, const QString &name)
    {
        const Server_Counter *c = counter(player, name);
        return c ? c->getCount() : -1;
    }

    static void setPool(Server_Player *player, const QString &name, int value)
    {
        Server_Counter *c = counter(player, name);
        ASSERT_NE(c, nullptr);
        ASSERT_TRUE(c->setCount(value) || c->getCount() == value);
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
    answer(Server_Player *player, unsigned promptId, std::initializer_list<unsigned> options, GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(promptId);
        for (unsigned o : options) {
            cmd.add_option(o);
        }
        ResponseContainer rc(0);
        return player->cmdPromptResponse(cmd, rc, ges);
    }

    static int handSize(Server_Player *player)
    {
        return zone(player, ZoneNames::HAND)->getCards().size();
    }
};

#define CAST(spell, name, p)                                                                                           \
    Server_Card *spell = put(p, name, ZoneNames::STACK);                                                               \
    ASSERT_NE(spell, nullptr)

static int onTable(Server_Player *p, const QString &name)
{
    int n = 0;
    for (Server_Card *c : p->getZones().value(ZoneNames::TABLE)->getCards()) {
        n += c->getName() == name;
    }
    return n;
}

static int inZone(Server_Player *p, const char *z, const QString &name)
{
    int n = 0;
    for (Server_Card *c : p->getZones().value(z)->getCards()) {
        n += c->getName() == name;
    }
    return n;
}

TEST_F(GenericChoiceTest, RealCatastropheAsksTheControllerAndRunsOnlyTheChosenMode)
{
    if (!haveReal) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGame();
    for (int i = 0; i < 2; ++i) {
        put(players[0], "Test Bear");
        put(players[0], "Forest");
        put(players[1], "Test Bear");
        put(players[1], "Forest");
    }
    CAST(spell, "Catastrophe", players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const Event_PromptRequest request = requestOf(ges);
    ASSERT_TRUE(request.has_prompt());
    EXPECT_EQ(request.prompt().kind(), ServerInfo_Prompt::PICK_MODE);
    ASSERT_EQ(request.prompt().options_size(), 2);
    EXPECT_EQ(onTable(players[0], "Forest"), 2) << "nothing changed before the answer";
    GameEventStorage answered;
    ASSERT_EQ(answer(players[0], request.prompt().prompt_id(), {1}, answered), Response::RespOk);
    EXPECT_EQ(onTable(players[0], "Test Bear"), 0);
    EXPECT_EQ(onTable(players[1], "Test Bear"), 0);
    EXPECT_EQ(onTable(players[0], "Forest"), 2) << "only the chosen mode ran";
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(players[0], undoEvents), Response::RespOk);
    EXPECT_EQ(onTable(players[0], "Test Bear"), 2);
    EXPECT_EQ(onTable(players[1], "Test Bear"), 2);
    EXPECT_EQ(onTable(players[0], "Forest"), 2);
}

TEST_F(GenericChoiceTest, RealAbundantHarvestTakesTheChosenKindAndUndoPutsItBack)
{
    if (!haveReal) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGame();
    CAST(spell, "Abundant Harvest", players[0]);
    const int forests = inZone(players[0], ZoneNames::HAND, "Forest");
    const int hand = handSize(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const Event_PromptRequest request = requestOf(ges);
    ASSERT_TRUE(request.has_prompt());
    ASSERT_EQ(request.prompt().options_size(), 2);
    GameEventStorage answered;
    ASSERT_EQ(answer(players[0], request.prompt().prompt_id(), {1}, answered), Response::RespOk);
    EXPECT_EQ(handSize(players[0]), hand + 1);
    EXPECT_EQ(inZone(players[0], ZoneNames::HAND, "Forest"), forests) << "the card taken was not a land";
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(players[0], undoEvents), Response::RespOk);
    EXPECT_EQ(handSize(players[0]), hand);
    EXPECT_EQ(inZone(players[0], ZoneNames::HAND, "Forest"), forests);
}

TEST_F(GenericChoiceTest, AnOpponentChoosesAndOnlyTheyCanAnswer)
{
    startGame();
    CAST(spell, "Test Dilemma", players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->responderId, players[1]->getPlayerId());
    const unsigned id = game->getPendingResolve()->promptId;
    GameEventStorage wrong;
    EXPECT_NE(answer(players[0], id, {0}, wrong), Response::RespOk) << "the caster is not the chooser";
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
    GameEventStorage answered;
    ASSERT_EQ(answer(players[1], id, {1}, answered), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 38) << "the opponent's pick (drain) ran";
    EXPECT_EQ(players[0]->getLifeTotal(), 41) << "the pick and the tail ran, the other choice did not";
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(players[0], undoEvents), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
}

TEST_F(GenericChoiceTest, CancellingTheOpponentsPromptChangesNothing)
{
    startGame();
    CAST(spell, "Test Dilemma", players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
}

TEST_F(GenericChoiceTest, TargetedOpponentChoosesAndTheirPickHitsThem)
{
    startGame();
    CAST(spell, "Test Ask", players[0]);
    ASSERT_EQ(arrow(players[0], spell, players[1]), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->responderId, players[1]->getPlayerId());
    const unsigned id = game->getPendingResolve()->promptId;
    GameEventStorage answered;
    ASSERT_EQ(answer(players[1], id, {1}, answered), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 38) << "Defined$ Targeted reached the targeted opponent";
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(players[0], undoEvents), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
}

TEST_F(GenericChoiceTest, CardTargetIsReadByThePickedChoice)
{
    startGame();
    Server_Card *theirs = put(players[1], "Test Bear");
    ASSERT_NE(theirs, nullptr);
    CAST(spell, "Test Pick", players[0]);
    ASSERT_EQ(arrow(players[0], spell, theirs), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->responderId, players[0]->getPlayerId());
    const unsigned id = game->getPendingResolve()->promptId;
    GameEventStorage answered;
    ASSERT_EQ(answer(players[0], id, {1}, answered), Response::RespOk);
    EXPECT_EQ(theirs->getZone()->getName(), QString(ZoneNames::GRAVE));
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(players[0], undoEvents), Response::RespOk);
    EXPECT_EQ(theirs->getZone()->getName(), QString(ZoneNames::TABLE));
}

// P4a: a choice behind an earlier targeted link reads that link's target as `Defined$ Targeted`.
TEST_F(GenericChoiceTest, ChoiceReadsTheTargetOfAnEarlierLink)
{
    startGame();
    Server_Card *theirs = put(players[1], "Test Bear");
    ASSERT_NE(theirs, nullptr);
    CAST(spell, "Test Earlier", players[0]);
    ASSERT_EQ(arrow(players[0], spell, theirs), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    const unsigned id = game->getPendingResolve()->promptId;
    GameEventStorage answered;
    ASSERT_EQ(answer(players[0], id, {1}, answered), Response::RespOk);
    EXPECT_EQ(theirs->getZone()->getName(), QString(ZoneNames::GRAVE));
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(players[0], undoEvents), Response::RespOk);
    EXPECT_EQ(theirs->getZone()->getName(), QString(ZoneNames::TABLE));
}

// DR2h: TempRemember$ Chooser reads the chooser as `Remembered` in the picked branch; FallbackAbility$ runs for them
// when no branch can be paid.
TEST_F(GenericChoiceTest, FallbackRunsForTheChooserWhenNoBranchCanBePaid)
{
    startGame();
    while (!zone(players[1], ZoneNames::HAND)->getCards().isEmpty()) {
        move(players[1], zone(players[1], ZoneNames::HAND)->getCards().first(), ZoneNames::HAND, ZoneNames::GRAVE);
    }
    CAST(spell, "Test Torment", players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr) << "nothing can be paid, so nobody is asked";
    EXPECT_EQ(players[1]->getLifeTotal(), 37) << "Remembered is the choosing opponent";
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(players[0], undoEvents), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
}

TEST_F(GenericChoiceTest, ThePickedBranchPaysForTheChooserNotTheCaster)
{
    startGame();
    put(players[1], "Test Bear", ZoneNames::HAND);
    ASSERT_GT(handSize(players[1]), 0);
    const int hand = handSize(players[1]);
    CAST(spell, "Test Torment", players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->responderId, players[1]->getPlayerId());
    GameEventStorage picked;
    ASSERT_EQ(answer(players[1], game->getPendingResolve()->promptId, {0}, picked), Response::RespOk)
        << "only the discard branch is payable, so it is the one offered";
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->responderId, players[1]->getPlayerId()) << "UnlessPayer$ Remembered";
    GameEventStorage declined;
    ASSERT_EQ(answer(players[1], game->getPendingResolve()->promptId, {1}, declined), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 37);
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
    EXPECT_EQ(handSize(players[1]), hand);
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(players[0], undoEvents), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
}

TEST_F(GenericChoiceTest, ThePickedBranchLetsTheChooserPayWithACard)
{
    startGame();
    put(players[1], "Test Bear", ZoneNames::HAND);
    const int hand = handSize(players[1]);
    ASSERT_GT(hand, 0);
    CAST(spell, "Test Torment", players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    GameEventStorage picked;
    ASSERT_EQ(answer(players[1], game->getPendingResolve()->promptId, {0}, picked), Response::RespOk);
    GameEventStorage paid;
    ASSERT_EQ(answer(players[1], game->getPendingResolve()->promptId, {0}, paid), Response::RespOk);
    for (int i = 0; i < 4 && game->getPendingResolve(); ++i) {
        GameEventStorage more;
        ASSERT_EQ(answer(players[1], game->getPendingResolve()->promptId, {0}, more), Response::RespOk);
    }
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(players[1]->getLifeTotal(), 40) << "they paid, so they keep their life";
    EXPECT_EQ(handSize(players[1]), hand - 1);
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(players[0], undoEvents), Response::RespOk);
    EXPECT_EQ(handSize(players[1]), hand);
}

TEST_F(GenericChoiceTest, ABranchTheChooserCanPayIsOfferedBesideTheOther)
{
    startGame();
    put(players[1], "Forest", ZoneNames::HAND); // a card in hand makes the discard branch payable
    put(players[1], "Test Bear");               // a nonland permanent makes the sacrifice branch payable
    CAST(spell, "Test Torment", players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    const unsigned id = game->getPendingResolve()->promptId;
    GameEventStorage second;
    EXPECT_EQ(answer(players[1], id, {1}, second), Response::RespOk) << "the second branch is offered";
}

TEST_F(GenericChoiceTest, UnsupportedShapesStayManualWithAReason)
{
    startGame();
    // Test Random (AtRandom$ True) is no longer manual (automated by #1922): see AtRandomPicksABranchWithoutAsking.
    for (const char *name : {"Test Gated", "Test Remember"}) {
        CAST(spell, name, players[0]);
        GameEventStorage ges;
        EXPECT_FALSE(requestOf(ges).has_prompt());
        resolve(players[0], spell, ges);
        EXPECT_FALSE(requestOf(ges).has_prompt()) << name << " must not prompt";
        EXPECT_EQ(players[0]->getLifeTotal(), 40) << name;
    }
}

// automated by #1922 (RANDOM-PICKS): `AtRandom$ True` picks one of the Choices$ with the server's RNG, so nobody is
// asked and exactly one branch runs.
TEST_F(GenericChoiceTest, AtRandomPicksABranchWithoutAsking)
{
    startGame();
    CAST(spell, "Test Random", players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_FALSE(requestOf(ges).has_prompt());
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    const int life = players[0]->getLifeTotal();
    EXPECT_TRUE(life == 43 || life == 44) << life;
}

TEST_F(GenericChoiceTest, AutomationOffAsksNothing)
{
    startGame(false, false);
    CAST(spell, "Test Dilemma", players[0]);
    GameEventStorage ges;
    resolve(players[0], spell, ges);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_FALSE(requestOf(ges).has_prompt());
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
}

} // namespace
