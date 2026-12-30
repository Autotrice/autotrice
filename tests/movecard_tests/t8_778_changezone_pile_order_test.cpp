/** @file t8_778_changezone_pile_order_test.cpp
 *  @brief T8-778: `RandomOrder$` and `ShuffleChangedPile$` on ChangeZone, and the pieces Green Sun's Twilight needs
 *         with them (DigMultiple `ChangeLater$` / `ImprintRest$`, a remembered move with a second destination).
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
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

class MaxRng : public RNG_Abstract
{
public:
    unsigned int rand(int, int max) override
    {
        return static_cast<unsigned int>(max);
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

const char *kTwilight =
    "Name:Test Twilight\nManaCost:X G\nTypes:Sorcery\n"
    "A:SP$ DigMultiple | DigNum$ SVar$X/Plus.1 | Reveal$ True | ChangeValid$ Creature,Land | ChangeLater$ True | "
    "RememberChanged$ True | ImprintRest$ True | SubAbility$ DBChangeZone\n"
    "SVar:DBChangeZone:DB$ ChangeZone | Defined$ Remembered | Origin$ Library | Destination$ Hand | "
    "DestinationAlternative$ Battlefield | DestAltSVar$ X | DestAltSVarCompare$ GE5 | SubAbility$ RestBottom\n"
    "SVar:RestBottom:DB$ ChangeZone | Defined$ Imprinted | Origin$ Library | Destination$ Library | "
    "LibraryPosition$ -1 | RandomOrder$ True | SubAbility$ DBCleanup\n"
    "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True | ClearImprinted$ True\n"
    "SVar:X:Count$xPaid\n";

#define PILE_SEARCH                                                                                                    \
    "A:SP$ ChangeZone | ChangeNum$ 5 | Mandatory$ True | ChangeType$ Card | Origin$ Library | Destination$ Exile | "   \
    "ExileFaceDown$ True"

const char *kScripts[][2] = {
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"rocka", "Name:Rock A\nManaCost:1\nTypes:Artifact\n"},
    {"rockb", "Name:Rock B\nManaCost:1\nTypes:Artifact\n"},
    {"rockc", "Name:Rock C\nManaCost:1\nTypes:Artifact\n"},
    {"rockd", "Name:Rock D\nManaCost:1\nTypes:Artifact\n"},
    {"rocke", "Name:Rock E\nManaCost:1\nTypes:Artifact\n"},
    {"twilight", kTwilight},
    {"tome", "Name:Test Tome\nManaCost:5\nTypes:Sorcery\n" PILE_SEARCH " | ShuffleChangedPile$ True\n"},
    {"plain", "Name:Test Plain Tome\nManaCost:5\nTypes:Sorcery\n" PILE_SEARCH "\n"},
};

const char *kRocks[] = {"Rock A", "Rock B", "Rock C", "Rock D", "Rock E"};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Twilight", "Test Tome", "Test Plain Tome"}) {
        deck.addCard(name, "main");
    }
    for (const char *name : kRocks) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Test Bear", "main");
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T8778Test : public ::testing::Test
{
protected:
    MaxRng testRng;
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

    /// Moves a card called @p name to the top of the library.
    static void toTop(Server_Player *player, const QString &name)
    {
        const QList<Server_Card *> &cards = zone(player, ZoneNames::DECK)->getCards();
        for (int i = cards.size() - 1; i >= 0; --i) {
            if (cards[i]->getName() == name) {
                CardToMove cardToMove;
                cardToMove.set_card_id(i);
                GameEventStorage ges;
                ASSERT_EQ(player->moveCard(ges, zone(player, ZoneNames::DECK), {&cardToMove},
                                           zone(player, ZoneNames::DECK), 0, 0),
                          Response::RespOk);
                return;
            }
        }
        FAIL() << "no " << name.toStdString() << " in the library";
    }

    static QStringList names(Server_Player *player, const char *name)
    {
        QStringList out;
        for (const Server_Card *c : zone(player, name)->getCards()) {
            out.append(c->getName());
        }
        return out;
    }

    /// Top of the library: a bear, a forest, then the given rocks.
    void stack(int rocks)
    {
        for (int i = rocks - 1; i >= 0; --i) {
            toTop(players[0], kRocks[i]);
        }
        toTop(players[0], "Forest");
        toTop(players[0], "Test Bear");
    }

    /// A Twilight that looks at only cards it takes: the empty rest moves nothing, and the whole resolve undoes.
    void expectNothingLeftToBottom(int x, const QStringList &taken)
    {
        startGame();
        Server_Card *spell = put(players[0], "Test Twilight", ZoneNames::STACK);
        ASSERT_NE(spell, nullptr);
        spell->setXPaid(x);
        stack(1);
        const QStringList deck = names(players[0], ZoneNames::DECK);
        const QStringList hand = names(players[0], ZoneNames::HAND);
        GameEventStorage ges;
        ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
        ASSERT_EQ(game->getPendingResolve(), nullptr);
        QStringList gained = names(players[0], ZoneNames::HAND);
        for (const QString &name : hand) {
            gained.removeOne(name);
        }
        gained.sort();
        EXPECT_EQ(gained, taken);
        EXPECT_EQ(names(players[0], ZoneNames::DECK), deck.mid(taken.size()));
        GameEventStorage undoEvents;
        ASSERT_EQ(undoResolve(players[0], undoEvents), Response::RespOk);
        EXPECT_EQ(names(players[0], ZoneNames::DECK), deck);
        EXPECT_EQ(names(players[0], ZoneNames::HAND), hand);
    }
};

TEST_F(T8778Test, TwilightWithXZeroTakingTheOnlyCardResolvesWithNothingForTheBottomAndUndoes)
{
    expectNothingLeftToBottom(0, {"Test Bear"});
}

TEST_F(T8778Test, TwilightTakingEveryRevealedCardResolvesWithNothingForTheBottomAndUndoes)
{
    expectNothingLeftToBottom(1, {"Forest", "Test Bear"});
}

TEST_F(T8778Test, TwilightWithXFivePutsTheChosenCardsOntoTheBattlefieldAndTheRestOnTheBottomAndUndoes)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Twilight", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    spell->setXPaid(5);
    stack(4);
    const QStringList deck = names(players[0], ZoneNames::DECK);
    const QStringList hand = names(players[0], ZoneNames::HAND);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr) << "one creature and one land to take: only hand or battlefield";
    ASSERT_EQ(answer(players[0], game->getPendingResolve()->promptId, {0}, ges), Response::RespOk);
    ASSERT_EQ(game->getPendingResolve(), nullptr);
    QStringList table = names(players[0], ZoneNames::TABLE);
    table.sort();
    EXPECT_EQ(table, (QStringList{"Forest", "Test Bear"}));
    EXPECT_EQ(names(players[0], ZoneNames::HAND), hand);
    const QStringList after = names(players[0], ZoneNames::DECK);
    ASSERT_EQ(after.size(), deck.size() - 2);
    EXPECT_EQ(after.mid(0, after.size() - 4), deck.mid(6)) << "the rest left the top";
    QStringList bottom = after.mid(after.size() - 4);
    EXPECT_NE(bottom, deck.mid(2, 4)) << "in a random order";
    bottom.sort();
    EXPECT_EQ(bottom, (QStringList{"Rock A", "Rock B", "Rock C", "Rock D"}));
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(players[0], undoEvents), Response::RespOk);
    EXPECT_EQ(names(players[0], ZoneNames::DECK), deck);
    EXPECT_EQ(names(players[0], ZoneNames::HAND), hand);
    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().isEmpty());
}

TEST_F(T8778Test, TwilightWithSmallXReturnsThePickedCardsToTheHandWithoutAsking)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Twilight", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    spell->setXPaid(3);
    stack(1);
    toTop(players[0], "Test Bear");
    const int hand = zone(players[0], ZoneNames::HAND)->getCards().size();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(answer(players[0], game->getPendingResolve()->promptId, {0, 2}, ges), Response::RespOk);
    ASSERT_EQ(game->getPendingResolve(), nullptr) << "X below 5: no second destination";
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), hand + 2);
    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().isEmpty());
    QStringList bottom = names(players[0], ZoneNames::DECK);
    bottom = bottom.mid(bottom.size() - 2);
    bottom.sort();
    EXPECT_EQ(bottom, (QStringList{"Rock A", "Test Bear"}));
}

TEST_F(T8778Test, ShuffleChangedPileExilesTheFoundCardsInAShuffledOrderAndUndoes)
{
    startGame();
    for (int i = 4; i >= 0; --i) {
        toTop(players[0], kRocks[i]);
    }
    const auto run = [&](const char *name, QStringList &pile) {
        Server_Card *spell = put(players[0], name, ZoneNames::STACK);
        ASSERT_NE(spell, nullptr);
        GameEventStorage ges;
        ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
        ASSERT_NE(game->getPendingResolve(), nullptr);
        ASSERT_EQ(answer(players[0], game->getPendingResolve()->promptId, {0, 1, 2, 3, 4}, ges), Response::RespOk);
        ASSERT_EQ(game->getPendingResolve(), nullptr);
        pile = names(players[0], ZoneNames::EXILE);
        GameEventStorage undoEvents;
        ASSERT_EQ(undoResolve(players[0], undoEvents), Response::RespOk);
        EXPECT_TRUE(zone(players[0], ZoneNames::EXILE)->getCards().isEmpty());
    };
    QStringList picked;
    QStringList shuffled;
    run("Test Plain Tome", picked);
    run("Test Tome", shuffled);
    ASSERT_EQ(picked.size(), 5);
    EXPECT_NE(shuffled, picked);
    picked.sort();
    shuffled.sort();
    EXPECT_EQ(shuffled, picked);
}

rules::FaceSupport supportOf(const QString &script)
{
    const rules::CardScript parsed = rules::CardScript::parse(script);
    return rules::checkSupport(parsed.faces[0]);
}

QStringList allReasons(const rules::FaceSupport &support)
{
    QStringList out;
    for (const auto &ability : support.abilities) {
        out.append(ability.reasons);
    }
    return out;
}

TEST(T8778Support, TheRealForgeScriptsLoseTheReasons)
{
    const QString folder = QProcessEnvironment::systemEnvironment().value(QStringLiteral("FORGE_CARDSFOLDER"));
    if (folder.isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER is not set";
    }
    const auto reasonsOf = [&](const char *path) {
        QFile file(folder + QLatin1Char('/') + QLatin1String(path));
        EXPECT_TRUE(file.open(QIODevice::ReadOnly)) << path;
        return allReasons(supportOf(QString::fromUtf8(file.readAll())));
    };
    EXPECT_EQ(reasonsOf("g/green_suns_twilight.txt"), QStringList{});
    for (const char *path : {"m/mangaras_tome.txt", "p/parallel_thoughts.txt", "h/hurkyl_master_wizard.txt"}) {
        const QStringList reasons = reasonsOf(path);
        EXPECT_FALSE(reasons.contains(QStringLiteral("param:ChangeZone.ShuffleChangedPile"))) << path;
        EXPECT_FALSE(reasons.contains(QStringLiteral("param:ChangeZone.RandomOrder"))) << path;
    }
}

TEST(T8778Support, UnreadFormsStayRefused)
{
    const auto supported = [](const char *ability) {
        const rules::FaceSupport support = supportOf(QStringLiteral("Name:Test\nManaCost:G\nTypes:Sorcery\nA:SP$ ") +
                                                     QLatin1String(ability) + QLatin1Char('\n'));
        return support.abilities.size() == 1 && support.abilities[0].supported;
    };
    EXPECT_FALSE(supported("ChangeZone | ChangeNum$ 1 | ChangeType$ Card | Origin$ Library | Destination$ Hand | "
                           "ShuffleChangedPile$ True"));
    EXPECT_FALSE(supported("ChangeZone | Defined$ Remembered | Origin$ Library | Destination$ Library | "
                           "LibraryPosition$ 0 | RandomOrder$ True"));
    EXPECT_FALSE(supported("DigMultiple | DigNum$ 4 | ChangeValid$ Creature,Land | ChangeLater$ True"));
    EXPECT_FALSE(supported("DigMultiple | DigNum$ 4 | ChangeValid$ Creature,Land | ImprintRest$ True"));
}

} // namespace
