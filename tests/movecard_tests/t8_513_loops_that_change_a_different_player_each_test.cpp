/** @file t8_513_loops_that_change_a_different_player_each_test.cpp
 *  @brief T8-513: a RepeatEach over players whose body discards and/or sacrifices changes a different player each
 *         pass. The second pass must not be refused because the first pass changed another player's hand or board.
 *         Scripts are made-up cards in Forge syntax.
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
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is referenced by the server_remote library; a standalone test defines it itself.
RNG_Abstract *rng = nullptr;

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

// The bodies are the real cards' shapes, written on made-up cards:
// - Fraying Omnipotence / Pox Plague: each player loses life, discards, then sacrifices.
// - Legate Lanius / Zodiark: each player sacrifices a share of their own creatures.
// - Vona's Hunger: one gated sacrifice, then the same effect repeated per opponent.
const char *kScripts[][2] = {
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"fraying", "Name:Test Fraying\nManaCost:B\nTypes:Sorcery\n"
                "A:SP$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBLoseLife\n"
                "SVar:DBLoseLife:DB$ LoseLife | LifeAmount$ A | Defined$ Player.IsRemembered | SubAbility$ DBDiscard\n"
                "SVar:DBDiscard:DB$ Discard | NumCards$ C | Defined$ Player.IsRemembered | Mode$ TgtChoose | "
                "SubAbility$ DBCreature\n"
                "SVar:DBCreature:DB$ Sacrifice | SacValid$ Creature | Amount$ E | Defined$ Player.IsRemembered\n"
                "SVar:A:PlayerCountRemembered$LifeTotal/HalfUp\n"
                "SVar:C:PlayerCountRemembered$CardsInHand/HalfUp\n"
                "SVar:E:PlayerCountRemembered$Valid Creature.RememberedPlayerCtrl/HalfUp\n"},
    {"share", "Name:Test Share\nManaCost:B\nTypes:Sorcery\n"
              "A:SP$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBSac\n"
              "SVar:DBSac:DB$ Sacrifice | Amount$ Y | SacValid$ Creature | Defined$ Remembered\n"
              "SVar:Y:Count$Valid Creature.RememberedPlayerCtrl/HalfUp\n"},
    {"vona", "Name:Test Vona\nManaCost:B\nTypes:Sorcery\n"
             "A:SP$ Sacrifice | SacValid$ Creature | Defined$ Player.Opponent | ConditionCheckSVar$ X | "
             "ConditionSVarCompare$ EQ0 | SubAbility$ DBRepeat\n"
             "SVar:DBRepeat:DB$ RepeatEach | RepeatPlayers$ Opponent | ConditionCheckSVar$ X | ConditionSVarCompare$ "
             "EQ1 | RepeatSubAbility$ DBSac\n"
             "SVar:DBSac:DB$ Sacrifice | Amount$ Y | SacValid$ Creature | Defined$ Remembered\n"
             "SVar:X:Count$Blessing.1.0\n"
             "SVar:Y:Count$Valid Creature.RememberedPlayerCtrl/HalfUp\n"},
    // Vona's Hunger as printed: Ascend, so ten permanents make the blessing as the spell resolves.
    {"ascvona",
     "Name:Test Ascvona\nManaCost:B\nTypes:Sorcery\nK:Ascend\n"
     "A:SP$ Sacrifice | SacValid$ Creature | Defined$ Player.Opponent | ConditionCheckSVar$ X | "
     "ConditionSVarCompare$ EQ0 | SubAbility$ DBRepeat\n"
     "SVar:DBRepeat:DB$ RepeatEach | RepeatPlayers$ Opponent | ConditionCheckSVar$ X | ConditionSVarCompare$ "
     "EQ1 | RepeatSubAbility$ DBSac\n"
     "SVar:DBSac:DB$ LoseLife | LifeAmount$ 5 | Defined$ Player.IsRemembered\n"
     "SVar:X:Count$Blessing.1.0\n"},
    // #2451: a count of the player's creatures, then a sacrifice of a fixed size.
    {"toll", "Name:Test Toll\nManaCost:B\nTypes:Sorcery\n"
             "A:SP$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBLose\n"
             "SVar:DBLose:DB$ LoseLife | LifeAmount$ X | Defined$ Player.IsRemembered | SubAbility$ DBSac\n"
             "SVar:DBSac:DB$ Sacrifice | SacValid$ Creature | Defined$ Player.IsRemembered\n"
             "SVar:X:Count$Valid Creature.RememberedPlayerCtrl\n"},
    // #2451, Pox's end: the same player sacrifices twice in one pass.
    {"twice", "Name:Test Twice\nManaCost:B\nTypes:Sorcery\n"
              "A:SP$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBCreature\n"
              "SVar:DBCreature:DB$ Sacrifice | SacValid$ Creature | Defined$ Player.IsRemembered | "
              "SubAbility$ DBLand\n"
              "SVar:DBLand:DB$ Sacrifice | SacValid$ Land | Defined$ Player.IsRemembered\n"},
    // A discard-only loop: each player discards half of their hand, rounded up.
    {"purge", "Name:Test Purge\nManaCost:B\nTypes:Sorcery\n"
              "A:SP$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBDiscard\n"
              "SVar:DBDiscard:DB$ Discard | NumCards$ C | Defined$ Player.IsRemembered | Mode$ TgtChoose\n"
              "SVar:C:PlayerCountRemembered$CardsInHand/HalfUp\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Fraying", "Test Share", "Test Vona", "Test Ascvona", "Test Toll", "Test Twice", "Test Purge"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 8; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 40; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T8_513LoopsTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[4];
    QuietUserInterface *uis[4] = {};
    Server_Game *game = nullptr;
    Server_Player *players[4] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        for (int i = 0; i < 4; ++i) {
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

    void startGame(bool automate = true, int seats = 3)
    {
        GameConfig config{.creatorInfo = users[0],
                          .gameId = 1,
                          .description = QString(),
                          .password = QString(),
                          .maxPlayers = seats,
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
        for (int i = 0; i < seats; ++i) {
            game->addPlayer(uis[i], rc, GameRoleInfo{}, false);
        }
        const auto all = game->getPlayers();
        for (int i = 0; i < seats; ++i) {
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

    /// Leaves exactly @p size cards in @p player's hand, moving extras into their library and filling from it.
    static void setHand(Server_Player *player, int size)
    {
        Server_CardZone *hand = zone(player, ZoneNames::HAND);
        while (hand->getCards().size() > size) {
            CardToMove cardToMove;
            cardToMove.set_card_id(hand->getCards().first()->getId());
            GameEventStorage ges;
            ASSERT_EQ(player->moveCard(ges, hand, {&cardToMove}, zone(player, ZoneNames::DECK), 0, 0),
                      Response::RespOk);
        }
        while (hand->getCards().size() < size) {
            CardToMove cardToMove;
            cardToMove.set_card_id(0); // a hidden zone names a card by its index
            GameEventStorage ges;
            ASSERT_EQ(player->moveCard(ges, zone(player, ZoneNames::DECK), {&cardToMove}, hand, 0, 0),
                      Response::RespOk);
        }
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

    static int count(Server_Player *player, const char *zoneName)
    {
        return zone(player, zoneName)->getCards().size();
    }

    static int named(Server_Player *player, const char *zoneName, const QString &name)
    {
        int n = 0;
        for (const Server_Card *card : zone(player, zoneName)->getCards()) {
            n += card->getName() == name;
        }
        return n;
    }

    /// Puts @p name on the first player's stack and resolves it.
    Response::ResponseCode cast(const QString &name)
    {
        Server_Card *spell = put(players[0], name, ZoneNames::STACK);
        GameEventStorage ges;
        return resolve(players[0], spell, ges);
    }

    /// Answers the open question, which @p player must be asked, with its first option.
    void chooseFirst(int player)
    {
        const PendingResolve *pending = game->getPendingResolve();
        ASSERT_NE(pending, nullptr) << "player " << player << " is not asked";
        ASSERT_EQ(pending->spec.responderId, players[player]->getPlayerId());
        Command_PromptResponse cmd;
        cmd.set_prompt_id(pending->promptId);
        cmd.add_option(0);
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(players[player]->cmdPromptResponse(cmd, rc, ges), Response::RespOk);
    }
};

// Fraying's shape: pass 1 discards and sacrifices; pass 2 asks the same of a different player. Before T8-513 the
// second pass was refused because pass 1 had changed another player's hand/board.
TEST_F(T8_513LoopsTest, DiscardThenSacrificeRunsForEveryPlayer)
{
    startGame();
    for (int i = 0; i < 3; ++i) {
        put(players[i], "Test Bear");
        setHand(players[i], 1); // half up (1) discards nothing extra and asks nothing
    }
    ASSERT_EQ(cast("Test Fraying"), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr) << "nothing is left for the players to answer";
    for (int i = 0; i < 3; ++i) {
        EXPECT_EQ(players[i]->getLifeTotal(), 20) << "player " << i;
        EXPECT_EQ(count(players[i], ZoneNames::HAND), 0) << "player " << i;
        EXPECT_EQ(count(players[i], ZoneNames::TABLE), 0) << "player " << i;
    }
}

// Legate Lanius / Zodiark's shape: a sacrifice-only loop. Its second pass was refused after the first pass
// sacrificed another player's creature.
TEST_F(T8_513LoopsTest, SacrificeShareRunsForEveryPlayer)
{
    startGame();
    for (int i = 0; i < 3; ++i) {
        put(players[i], "Test Bear");
    }
    ASSERT_EQ(cast("Test Share"), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    for (int i = 0; i < 3; ++i) {
        EXPECT_EQ(count(players[i], ZoneNames::TABLE), 0) << "player " << i;
        EXPECT_EQ(named(players[i], ZoneNames::GRAVE, "Test Bear"), 1) << "player " << i;
    }
}

// A pass player with no creature to sacrifice still gets their pass: the loop goes on to the next player.
TEST_F(T8_513LoopsTest, APassPlayerWithNothingToSacrificeDoesNotStopTheLoop)
{
    startGame();
    put(players[0], "Test Bear");
    put(players[1], "Test Bear");
    ASSERT_EQ(cast("Test Share"), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE), 0);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE), 0);
}

// Four players, the third has nothing: the players before and after them still sacrifice.
TEST_F(T8_513LoopsTest, WithFourPlayersOneWithNothingDoesNotStopTheOthers)
{
    startGame(true, 4);
    for (const int i : {0, 1, 3}) {
        put(players[i], "Test Bear");
    }
    ASSERT_EQ(cast("Test Share"), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    for (int i = 0; i < 4; ++i) {
        EXPECT_EQ(count(players[i], ZoneNames::TABLE), 0) << "player " << i;
        EXPECT_EQ(named(players[i], ZoneNames::GRAVE, "Test Bear"), i == 2 ? 0 : 1) << "player " << i;
    }
    EXPECT_EQ(named(players[0], ZoneNames::STACK, "Test Share"), 0) << "the spell has resolved";
}

// The same with cards in hand.
TEST_F(T8_513LoopsTest, WithFourPlayersOneWithAnEmptyHandDoesNotStopTheOthers)
{
    startGame(true, 4);
    Server_Card *spell = put(players[0], "Test Purge", ZoneNames::STACK);
    for (int i = 0; i < 4; ++i) {
        setHand(players[i], i == 2 ? 0 : 1);
    }
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    for (int i = 0; i < 4; ++i) {
        EXPECT_EQ(count(players[i], ZoneNames::HAND), 0) << "player " << i;
    }
    EXPECT_EQ(named(players[0], ZoneNames::STACK, "Test Purge"), 0) << "the spell has resolved";
}

// CR 101.4: every player chooses in turn order, then the creatures are sacrificed at the same time.
TEST_F(T8_513LoopsTest, NothingIsSacrificedUntilEveryPlayerHasChosen)
{
    startGame();
    for (int i = 0; i < 3; ++i) {
        put(players[i], "Test Bear");
        put(players[i], "Test Bear");
    }
    ASSERT_EQ(cast("Test Share"), Response::RespOk);
    for (int asked = 0; asked < 3; ++asked) {
        for (int i = 0; i < 3; ++i) {
            EXPECT_EQ(count(players[i], ZoneNames::TABLE), 2) << "player " << i << " before answer " << asked;
        }
        ASSERT_NO_FATAL_FAILURE(chooseFirst(asked));
    }
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    for (int i = 0; i < 3; ++i) {
        EXPECT_EQ(count(players[i], ZoneNames::TABLE), 1) << "player " << i;
    }
}

// Vona without the city's blessing: the first sacrifice runs once per opponent and the loop is gated off.
TEST_F(T8_513LoopsTest, VonaWithoutBlessingSacrificesOneCreaturePerOpponent)
{
    startGame();
    for (int i = 0; i < 3; ++i) {
        put(players[i], "Test Bear");
    }
    ASSERT_EQ(cast("Test Vona"), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE), 1) << "the caster keeps their creature";
    EXPECT_EQ(count(players[1], ZoneNames::TABLE), 0);
    EXPECT_EQ(count(players[2], ZoneNames::TABLE), 0);
}

// Vona with the blessing: the first sacrifice is gated off and the loop sacrifices each opponent's share.
TEST_F(T8_513LoopsTest, VonaWithBlessingSacrificesEachOpponentsShare)
{
    startGame();
    GameEventStorage bless;
    game->setCitysBlessing(players[0]->getPlayerId(), true, bless);
    for (int i = 0; i < 3; ++i) {
        put(players[i], "Test Bear");
    }
    ASSERT_EQ(cast("Test Vona"), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE), 1);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE), 0);
    EXPECT_EQ(count(players[2], ZoneNames::TABLE), 0);
}

// Ascend on resolution: ten permanents give the blessing before the gates are read, so the one-creature sacrifice is
// gated off and the per-opponent loop runs instead (each opponent loses life and keeps their creature).
TEST_F(T8_513LoopsTest, VonaAscendingOnResolutionTakesTheLoop)
{
    startGame();
    for (int i = 0; i < 10; ++i) {
        put(players[0], "Forest");
    }
    put(players[1], "Test Bear");
    put(players[2], "Test Bear");
    ASSERT_FALSE(game->hasCitysBlessing(players[0]->getPlayerId()));
    ASSERT_EQ(cast("Test Ascvona"), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    for (int i = 1; i < 3; ++i) {
        EXPECT_EQ(count(players[i], ZoneNames::TABLE), 1) << "player " << i;
        EXPECT_EQ(players[i]->getLifeTotal(), 35) << "player " << i;
    }
}

// #2451: losing life leaves the board alone, so the sacrifice after the count still runs for every player.
TEST_F(T8_513LoopsTest, ASacrificeAfterALifeLossCountRunsForEveryPlayer)
{
    startGame();
    for (int i = 0; i < 3; ++i) {
        put(players[i], "Test Bear");
    }
    ASSERT_EQ(cast("Test Toll"), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    for (int i = 0; i < 3; ++i) {
        EXPECT_EQ(players[i]->getLifeTotal(), 39) << "player " << i;
        EXPECT_EQ(count(players[i], ZoneNames::TABLE), 0) << "player " << i;
    }
}

// #2451: the second sacrifice can't be asked, so the card is called manual up front and resolving it changes nothing.
TEST_F(T8_513LoopsTest, ASecondSacrificeByTheSamePlayerIsManualAndChangesNothing)
{
    startGame();
    for (int i = 0; i < 3; ++i) {
        put(players[i], "Test Bear");
        put(players[i], "Forest");
    }
    const rules::CardScriptLibrary::Lookup found = server.library.find("Test Twice");
    ASSERT_NE(found.script, nullptr);
    const rules::FaceSupport report = rules::checkSupport(found.script->faces.first());
    ASSERT_EQ(report.abilities.size(), 1);
    EXPECT_FALSE(report.abilities.first().reasons.isEmpty());
    EXPECT_NE(cast("Test Twice"), Response::RespOk);
    for (int i = 0; i < 3; ++i) {
        EXPECT_EQ(count(players[i], ZoneNames::TABLE), 2) << "player " << i;
    }
}

// Undo takes the whole loop back as one unit.
TEST_F(T8_513LoopsTest, UndoBringsEveryPassBack)
{
    startGame();
    for (int i = 0; i < 3; ++i) {
        put(players[i], "Test Bear");
        setHand(players[i], 1);
    }
    Server_Card *spell = put(players[0], "Test Fraying", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_EQ(undoResolve(players[0], ges), Response::RespOk);
    for (int i = 0; i < 3; ++i) {
        EXPECT_EQ(players[i]->getLifeTotal(), 40) << "player " << i;
        EXPECT_EQ(count(players[i], ZoneNames::HAND), 1) << "player " << i;
        EXPECT_EQ(count(players[i], ZoneNames::TABLE), 1) << "player " << i;
    }
}

} // namespace
