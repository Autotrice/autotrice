/** @file t8_175_noted_players_resolve_test.cpp
 *  @brief t8-175: Bookkeeping NoteCardsFor$ / ClearNotedCardsFor$ resolve as steps (undoable, nothing changes on a
 * refused resolve). Uses made-up scripts only.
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
#include <iostream>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/commands.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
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

const char *kScripts[][2] = {
    // Notes the opponents under "Foes", then reads the note in the same chain.
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"noter",
     "Name:Test Noter\nManaCost:1 B\nTypes:Sorcery\n"
     "A:SP$ Bookkeeping | Defined$ Player.Opponent | NoteCards$ Self | NoteCardsFor$ Foes | SubAbility$ DBLose\n"
     "SVar:DBLose:DB$ LoseLife | Defined$ Player.NotedForFoes | LifeAmount$ 1\n"},
    {"clearer", "Name:Test Clearer\nManaCost:1 B\nTypes:Sorcery\n"
                "A:SP$ Bookkeeping | ClearNotedCardsFor$ Foes\n"},
    // Notes, then a later link that can't run is skipped: the note is still a step undo can take back.
    {"refuser", "Name:Test Refuser\nManaCost:1 B\nTypes:Sorcery\n"
                "A:SP$ Bookkeeping | Defined$ Player.Opponent | NoteCards$ Self | NoteCardsFor$ Foes | "
                "SubAbility$ DBBad\n"
                "SVar:DBBad:DB$ Bookkeeping | Defined$ TriggeredPlayer | NoteCards$ Self | NoteCardsFor$ Other\n"},
    // Two links note the same name, and a third clears it: undo has to take back all three steps.
    {"twice", "Name:Test Twice\nManaCost:1 B\nTypes:Sorcery\n"
              "A:SP$ Bookkeeping | Defined$ Player.Opponent | NoteCards$ Self | NoteCardsFor$ Foes | SubAbility$ DBMe\n"
              "SVar:DBMe:DB$ Bookkeeping | Defined$ You | NoteCards$ Self | NoteCardsFor$ Foes | SubAbility$ DBClear\n"
              "SVar:DBClear:DB$ Bookkeeping | ClearNotedCardsFor$ Foes | SubAbility$ DBAgain\n"
              "SVar:DBAgain:DB$ Bookkeeping | Defined$ Player.Opponent | NoteCards$ Self | NoteCardsFor$ Foes\n"},
    // The noted players narrowed by the form's base: Opponent.NotedForEveryone keeps the caster out.
    {"base_reader", "Name:Test Base Reader\nManaCost:1 B\nTypes:Sorcery\n"
                    "A:SP$ Bookkeeping | Defined$ Player | NoteCards$ Self | NoteCardsFor$ Everyone | "
                    "SubAbility$ DBLose\n"
                    "SVar:DBLose:DB$ LoseLife | Defined$ Opponent.NotedForEveryone | LifeAmount$ 1\n"},
    // t8-977: each opponent picks Fame or Fortune (noting themselves), then the loop runs for the Fortune ones.
    {"fortune_loop", "Name:Test Fortune Loop\nManaCost:1 B\nTypes:Sorcery\n"
                     "A:SP$ GenericChoice | Defined$ Opponent | TempRemember$ Chooser | Choices$ DBFame,DBFortune | "
                     "SubAbility$ DBLoop\n"
                     "SVar:DBFame:DB$ Bookkeeping | Defined$ Remembered | NoteCards$ Self | NoteCardsFor$ Fame | "
                     "SpellDescription$ Fame\n"
                     "SVar:DBFortune:DB$ Bookkeeping | Defined$ Remembered | NoteCards$ Self | NoteCardsFor$ Fortune | "
                     "SpellDescription$ Fortune\n"
                     "SVar:DBLoop:DB$ RepeatEach | RepeatPlayers$ Player.NotedForFortune | RepeatSubAbility$ DBLose | "
                     "ClearRememberedBeforeLoop$ True | SubAbility$ DBGain\n"
                     "SVar:DBLose:DB$ LoseLife | Defined$ Player.IsRemembered | LifeAmount$ 2\n"
                     "SVar:DBGain:DB$ GainLife | Defined$ You | LifeAmount$ 1\n"},
    // t8-978: Master of Ceremonies' chain as a spell: each opponent picks money, friends or secrets; each loop
    // pass remembers {pass player, caster} and the Token / Draw act on every remembered player.
    {"ceremony",
     "Name:Test Ceremony\nManaCost:1 B\nTypes:Sorcery\n"
     "A:SP$ GenericChoice | Defined$ Opponent | TempRemember$ Chooser | Choices$ Money,Friends,Secrets | "
     "ShowChoice$ ExceptSelf | SubAbility$ DBMoney\n"
     "SVar:Money:DB$ Bookkeeping | Defined$ Remembered | NoteCards$ Self | NoteCardsFor$ Money | "
     "SpellDescription$ Money\n"
     "SVar:Friends:DB$ Bookkeeping | Defined$ Remembered | NoteCards$ Self | NoteCardsFor$ Friends | "
     "SpellDescription$ Friends\n"
     "SVar:Secrets:DB$ Bookkeeping | Defined$ Remembered | NoteCards$ Self | NoteCardsFor$ Secrets | "
     "SpellDescription$ Secrets\n"
     "SVar:DBMoney:DB$ RepeatEach | RepeatPlayers$ Player.NotedForMoney | RepeatSubAbility$ DBMoneyNote | "
     "SubAbility$ DBFriends | ClearRememberedBeforeLoop$ True\n"
     "SVar:DBMoneyNote:DB$ Bookkeeping | RememberObjects$ You | SubAbility$ DBTreasure\n"
     "SVar:DBTreasure:DB$ Token | TokenOwner$ Remembered | TokenScript$ c_a_treasure_sac\n"
     "SVar:DBFriends:DB$ RepeatEach | RepeatPlayers$ Player.NotedForFriends | RepeatSubAbility$ DBFriendsNote | "
     "SubAbility$ DBSecrets | ClearRememberedBeforeLoop$ True\n"
     "SVar:DBFriendsNote:DB$ Bookkeeping | RememberObjects$ You | SubAbility$ DBToken\n"
     "SVar:DBToken:DB$ Token | TokenOwner$ Remembered | TokenScript$ gw_1_1_citizen\n"
     "SVar:DBSecrets:DB$ RepeatEach | RepeatPlayers$ Player.NotedForSecrets | RepeatSubAbility$ DBSecretsNote | "
     "SubAbility$ DBCleanup | ClearRememberedBeforeLoop$ True\n"
     "SVar:DBSecretsNote:DB$ Bookkeeping | RememberObjects$ You | SubAbility$ DBDraw\n"
     "SVar:DBDraw:DB$ Draw | Defined$ Remembered\n"
     "SVar:DBCleanup:DB$ Bookkeeping | Defined$ Player | ClearNotedCardsFor$ Money,Friends,Secrets\n"},
    // t8-978: the same passes with no one having picked a name.
    {"ceremony_none",
     "Name:Test Ceremony Nobody\nManaCost:1 B\nTypes:Sorcery\n"
     "A:SP$ RepeatEach | RepeatPlayers$ Player.NotedForMoney | RepeatSubAbility$ DBMoneyNote | "
     "SubAbility$ DBSecrets | ClearRememberedBeforeLoop$ True\n"
     "SVar:DBMoneyNote:DB$ Bookkeeping | RememberObjects$ You | SubAbility$ DBTreasure\n"
     "SVar:DBTreasure:DB$ Token | TokenOwner$ Remembered | TokenScript$ c_a_treasure_sac\n"
     "SVar:DBSecrets:DB$ RepeatEach | RepeatPlayers$ Player.NotedForSecrets | RepeatSubAbility$ DBSecretsNote | "
     "SubAbility$ DBCleanup | ClearRememberedBeforeLoop$ True\n"
     "SVar:DBSecretsNote:DB$ Bookkeeping | RememberObjects$ You | SubAbility$ DBDraw\n"
     "SVar:DBDraw:DB$ Draw | Defined$ Remembered\n"
     "SVar:DBCleanup:DB$ Bookkeeping | Defined$ Player | ClearNotedCardsFor$ Money,Friends,Secrets\n"},
    // t8-980: Imposing Grandeur's shape.
    {"grandeur",
     "Name:Test Grandeur\nManaCost:3 R\nTypes:Sorcery\n"
     "A:SP$ GenericChoice | TempRemember$ Chooser | Defined$ Player | Choices$ Discard,No | "
     "SubAbility$ DBGrandWheel\n"
     "SVar:Discard:DB$ Bookkeeping | Defined$ Remembered | NoteCards$ Self | NoteCardsFor$ Discard | "
     "SpellDescription$ Discard your hand\n"
     "SVar:No:DB$ Bookkeeping | Defined$ Remembered | NoteCards$ Self | NoteCardsFor$ Keep | SpellDescription$ No\n"
     "SVar:DBGrandWheel:DB$ RepeatEach | RepeatPlayers$ Player.NotedForDiscard | "
     "RepeatSubAbility$ DBWheelDiscard | SubAbility$ DBClearNotes\n"
     "SVar:DBWheelDiscard:DB$ Discard | Mode$ Hand | Defined$ Player.IsRemembered | "
     "SubAbility$ DBWheelDraw\n"
     "SVar:DBWheelDraw:DB$ Draw | NumCards$ X | Defined$ Player.IsRemembered\n"
     "SVar:DBClearNotes:DB$ Bookkeeping | ClearNotedCardsFor$ Discard\n"
     "SVar:X:Count$ValidBattlefield,Command Card.IsCommander+RememberedPlayerOwn$GreatestCardManaCost\n"},
    // t8-979: Seize the Spotlight's script, verbatim.
    {"seize",
     "Name:Test Seize\nManaCost:2 R\nTypes:Sorcery\n"
     "A:SP$ GenericChoice | Defined$ Opponent | Choices$ Fame,Fortune | TempRemember$ Chooser | ShowChoice$ True | "
     "SubAbility$ DBFame | SpellDescription$ Each opponent chooses fame or fortune.\n"
     "SVar:Fame:DB$ Pump | Defined$ Remembered | NoteCards$ Self | NoteCardsFor$ Fame | SpellDescription$ Fame\n"
     "SVar:Fortune:DB$ Pump | Defined$ Remembered | NoteCards$ Self | NoteCardsFor$ Fortune | "
     "SpellDescription$ Fortune\n"
     "SVar:DBFame:DB$ RepeatEach | RepeatPlayers$ Player.NotedForFame | RepeatSubAbility$ GainControl | "
     "SubAbility$ DBFortune | ClearRememberedBeforeLoop$ True\n"
     "SVar:GainControl:DB$ GainControl | Choices$ Creature.RememberedPlayerCtrl | LoseControl$ EOT | Untap$ True | "
     "AddKWs$ Haste\n"
     "SVar:DBFortune:DB$ RepeatEach | RepeatPlayers$ Player.NotedForFortune | RepeatSubAbility$ DBDraw | "
     "ClearRememberedBeforeLoop$ True\n"
     "SVar:DBDraw:DB$ Draw | SubAbility$ DBTreasure\n"
     "SVar:DBTreasure:DB$ Token | TokenScript$ c_a_treasure_sac\n"},
    {"titan", "Name:Test Titan\nManaCost:3 R R\nTypes:Creature Giant\nPT:5/5\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Noter", "Test Clearer", "Test Base Reader", "Test Refuser", "Test Twice",
                             "Test Fortune Loop", "Test Ceremony", "Test Ceremony Nobody", "Test Grandeur",
                             "Test Seize"}) {
        for (int i = 0; i < 3; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 3; ++i) {
        deck.addCard("Test Titan", "main");
    }
    for (int i = 0; i < 27; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class NotedPlayersResolveTest : public ::testing::Test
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
        server.library.addTokenScript("c_a_treasure_sac",
                                      "Name:Treasure Token\nManaCost:no cost\nTypes:Artifact Treasure\nOracle:\n");
        server.library.addTokenScript("gw_1_1_citizen", "Name:Citizen Token\nManaCost:no cost\nColors:green,white\n"
                                                        "Types:Creature Citizen\nPT:1/1\nOracle:\n");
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

    static Response::ResponseCode
    answer(Server_Player *player, unsigned promptId, unsigned option, GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(promptId);
        cmd.add_option(option);
        ResponseContainer rc(0);
        return player->cmdPromptResponse(cmd, rc, ges);
    }

    /// Resolves the Fortune Loop spell; each opponent in turn answers with its option (0 Fame, 1 Fortune).
    void castFortuneLoop(unsigned pick1, unsigned pick2)
    {
        Server_Card *spell = put(players[0], "Test Fortune Loop", ZoneNames::STACK);
        ASSERT_NE(spell, nullptr);
        GameEventStorage ges;
        ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
        for (const auto &[who, pick] : {std::pair{players[1], pick1}, std::pair{players[2], pick2}}) {
            ASSERT_NE(game->getPendingResolve(), nullptr);
            ASSERT_EQ(game->getPendingResolve()->responderId, who->getPlayerId());
            GameEventStorage picked;
            ASSERT_EQ(answer(who, game->getPendingResolve()->promptId, pick, picked), Response::RespOk);
        }
    }

    /// Resolves Test Ceremony; each opponent answers with its option (0 Money, 1 Friends, 2 Secrets).
    void castCeremony(unsigned pick1, unsigned pick2)
    {
        Server_Card *spell = put(players[0], "Test Ceremony", ZoneNames::STACK);
        ASSERT_NE(spell, nullptr);
        GameEventStorage ges;
        ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
        for (const auto &[who, pick] : {std::pair{players[1], pick1}, std::pair{players[2], pick2}}) {
            ASSERT_NE(game->getPendingResolve(), nullptr);
            ASSERT_EQ(game->getPendingResolve()->responderId, who->getPlayerId());
            GameEventStorage picked;
            ASSERT_EQ(answer(who, game->getPendingResolve()->promptId, pick, picked), Response::RespOk);
        }
    }

    static int countNamed(Server_Player *player, const QString &name)
    {
        int n = 0;
        for (Server_Card *c : zone(player, ZoneNames::TABLE)->getCards()) {
            n += c->getName().contains(name) ? 1 : 0;
        }
        return n;
    }

    QSet<int> noted(const QString &name) const
    {
        return game->notedPlayers(name);
    }
};

} // namespace

TEST_F(NotedPlayersResolveTest, NoteStepRecordsTheOpponentsLaterLinkReadsThemAndUndoForgets)
{
    startGame();
    const int life1 = players[1]->getLifeTotal();
    const int life0 = players[0]->getLifeTotal();
    Server_Card *spell = put(players[0], "Test Noter", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(noted("Foes"), (QSet<int>{players[1]->getPlayerId(), players[2]->getPlayerId()}));
    EXPECT_EQ(players[1]->getLifeTotal(), life1 - 1) << "the same chain reads the players it noted";
    EXPECT_EQ(players[0]->getLifeTotal(), life0);

    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_TRUE(noted("Foes").isEmpty()) << "undo restores the notes";
}

TEST_F(NotedPlayersResolveTest, ClearStepDropsTheNameAndUndoBringsItBack)
{
    startGame();
    game->notePlayer("Foes", players[1]->getPlayerId());
    Server_Card *spell = put(players[0], "Test Clearer", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_TRUE(noted("Foes").isEmpty());
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_EQ(noted("Foes"), QSet<int>{players[1]->getPlayerId()});
}

TEST_F(NotedPlayersResolveTest, NotedForHonoursTheBase)
{
    startGame();
    const auto lifeOf = [&](int i) { return players[i]->getLifeTotal(); };
    const int before[3] = {lifeOf(0), lifeOf(1), lifeOf(2)};
    Server_Card *spell = put(players[0], "Test Base Reader", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(lifeOf(0), before[0]) << "Opponent.NotedFor leaves the caster out although the caster is noted";
    EXPECT_EQ(lifeOf(1), before[1] - 1);
    EXPECT_EQ(lifeOf(2), before[2] - 1);
}

TEST_F(NotedPlayersResolveTest, ANoteBeforeASkippedLinkIsAStepUndoTakesBack)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Refuser", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_TRUE(noted("Other").isEmpty()) << "the skipped link notes nobody";
    EXPECT_FALSE(noted("Foes").isEmpty());
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_TRUE(noted("Foes").isEmpty()) << "the note was a step: undo restores the game's notes";
}

TEST_F(NotedPlayersResolveTest, UndoTakesBackSeveralStepsOfOneNameInOneResolve)
{
    startGame();
    game->notePlayer("Foes", players[0]->getPlayerId());
    Server_Card *spell = put(players[0], "Test Twice", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(noted("Foes"), (QSet<int>{players[1]->getPlayerId(), players[2]->getPlayerId()}));
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_EQ(noted("Foes"), QSet<int>{players[0]->getPlayerId()}) << "undo restores the set from before the resolve";
}

TEST_F(NotedPlayersResolveTest, ALoopOverTheFortuneNotedPlayersRunsOnePassForTheFortuneChooser)
{
    startGame();
    const int life1 = players[1]->getLifeTotal();
    const int life2 = players[2]->getLifeTotal();
    const int life0 = players[0]->getLifeTotal();
    castFortuneLoop(1, 0);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(players[1]->getLifeTotal(), life1 - 2) << "the Fortune chooser got the one pass";
    EXPECT_EQ(players[2]->getLifeTotal(), life2) << "the Fame chooser is not in the loop";
    EXPECT_EQ(players[0]->getLifeTotal(), life0 + 1) << "the loop's SubAbility runs after the passes";
    EXPECT_EQ(noted("Fortune"), QSet<int>{players[1]->getPlayerId()});
    EXPECT_EQ(noted("Fame"), QSet<int>{players[2]->getPlayerId()});

    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_TRUE(noted("Fortune").isEmpty()) << "undo restores the notes";
    EXPECT_TRUE(noted("Fame").isEmpty());
    EXPECT_EQ(players[1]->getLifeTotal(), life1);
    EXPECT_EQ(players[0]->getLifeTotal(), life0);
}

TEST_F(NotedPlayersResolveTest, BothChoosersFortuneRunsAPassForEachInTurnOrder)
{
    startGame();
    const int life1 = players[1]->getLifeTotal();
    const int life2 = players[2]->getLifeTotal();
    castFortuneLoop(1, 1);
    EXPECT_EQ(players[1]->getLifeTotal(), life1 - 2);
    EXPECT_EQ(players[2]->getLifeTotal(), life2 - 2);
}

TEST_F(NotedPlayersResolveTest, NoOneNotedMeansNoPassAndTheSubAbilityStillRuns)
{
    startGame();
    const int life1 = players[1]->getLifeTotal();
    const int life2 = players[2]->getLifeTotal();
    const int life0 = players[0]->getLifeTotal();
    castFortuneLoop(0, 0);
    EXPECT_EQ(players[1]->getLifeTotal(), life1);
    EXPECT_EQ(players[2]->getLifeTotal(), life2);
    EXPECT_EQ(players[0]->getLifeTotal(), life0 + 1);
}

TEST_F(NotedPlayersResolveTest, CeremonyMoneyAndFriendsGiveTheCasterAndEachPickerTheirToken)
{
    startGame();
    castCeremony(0, 1);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(countNamed(players[0], "Treasure"), 1);
    EXPECT_EQ(countNamed(players[0], "Citizen"), 1);
    EXPECT_EQ(countNamed(players[1], "Treasure"), 1);
    EXPECT_EQ(countNamed(players[1], "Citizen"), 0) << "the next pass does not inherit the previous player";
    EXPECT_EQ(countNamed(players[2], "Citizen"), 1);
    EXPECT_EQ(countNamed(players[2], "Treasure"), 0);
    EXPECT_TRUE(noted("Money").isEmpty());
    EXPECT_TRUE(noted("Friends").isEmpty());

    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    for (Server_Player *player : players) {
        EXPECT_EQ(countNamed(player, "Treasure"), 0) << "undo takes back every token";
        EXPECT_EQ(countNamed(player, "Citizen"), 0);
    }
    EXPECT_TRUE(noted("Money").isEmpty());
    EXPECT_TRUE(noted("Friends").isEmpty());
}

TEST_F(NotedPlayersResolveTest, CeremonyBothMoneyGivesEachPickerOneTreasureAndTheCasterTwo)
{
    startGame();
    castCeremony(0, 0);
    EXPECT_EQ(countNamed(players[0], "Treasure"), 2)
        << "one per pass; a pass does not inherit the previous pass's players";
    EXPECT_EQ(countNamed(players[1], "Treasure"), 1);
    EXPECT_EQ(countNamed(players[2], "Treasure"), 1);

    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    for (Server_Player *player : players) {
        EXPECT_EQ(countNamed(player, "Treasure"), 0) << "undo takes back every pass's token";
    }
    EXPECT_TRUE(noted("Money").isEmpty());
}

TEST_F(NotedPlayersResolveTest, CeremonySecretsDrawsForTheCasterAndThePicker)
{
    startGame();
    const int hand0 = zone(players[0], ZoneNames::HAND)->getCards().size();
    const int hand1 = zone(players[1], ZoneNames::HAND)->getCards().size();
    const int hand2 = zone(players[2], ZoneNames::HAND)->getCards().size();
    castCeremony(2, 0);
    EXPECT_EQ(zone(players[1], ZoneNames::HAND)->getCards().size(), hand1 + 1);
    EXPECT_EQ(zone(players[2], ZoneNames::HAND)->getCards().size(), hand2);
    // hand0 is counted before the spell is put on the stack (it never sat in hand), so the caster's one draw is +1
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), hand0 + 1);
    EXPECT_EQ(countNamed(players[2], "Treasure"), 1);
    EXPECT_EQ(countNamed(players[0], "Treasure"), 1);
    EXPECT_TRUE(noted("Secrets").isEmpty());

    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_EQ(zone(players[1], ZoneNames::HAND)->getCards().size(), hand1);
    EXPECT_EQ(countNamed(players[0], "Treasure"), 0);
    EXPECT_EQ(countNamed(players[2], "Treasure"), 0);
}

TEST_F(NotedPlayersResolveTest, CeremonyNobodyPicksANameAndNothingHappens)
{
    startGame();
    const int hand0 = zone(players[0], ZoneNames::HAND)->getCards().size();
    const int hand1 = zone(players[1], ZoneNames::HAND)->getCards().size();
    Server_Card *spell = put(players[0], "Test Ceremony Nobody", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    for (Server_Player *player : players) {
        EXPECT_EQ(countNamed(player, "Treasure"), 0);
    }
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), hand0);
    EXPECT_EQ(zone(players[1], ZoneNames::HAND)->getCards().size(), hand1);

    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    for (Server_Player *player : players) {
        EXPECT_EQ(countNamed(player, "Treasure"), 0);
    }
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), hand0);
    EXPECT_EQ(zone(players[1], ZoneNames::HAND)->getCards().size(), hand1);
}

namespace
{
const char *kGrandeur =
    "A:SP$ GenericChoice | TempRemember$ Chooser | Defined$ Player | Choices$ Discard,No | SubAbility$ DBGrandWheel\n"
    "SVar:Discard:DB$ Bookkeeping | Defined$ Remembered | NoteCards$ Self | NoteCardsFor$ Discard | "
    "SpellDescription$ Discard your hand\n"
    "SVar:No:DB$ Bookkeeping | Defined$ Remembered | NoteCards$ Self | NoteCardsFor$ Keep | SpellDescription$ No\n"
    "SVar:DBGrandWheel:DB$ RepeatEach | RepeatPlayers$ Player.NotedForDiscard | RepeatSubAbility$ DBWheelDiscard | "
    "SubAbility$ DBClearNotes\n"
    "SVar:DBWheelDiscard:DB$ Discard | Mode$ Hand | Defined$ Player.IsRemembered | SubAbility$ DBWheelDraw\n"
    "SVar:DBWheelDraw:DB$ Draw | NumCards$ X | Defined$ Player.IsRemembered\n"
    "SVar:DBClearNotes:DB$ Bookkeeping | ClearNotedCardsFor$ Discard\n"
    "SVar:X:Count$ValidBattlefield,Command Card.IsCommander+RememberedPlayerOwn$GreatestCardManaCost\n";
} // namespace

TEST(ImposingGrandeurSupportTest, TheWheelLoopIsNoLongerRefused)
{
    const rules::CardScript script = rules::CardScript::parse(
        QStringLiteral("Name:Imposing Grandeur\nManaCost:3 R\nTypes:Sorcery\n") + QString::fromLatin1(kGrandeur));
    QStringList all;
    for (const rules::AbilitySupport &a : rules::checkSupport(script.faces.first()).abilities) {
        all.append(a.reasons);
    }
    EXPECT_TRUE(all.isEmpty());
}

TEST_F(NotedPlayersResolveTest, TheDiscardChooserWheelsToTheirCommandersManaValueAndTheOtherKeepsTheirHand)
{
    startGame(true);
    put(players[1], "Test Titan")->setCommander(true);
    for (int i = 0; i < 3; ++i) {
        put(players[1], "Test Bear", ZoneNames::HAND);
    }
    for (int i = 0; i < 2; ++i) {
        put(players[2], "Test Bear", ZoneNames::HAND);
    }
    Server_Card *spell = put(players[0], "Test Grandeur", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    const int hand0 = zone(players[0], ZoneNames::HAND)->getCards().size();
    const int hand1 = zone(players[1], ZoneNames::HAND)->getCards().size();
    const int hand2 = zone(players[2], ZoneNames::HAND)->getCards().size();
    const int gy1 = zone(players[1], ZoneNames::GRAVE)->getCards().size();
    ASSERT_GT(hand1, 0);
    ASSERT_NE(hand1, 5);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    // Everyone chooses in turn order from the caster: 0 = Discard, 1 = No.
    for (const auto &[who, pick] : {std::pair{players[0], 1u}, std::pair{players[1], 0u}, std::pair{players[2], 1u}}) {
        ASSERT_NE(game->getPendingResolve(), nullptr);
        ASSERT_EQ(game->getPendingResolve()->responderId, who->getPlayerId());
        GameEventStorage picked;
        ASSERT_EQ(answer(who, game->getPendingResolve()->promptId, pick, picked), Response::RespOk);
    }
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(zone(players[1], ZoneNames::HAND)->getCards().size(), 5) << "discarded the hand, drew the commander's MV";
    EXPECT_EQ(zone(players[1], ZoneNames::GRAVE)->getCards().size(), gy1 + hand1);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), hand0);
    EXPECT_EQ(zone(players[2], ZoneNames::HAND)->getCards().size(), hand2);
    EXPECT_TRUE(noted("Discard").isEmpty()) << "the trailing clear dropped the notes";
}

TEST_F(NotedPlayersResolveTest, SeizeTheSpotlightCoverageNoLongerRefuses)
{
    const rules::CardScript script =
        rules::CardScript::parse(QStringLiteral("Name:X\nManaCost:2 R\nTypes:Sorcery\n") +
                                 QString::fromLatin1(kScripts[8][1]).section(QLatin1Char('\n'), 3));
    QStringList all;
    for (const rules::AbilitySupport &a : rules::checkSupport(script.faces.first()).abilities) {
        all.append(a.reasons);
    }
    EXPECT_TRUE(all.isEmpty()) << all.join(",").toStdString();
}

class SeizeTest : public NotedPlayersResolveTest
{
protected:
    void castSeize(unsigned pick1, unsigned pick2)
    {
        Server_Card *spell = put(players[0], "Test Seize", ZoneNames::STACK);
        ASSERT_NE(spell, nullptr);
        GameEventStorage ges;
        ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
        for (const auto &[who, pick] : {std::pair{players[1], pick1}, std::pair{players[2], pick2}}) {
            ASSERT_NE(game->getPendingResolve(), nullptr);
            ASSERT_EQ(game->getPendingResolve()->responderId, who->getPlayerId());
            // Further prompts (the gain-control creature pick) answer with the first option.
            GameEventStorage picked;
            ASSERT_EQ(answer(who, game->getPendingResolve()->promptId, pick, picked), Response::RespOk);
        }
        while (game->getPendingResolve()) {
            GameEventStorage picked;
            Server_Player *responder = players[0];
            for (Server_Player *p : players) {
                if (p->getPlayerId() == game->getPendingResolve()->responderId) {
                    responder = p;
                }
            }
            ASSERT_EQ(answer(responder, game->getPendingResolve()->promptId, 0, picked), Response::RespOk);
        }
    }
    int tableCount(Server_Player *p) const
    {
        return zone(p, ZoneNames::TABLE)->getCards().size();
    }
};

TEST_F(SeizeTest, FameStealsOneCreatureUntappedWithHasteAndFortuneDrawsAndMakesATreasure)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear");
    put(players[1], "Test Bear");
    bear->setTapped(true);
    const int hand0 = zone(players[0], ZoneNames::HAND)->getCards().size();
    const int table0 = tableCount(players[0]);
    castSeize(0, 1);
    EXPECT_EQ(tableCount(players[1]), 1) << "one creature left the fame player";
    EXPECT_EQ(tableCount(players[0]), table0 + 2) << "stolen creature + one Treasure";
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), hand0 + 1) << "fortune draws one";
    bool found = false;
    for (Server_Card *c : zone(players[0], ZoneNames::TABLE)->getCards()) {
        if (c->getName() == QLatin1String("Test Bear")) {
            found = true;
            EXPECT_FALSE(c->getTapped());
        }
    }
    EXPECT_TRUE(found);
}

TEST_F(SeizeTest, SecondCastWithTheSameOpponentSwitchingToFortuneStealsNothing)
{
    startGame();
    put(players[1], "Test Bear");
    put(players[1], "Test Bear");
    castSeize(0, 0);
    EXPECT_EQ(tableCount(players[1]), 1);
    const int mine = tableCount(players[0]);
    castSeize(1, 0);
    EXPECT_EQ(tableCount(players[1]), 1) << "the earlier Fame note is not counted again";
    EXPECT_EQ(tableCount(players[0]), mine + 1) << "only the Treasure; the old Fame note does not count";
}

TEST_F(SeizeTest, FameWithNoCreatureDoesNothing)
{
    startGame();
    const int mine = tableCount(players[0]);
    castSeize(0, 0);
    EXPECT_EQ(tableCount(players[0]), mine);
}
