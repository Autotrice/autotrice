/** @file t8_148_rest_of_misfiled_or_unplaced_rules_in_test.cpp
 *  @brief t8-148: a granted `CantAttack | Target$ Player.CardOwner` (Elrond of the White Council), a granted mana
 *         ability whose rider is read from the grantor's SVars (Under-Construction Skyscraper) and a granted
 *         `Panharmonicon | ValidMode$ RoomEntered` (Dungeon Delver). Real Forge scripts.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat_restrictions.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_prompt.h"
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
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/combat_restriction.h>
#include <libcockatrice/rules/effects/effect_static.h>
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
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"loyal", "Name:Test Loyal\nManaCost:1\nTypes:Creature Human\nPT:2/2\n"
              "S:Mode$ CantAttack | ValidCard$ Card.Self | Target$ Player.CardOwner | Description$ Loyal.\n"},
    {"spring", "Name:Test Spring\nManaCost:1 G\nTypes:Enchantment\n"
               "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddAbility$ ABGain | Description$ Creatures.\n"
               "SVar:ABGain:AB$ Mana | Cost$ T | Produced$ W | SubAbility$ DBGain\n"
               "SVar:DBGain:DB$ GainLife | Defined$ You | LifeAmount$ 1\n"},
    {"lens", "Name:Test Lens\nManaCost:1\nTypes:Artifact\n"
             "A:AB$ Mana | Cost$ T | Produced$ C | SubAbility$ DBScry\n"
             "SVar:DBScry:DB$ Scry | ScryNum$ 1\n"},
    {"venture", "Name:Test Venture\nManaCost:W\nTypes:Sorcery\nA:SP$ Venture\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Bear", "Test Bear", "Test Bear", "Test Loyal", "Test Loyal", "Test Spring",
                             "Under-Construction Skyscraper", "Test Lens", "Test Venture", "Dungeon Delver",
                             "Elrond of the White Council"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 25; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T8148MisfiledRulesTest : public ::testing::Test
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
        server.library.addTokenScript("test_tomb", "Name:Test Tomb\nTypes:Dungeon\nK:Dungeon:Door\n"
                                                   "SVar:Door:DB$ GainLife | LifeAmount$ 5 | RoomName$ Door\n");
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

    /// Resolves @p card through the command pipeline, which offers the triggers its resolve noted; resolve() doesn't.
    static Response::ResponseCode resolveCommand(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        ResponseContainer rc(0);
        GameCommand command;
        *command.MutableExtension(Command_ResolveCard::ext) = cmd;
        return player->processGameCommand(command, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    bool loadReal(const char *file)
    {
        const QString folder = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
        QFile f(folder + "/" + file);
        if (folder.isEmpty() || !f.open(QIODevice::ReadOnly)) {
            return false;
        }
        server.library.addScript(file, QString::fromUtf8(f.readAll()));
        return true;
    }

    /// Every unsupported reason checkSupport still has for the real card @p name.
    QStringList blockers(const QString &name)
    {
        const auto found = server.library.find(name);
        if (!found) {
            return {QStringLiteral("not found")};
        }
        const rules::FaceSupport support = rules::checkSupport(found.script->faces[0]);
        QStringList result = support.vetoReasons;
        for (const rules::AbilitySupport &ability : support.abilities) {
            result += ability.reasons;
        }
        return result;
    }

    /// Answers the open prompt as whoever it asks, with @p options.
    void answerPrompt(std::initializer_list<unsigned> options)
    {
        const PendingResolve *pending = game->getPendingResolve();
        ASSERT_NE(pending, nullptr);
        Server_Player *responder = nullptr;
        for (Server_Player *player : players) {
            if (player->getPlayerId() == pending->responderId) {
                responder = player;
            }
        }
        ASSERT_NE(responder, nullptr);
        Command_PromptResponse cmd;
        cmd.set_prompt_id(pending->promptId);
        for (unsigned option : options) {
            cmd.add_option(option);
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(responder->cmdPromptResponse(cmd, rc, ges), Response::RespOk);
    }

    static QList<int> cardIds(Server_Player *player, const char *name)
    {
        QList<int> ids;
        for (const Server_Card *card : zone(player, name)->getCards()) {
            ids.append(card->getId());
        }
        return ids;
    }

    static int pool(Server_Player *player, const char *colour)
    {
        for (const Server_Counter *counter : player->getCounters()) {
            if (counter->getName() == QLatin1String(colour)) {
                return counter->getCount();
            }
        }
        return 0;
    }

    static Response::ResponseCode tapGranted(Server_Player *player,
                                             const Server_Card *card,
                                             const Server_Card *grantor,
                                             const char *svar,
                                             const char *colour,
                                             GameEventStorage &ges)
    {
        Command_TapForMana cmd;
        cmd.set_card_id(card->getId());
        cmd.set_ability_key(QStringLiteral("G:%1:%2:%3")
                                .arg(player->getPlayerId())
                                .arg(grantor->getId())
                                .arg(QLatin1String(svar))
                                .toStdString());
        if (colour) {
            cmd.add_choice(colour);
        }
        ResponseContainer rc(0);
        return player->cmdTapForMana(cmd, rc, ges);
    }

    static Response::ResponseCode undoMana(Server_Player *player)
    {
        Command_UndoMana cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoMana(cmd, rc, ges);
    }

    QList<CombatIssue> issues(const Server_Card *attacker, int attackerPlayer, int defender)
    {
        CombatAttack attack;
        attack.attackerPlayerId = attackerPlayer;
        attack.attackerCardId = attacker->getId();
        attack.defenderPlayerId = defender;
        return combatRestrictionIssues(game, server.library, {attack}, false);
    }

    /// Moves player 0's @p name onto player @p controller's battlefield; player 0 stays its owner.
    Server_Card *putUnder(const QString &name, int controller)
    {
        Server_Card *card = put(players[0], name);
        if (!card || controller == 0) {
            return card;
        }
        CardToMove move;
        move.set_card_id(card->getId());
        const QList<Server_Card *> before = zone(players[controller], ZoneNames::TABLE)->getCards();
        GameEventStorage ges;
        EXPECT_EQ(players[0]->moveCard(ges, zone(players[0], ZoneNames::TABLE), {&move},
                                       zone(players[controller], ZoneNames::TABLE), 0, 0),
                  Response::RespOk);
        for (Server_Card *moved : zone(players[controller], ZoneNames::TABLE)->getCards()) {
            if (!before.contains(moved)) {
                return moved;
            }
        }
        ADD_FAILURE() << "control did not change";
        return nullptr;
    }
};

TEST_F(T8148MisfiledRulesTest, TheRealElrondScriptHasNoBlockerLeft)
{
    if (!loadReal("e/elrond_of_the_white_council.txt")) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    EXPECT_EQ(blockers("Elrond of the White Council").join(",").toStdString(), "");
}

TEST_F(T8148MisfiledRulesTest, TheRealSkyscraperScriptHasNoBlockerLeft)
{
    if (!loadReal("u/under_construction_skyscraper.txt")) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    EXPECT_EQ(blockers("Under-Construction Skyscraper").join(",").toStdString(), "");
}

TEST_F(T8148MisfiledRulesTest, TheRealDungeonDelverScriptHasNoBlockerLeft)
{
    if (!loadReal("d/dungeon_delver.txt")) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    EXPECT_EQ(blockers("Dungeon Delver").join(",").toStdString(), "");
}

TEST_F(T8148MisfiledRulesTest, ACreatureThatCantAttackItsOwnerMayStillAttackOthers)
{
    startGame();
    Server_Card *loyal = putUnder("Test Loyal", 1);
    ASSERT_NE(loyal, nullptr);
    EXPECT_FALSE(issues(loyal, 1, 0).isEmpty());
    EXPECT_TRUE(issues(loyal, 1, 2).isEmpty());
}

TEST_F(T8148MisfiledRulesTest, AGrantedManaRiderIsReadFromTheGrantorAndUndoneWithTheMana)
{
    startGame();
    Server_Card *spring = put(players[0], "Test Spring");
    Server_Card *forest = put(players[0], "Test Bear");
    forest->setSummoningSick(false);
    const int life = players[0]->getLifeTotal();
    GameEventStorage ges;
    ASSERT_EQ(tapGranted(players[0], forest, spring, "ABGain", nullptr, ges), Response::RespOk);
    EXPECT_EQ(pool(players[0], "w"), 1);
    EXPECT_EQ(players[0]->getLifeTotal(), life + 1);
    EXPECT_TRUE(zone(players[0], ZoneNames::STACK)->getCards().isEmpty());
    ASSERT_EQ(undoMana(players[0]), Response::RespOk);
    EXPECT_EQ(pool(players[0], "w"), 0);
    EXPECT_EQ(players[0]->getLifeTotal(), life);
    EXPECT_FALSE(forest->getTapped());
}

TEST_F(T8148MisfiledRulesTest, TheSkyscraperScryWaitsOnTheStackAndUndoIsSymmetric)
{
    if (!loadReal("u/under_construction_skyscraper.txt")) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGame();
    Server_Card *tower = put(players[0], "Under-Construction Skyscraper");
    ASSERT_NE(tower, nullptr);
    ASSERT_TRUE(tower->setCounterByType(QStringLiteral("LEVEL"), 8));
    GameEventStorage ges;
    ASSERT_EQ(tapGranted(players[0], tower, tower, "ABManaScry", "G", ges), Response::RespOk);
    EXPECT_EQ(pool(players[0], "g"), 1);
    Server_CardZone *stack = zone(players[0], ZoneNames::STACK);
    ASSERT_EQ(stack->getCards().size(), 1);

    // Undo while the scry is still waiting takes it off the stack.
    ASSERT_EQ(undoMana(players[0]), Response::RespOk);
    EXPECT_TRUE(stack->getCards().isEmpty());
    EXPECT_EQ(pool(players[0], "g"), 0);
    EXPECT_FALSE(tower->getTapped());

    GameEventStorage again;
    ASSERT_EQ(tapGranted(players[0], tower, tower, "ABManaScry", "G", again), Response::RespOk);
    GameEventStorage resolveGes;
    ASSERT_EQ(resolve(players[0], stack->getCards().value(0), resolveGes), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr) << "scry asks";
    Command_PromptResponse answer;
    answer.set_prompt_id(game->getPendingResolve()->promptId);
    ResponseContainer rc(0);
    GameEventStorage done;
    ASSERT_EQ(players[0]->cmdPromptResponse(answer, rc, done), Response::RespOk);
    EXPECT_TRUE(stack->getCards().isEmpty());

    // The scry has been seen: the mana can't be undone until the scry is.
    EXPECT_NE(undoMana(players[0]), Response::RespOk);
    EXPECT_EQ(pool(players[0], "g"), 1);
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    ASSERT_EQ(undoMana(players[0]), Response::RespOk);
    EXPECT_TRUE(stack->getCards().isEmpty());
    EXPECT_EQ(pool(players[0], "g"), 0);
    EXPECT_FALSE(tower->getTapped());
}

// The scry prompt shows the top of the library, so the mana behind it can't be taken back while the rider waits.
TEST_F(T8148MisfiledRulesTest, UndoIsRefusedOnceTheRidersScryHasShownACard)
{
    startGame();
    Server_Card *lens = put(players[0], "Test Lens");
    ASSERT_NE(lens, nullptr);
    Command_TapForMana tap;
    tap.set_card_id(lens->getId());
    ResponseContainer rc(0);
    GameEventStorage tapped;
    ASSERT_EQ(players[0]->cmdTapForMana(tap, rc, tapped), Response::RespOk);
    Server_CardZone *stack = zone(players[0], ZoneNames::STACK);
    ASSERT_EQ(stack->getCards().size(), 1);
    const QList<int> before = cardIds(players[0], ZoneNames::DECK);

    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], stack->getCards().value(0), ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr) << "scry asks";
    EXPECT_NE(undoMana(players[0]), Response::RespOk);
    EXPECT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(stack->getCards().size(), 1);
    EXPECT_EQ(pool(players[0], "x"), 1);

    // Cancelling the question doesn't unsee the card.
    Command_PromptResponse cancel;
    cancel.set_prompt_id(game->getPendingResolve()->promptId);
    cancel.set_cancel(true);
    GameEventStorage cancelled;
    ASSERT_EQ(players[0]->cmdPromptResponse(cancel, rc, cancelled), Response::RespOk);
    ASSERT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_NE(undoMana(players[0]), Response::RespOk);
    EXPECT_EQ(pool(players[0], "x"), 1);
    EXPECT_TRUE(lens->getTapped());

    // Scry to the bottom, then take both back in order.
    GameEventStorage again;
    ASSERT_EQ(resolve(players[0], stack->getCards().value(0), again), Response::RespOk);
    answerPrompt({0});
    QList<int> bottomed = before.mid(1);
    bottomed.append(before.first());
    EXPECT_EQ(cardIds(players[0], ZoneNames::DECK), bottomed);
    EXPECT_NE(undoMana(players[0]), Response::RespOk);
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(cardIds(players[0], ZoneNames::DECK), before);
    ASSERT_EQ(undoMana(players[0]), Response::RespOk);
    EXPECT_TRUE(stack->getCards().isEmpty());
    EXPECT_EQ(pool(players[0], "x"), 0);
    EXPECT_FALSE(lens->getTapped());
}

TEST_F(T8148MisfiledRulesTest, TheRealElrondFellowshipVoteGivesCreaturesThatCantAttackTheirOwner)
{
    if (!loadReal("e/elrond_of_the_white_council.txt")) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGame();
    ASSERT_NE(put(players[1], "Test Bear"), nullptr);
    ASSERT_NE(put(players[2], "Test Bear"), nullptr);
    Server_CardZone *stack = zone(players[0], ZoneNames::STACK);
    GameEventStorage cast;
    ASSERT_EQ(resolveCommand(players[0], put(players[0], "Elrond of the White Council", ZoneNames::STACK), cast),
              Response::RespOk);
    ASSERT_EQ(stack->getCards().size(), 1) << "the enters trigger";
    GameEventStorage ges;
    ASSERT_EQ(resolveCommand(players[0], stack->getCards().value(0), ges), Response::RespOk);
    // Every vote and every pick takes the first option: fellowship, and the voter's own creature.
    for (int i = 0; i < 10 && game->getPendingResolve(); ++i) {
        answerPrompt({0});
    }
    ASSERT_EQ(game->getPendingResolve(), nullptr);
    QList<const Server_Card *> stolen;
    for (const Server_Card *card : zone(players[0], ZoneNames::TABLE)->getCards()) {
        if (card->getName() == QLatin1String("Test Bear")) {
            stolen.append(card);
        }
    }
    ASSERT_EQ(stolen.size(), 2);
    for (const Server_Card *bear : stolen) {
        const int owner = bear->getOwnerPlayerId();
        const int other = owner == players[1]->getPlayerId() ? players[2]->getPlayerId() : players[1]->getPlayerId();
        EXPECT_FALSE(issues(bear, players[0]->getPlayerId(), owner).isEmpty());
        EXPECT_TRUE(issues(bear, players[0]->getPlayerId(), other).isEmpty());
    }
}

TEST_F(T8148MisfiledRulesTest, TheRealDungeonDelverDoublesACommandersRoomAbility)
{
    if (!loadReal("d/dungeon_delver.txt")) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGame(true); // venturing needs a command zone
    Server_Card *commander = put(players[0], "Test Bear");
    ASSERT_NE(commander, nullptr);
    commander->setCommander(true);
    ASSERT_NE(put(players[0], "Dungeon Delver"), nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolveCommand(players[0], put(players[0], "Test Venture", ZoneNames::STACK), ges), Response::RespOk);
    if (game->getPendingResolve()) {
        answerPrompt({0});
    }
    int offers = 0;
    for (const Server_Card *card : zone(players[0], ZoneNames::STACK)->getCards()) {
        offers += card->isOfferedTrigger() ? card->getOfferCount() : 0;
    }
    EXPECT_EQ(offers, 2);
}

} // namespace
