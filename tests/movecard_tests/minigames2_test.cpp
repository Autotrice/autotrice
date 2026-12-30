/** @file minigames2_test.cpp
 *  @brief Tests for MINIGAMES-2 Clash and TwoPiles. Scripts are made up.
 *  @ingroup Tests
 */

#include "game/game_config.h"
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
#include <map>
#include <vector>

// Grouped test: `RNG_Abstract *rng` is defined once for the group (movecard_rng.cpp); flash-gate looks for this
// mention.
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
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"clash",
     "Name:Test Clash\nManaCost:B\nTypes:Sorcery\nA:SP$ Clash | WinSubAbility$ DBWin | OtherwiseSubAbility$ DBLose\n"
     "SVar:DBWin:DB$ GainLife | Defined$ You | LifeAmount$ 3\nSVar:DBLose:DB$ LoseLife | Defined$ You | LifeAmount$ "
     "2\n"},
    // Defined$ names the opponent; a form that names nobody is refused before the clash prompts.
    // A Draw earlier in the plan: the clash reveals the card the draw leaves on top, not the one it takes.
    {"drawclash",
     "Name:Test Draw Clash\nManaCost:B\nTypes:Sorcery\nA:SP$ Draw | Defined$ You | NumCards$ 2 | SubAbility$ DBClash\n"
     "SVar:DBClash:DB$ Clash | WinSubAbility$ DBWin | OtherwiseSubAbility$ DBLose\n"
     "SVar:DBWin:DB$ GainLife | Defined$ You | LifeAmount$ 3\nSVar:DBLose:DB$ LoseLife | Defined$ You | LifeAmount$ "
     "2\n"},
    {"scryclash",
     "Name:Test Scry Clash\nManaCost:B\nTypes:Sorcery\nA:SP$ Scry | ScryNum$ 1 | SubAbility$ DBClash\n"
     "SVar:DBClash:DB$ Clash | WinSubAbility$ DBWin\nSVar:DBWin:DB$ GainLife | Defined$ You | LifeAmount$ 3\n"},
    {"clashnobody",
     "Name:Test Clash Nobody\nManaCost:B\nTypes:Sorcery\nA:SP$ Clash | Defined$ Nobody | WinSubAbility$ DBWin\n"
     "SVar:DBWin:DB$ GainLife | Defined$ You | LifeAmount$ 3\n"},
    {"fof",
     "Name:Test Fof\nManaCost:B\nTypes:Instant\nA:SP$ PeekAndReveal | PeekAmount$ 3 | RememberRevealed$ True | NoPeek$ "
     "True | "
     "SubAbility$ DBTwoPiles\nSVar:DBTwoPiles:DB$ TwoPiles | Defined$ You | DefinedCards$ Remembered | Separator$ "
     "Opponent | "
     "ChosenPile$ DBHand | UnchosenPile$ DBGrave\nSVar:DBHand:DB$ ChangeZone | Defined$ Remembered | Origin$ Library | "
     "Destination$ Hand\nSVar:DBGrave:DB$ ChangeZone | Defined$ Remembered | Origin$ Library | Destination$ "
     "Graveyard\n"},
    {"fofface",
     "Name:Test Fof Face\nManaCost:B\nTypes:Instant\nA:SP$ PeekAndReveal | PeekAmount$ 3 | RememberRevealed$ True | "
     "NoPeek$ True | SubAbility$ DBTwoPiles\nSVar:DBTwoPiles:DB$ TwoPiles | Defined$ You | DefinedCards$ Remembered | "
     "Separator$ Opponent | FaceDown$ Bogus | ChosenPile$ DBHand\nSVar:DBHand:DB$ ChangeZone | Defined$ Remembered | "
     "Origin$ Library | Destination$ Hand\n"},
    // trigger:Clashed: Won$ True/False narrows a Mode$ Clashed watcher to the winner or the loser of the clash.
    {"clashwatcher",
     "Name:Test Clash Watcher\nManaCost:1\nTypes:Artifact\n"
     "T:Mode$ Clashed | ValidPlayer$ You | Won$ True | TriggerZones$ Battlefield | Execute$ TrigDraw | "
     "TriggerDescription$ win draw\nSVar:TrigDraw:DB$ Draw\n"
     "T:Mode$ Clashed | ValidPlayer$ You | Won$ False | TriggerZones$ Battlefield | Execute$ TrigLose | Secondary$ "
     "True | TriggerDescription$ loss life\nSVar:TrigLose:DB$ LoseLife | Defined$ You | LifeAmount$ 1\n"},
};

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
    for (const char *name : {"Test Clash", "Test Clash Nobody", "Test Fof", "Test Fof Face", "Test Clash Watcher",
                             "Test Draw Clash", "Test Scry Clash"}) {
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

class MiniTest : public ::testing::Test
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
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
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

    static QList<Server_Card *> offers(Server_Player *player)
    {
        QList<Server_Card *> result;
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                result.append(card);
            }
        }
        return result;
    }
};

#define CAST(spell, name, p)                                                                                           \
    Server_Card *spell = put(p, name, ZoneNames::STACK);                                                               \
    ASSERT_NE(spell, nullptr)

TEST_F(MiniTest, ClashWinnerRunsWinSubAbilityAndCardsGoWhereTheyAreSent)
{
    startGame();
    Server_Card *high = put(players[0], "Test Bear", ZoneNames::HAND);
    Server_Card *low = put(players[1], "Forest", ZoneNames::HAND);
    move(players[0], high, ZoneNames::HAND, ZoneNames::DECK);
    move(players[1], low, ZoneNames::HAND, ZoneNames::DECK);
    CAST(spell, "Test Clash", players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->responderId, players[0]->getPlayerId());
    GameEventStorage a1, a2;
    ASSERT_EQ(answer(players[0], game->getPendingResolve()->promptId, {1}, a1), Response::RespOk); // bottom
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->responderId, players[1]->getPlayerId());
    ASSERT_EQ(answer(players[1], game->getPendingResolve()->promptId, {0}, a2), Response::RespOk); // top
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(players[0]->getLifeTotal(), 43) << "higher mana value won";
    EXPECT_EQ(zone(players[0], ZoneNames::DECK)->getCards().last()->getId(), high->getId()) << "bottomed";
    EXPECT_EQ(zone(players[1], ZoneNames::DECK)->getCards().first()->getId(), low->getId()) << "kept on top";
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(players[0], undoEvents), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
    EXPECT_EQ(zone(players[0], ZoneNames::DECK)->getCards().first()->getId(), high->getId()) << "back on top";
}

TEST_F(MiniTest, ClashTieOrLossRunsOtherwiseSubAbility)
{
    startGame();
    Server_Card *a = put(players[0], "Forest", ZoneNames::HAND);
    Server_Card *b = put(players[1], "Forest", ZoneNames::HAND);
    move(players[0], a, ZoneNames::HAND, ZoneNames::DECK);
    move(players[1], b, ZoneNames::HAND, ZoneNames::DECK);
    CAST(spell, "Test Clash", players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    GameEventStorage a1, a2;
    ASSERT_EQ(answer(players[0], game->getPendingResolve()->promptId, {0}, a1), Response::RespOk);
    ASSERT_EQ(answer(players[1], game->getPendingResolve()->promptId, {0}, a2), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 38) << "equal mana values: the caster does not win";
}

TEST_F(MiniTest, ClashAfterPlannedDrawRevealsTheCardBelowTheDrawnOnes)
{
    startGame();
    // Cards are taken from the graveyard so one call never re-picks the card an earlier call just stacked.
    std::map<Server_Player *, std::vector<Server_Card *>> staged;
    auto want = [&](Server_Player *p, const QString &name) { staged[p].push_back(put(p, name, ZoneNames::GRAVE)); };
    auto topOf = [&](Server_Player *p, const QString &) {
        Server_Card *c = staged[p].front();
        staged[p].erase(staged[p].begin());
        move(p, c, ZoneNames::GRAVE, ZoneNames::DECK);
        return c;
    };
    want(players[0], "Test Bear");
    want(players[0], "Forest");
    want(players[0], "Forest");
    want(players[1], "Forest");
    // Library of player 0, top first: Forest, Forest, Bear. Reading the top would tie with the opponent's Forest.
    Server_Card *third = topOf(players[0], "Test Bear");
    topOf(players[0], "Forest");
    topOf(players[0], "Forest");
    topOf(players[1], "Forest");
    CAST(spell, "Test Draw Clash", players[0]);
    const int hand0 = handSize(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    GameEventStorage a1, a2;
    ASSERT_EQ(answer(players[0], game->getPendingResolve()->promptId, {0}, a1), Response::RespOk);
    ASSERT_EQ(answer(players[1], game->getPendingResolve()->promptId, {0}, a2), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 43) << "the third card (Bear) beat the opponent's Forest";
    EXPECT_EQ(handSize(players[0]), hand0 + 2);
    EXPECT_EQ(zone(players[0], ZoneNames::DECK)->getCards().first()->getId(), third->getId());
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(players[0], undoEvents), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
    EXPECT_EQ(handSize(players[0]), hand0);
}

TEST_F(MiniTest, ClashAfterPlannedDrawLosesWhenTheThirdCardIsLow)
{
    startGame();
    // Cards are taken from the graveyard so one call never re-picks the card an earlier call just stacked.
    std::map<Server_Player *, std::vector<Server_Card *>> staged;
    auto want = [&](Server_Player *p, const QString &name) { staged[p].push_back(put(p, name, ZoneNames::GRAVE)); };
    auto topOf = [&](Server_Player *p, const QString &) {
        Server_Card *c = staged[p].front();
        staged[p].erase(staged[p].begin());
        move(p, c, ZoneNames::GRAVE, ZoneNames::DECK);
        return c;
    };
    want(players[0], "Forest");
    want(players[0], "Test Bear");
    want(players[0], "Test Bear");
    want(players[1], "Forest");
    want(players[1], "Test Bear");
    // Top Bear would win against a Forest, but it is drawn; the third card is a Forest. The opponent's Bear is
    // on their top (their library is not offset), so a Forest cannot beat it.
    topOf(players[0], "Forest");
    topOf(players[0], "Test Bear");
    topOf(players[0], "Test Bear");
    topOf(players[1], "Forest");
    topOf(players[1], "Test Bear");
    CAST(spell, "Test Draw Clash", players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    GameEventStorage a1, a2;
    ASSERT_EQ(answer(players[0], game->getPendingResolve()->promptId, {0}, a1), Response::RespOk);
    ASSERT_EQ(answer(players[1], game->getPendingResolve()->promptId, {0}, a2), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 38) << "Forest (third) vs the opponent's top Bear";
}

TEST_F(MiniTest, ClashAfterPlannedDrawWithAShortLibraryStaysManual)
{
    startGame();
    CAST(spell, "Test Draw Clash", players[0]);
    Server_CardZone *deck = zone(players[0], ZoneNames::DECK);
    while (deck->getCards().size() > 2) {
        move(players[0], deck->getCards().first(), ZoneNames::DECK, ZoneNames::GRAVE);
    }
    GameEventStorage ges;
    resolve(players[0], spell, ges);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
}

TEST_F(MiniTest, ClashAfterScryStaysManual)
{
    startGame();
    CAST(spell, "Test Scry Clash", players[0]);
    GameEventStorage ges;
    resolve(players[0], spell, ges);
    for (int i = 0; i < 3 && game->getPendingResolve(); ++i) {
        GameEventStorage a;
        answer(players[game->getPendingResolve()->responderId == players[0]->getPlayerId() ? 0 : 1],
               game->getPendingResolve()->promptId, {0}, a);
    }
    EXPECT_EQ(players[0]->getLifeTotal(), 40) << "no clash ran";
}

TEST_F(MiniTest, UnsupportedClashAndTwoPilesShapesStayManual)
{
    startGame();
    for (const char *name : {"Test Clash Nobody", "Test Fof Face"}) {
        CAST(spell, name, players[0]);
        GameEventStorage ges;
        resolve(players[0], spell, ges);
        EXPECT_FALSE(requestOf(ges).has_prompt()) << name << " must not prompt";
        EXPECT_EQ(game->getPendingResolve(), nullptr) << name;
        EXPECT_EQ(players[0]->getLifeTotal(), 40) << name;
    }
}

TEST_F(MiniTest, TwoPilesOpponentSeparatesCasterChoosesAndEachPileGoesWhereScripted)
{
    startGame();
    CAST(spell, "Test Fof", players[0]);
    const QList<Server_Card *> top = zone(players[0], ZoneNames::DECK)->getCards().mid(0, 3);
    const int hand0 = handSize(players[0]);
    const int grave0 = zone(players[0], ZoneNames::GRAVE)->getCards().size();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->responderId, players[1]->getPlayerId()) << "the opponent separates";
    GameEventStorage a1, a2;
    ASSERT_EQ(answer(players[1], game->getPendingResolve()->promptId, {0}, a1),
              Response::RespOk); // pile 1 = first card
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->responderId, players[0]->getPlayerId()) << "the caster chooses";
    EXPECT_EQ(handSize(players[0]), hand0) << "nothing moves before the choice";
    ASSERT_EQ(answer(players[0], game->getPendingResolve()->promptId, {1}, a2), Response::RespOk); // pile 2 = other two
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(handSize(players[0]), hand0 + 2) << "the chosen pile (two cards) went to the hand";
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), grave0 + 2) << "the other pile and the spell";
    // Library moves are undoable now: the undo puts the piles back.
    GameEventStorage undoEvents;
    EXPECT_EQ(undoResolve(players[0], undoEvents), Response::RespOk);
    EXPECT_EQ(handSize(players[0]), hand0);
}

TEST_F(MiniTest, ClashedTriggerOffersWinAndLossSubAbilitiesToEachClasher)
{
    startGame();
    put(players[0], "Test Clash Watcher", ZoneNames::TABLE);
    put(players[1], "Test Clash Watcher", ZoneNames::TABLE);
    Server_Card *high = put(players[0], "Test Bear", ZoneNames::HAND);
    Server_Card *low = put(players[1], "Forest", ZoneNames::HAND);
    move(players[0], high, ZoneNames::HAND, ZoneNames::DECK);
    move(players[1], low, ZoneNames::HAND, ZoneNames::DECK);
    CAST(spell, "Test Clash", players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    GameEventStorage a1, a2;
    ASSERT_EQ(answer(players[0], game->getPendingResolve()->promptId, {1}, a1), Response::RespOk); // bottom
    game->offerZoneBatches(a1); // what processGameCommand does after every PROMPT_RESPONSE
    ASSERT_EQ(answer(players[1], game->getPendingResolve()->promptId, {0}, a2), Response::RespOk); // top
    game->offerZoneBatches(a2);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(offers(players[0]).size(), 1) << "the winner's Won$ True trigger fires";
    EXPECT_EQ(offers(players[1]).size(), 1) << "the loser's Won$ False trigger fires";
}

TEST_F(MiniTest, AutomationOffAsksNothing)
{
    startGame(false, false);
    CAST(spell, "Test Clash", players[0]);
    GameEventStorage ges;
    resolve(players[0], spell, ges);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_FALSE(requestOf(ges).has_prompt());
}

} // namespace
