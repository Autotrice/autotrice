/** @file t8_308_s3_sideboard_pick_no_destination_test.cpp
 *  @brief A sideboard pick with no Destination$ (Exactly$ True, DifferentNames$ True): the caster reveals two cards
 * with different names from outside the game, an opponent picks one, it goes to the caster's hand. Undo restores.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_move_card_struct.h"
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
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// The server code links against one shared RNG handle (the deck is shuffled when the game starts).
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

const char *kScripts[][2] = {
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"alpha", "Name:Test Alpha\nManaCost:1 U\nTypes:Sorcery\n"},
    {"beta", "Name:Test Beta\nManaCost:1 U\nTypes:Sorcery\n"},
    {"gamma", "Name:Test Gamma\nManaCost:1 U\nTypes:Sorcery\n"},
    {"extrapolate",
     "Name:Test Extrapolate\nManaCost:1 B\nTypes:Sorcery\n"
     "A:SP$ ChangeZone | Origin$ Sideboard | ChangeType$ Card.YouOwn | ChangeNum$ 2 | Exactly$ True | "
     "DifferentNames$ True | Hidden$ True | Reveal$ True | RememberChanged$ True | SubAbility$ DBChangeZone\n"
     "SVar:DBChangeZone:DB$ ChangeZone | Chooser$ Opponent | Origin$ Sideboard | Destination$ Hand | "
     "ChangeType$ Card.IsRemembered | ChangeNum$ 1 | Mandatory$ True | Hidden$ True | SubAbility$ DBCleanup\n"
     "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"},
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Test Extrapolate", "main");
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    deck.addCard("Test Alpha", "side");
    deck.addCard("Test Alpha", "side");
    deck.addCard("Test Beta", "side");
    deck.addCard("Test Gamma", "side");
    return deck.writeToString_Native().toStdString();
}

class SideboardPickNoDestinationTest : public ::testing::Test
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

    void startGame()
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
                          .automateCardEffects = true};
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
    static Server_Card *put(Server_Player *player, const QString &name, const char *to)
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
};

int inZone(Server_Player *p, const char *z, const QString &name)
{
    int n = 0;
    for (Server_Card *c : p->getZones().value(z)->getCards()) {
        n += c->getName() == name;
    }
    return n;
}

/// The option whose label is @p label, or -1.
int optionIndex(const PromptSpec &spec, const QString &label)
{
    for (int i = 0; i < spec.options.size(); ++i) {
        if (spec.options[i].label == label) {
            return i;
        }
    }
    return -1;
}

TEST(SideboardPickNoDestinationSupport, TheScriptIsSupportedAndANearMissIsNot)
{
    const char *text = "Name:Test\nManaCost:1 B\nTypes:Sorcery\nA:SP$ ChangeZone | Origin$ Sideboard | "
                       "ChangeType$ Card.YouOwn | ChangeNum$ 2 | Exactly$ True | DifferentNames$ True | Hidden$ True | "
                       "Reveal$ True | RememberChanged$ True | SubAbility$ DB\n"
                       "SVar:DB:DB$ ChangeZone | Chooser$ Opponent | Origin$ Sideboard | Destination$ Hand | "
                       "ChangeType$ Card.IsRemembered | ChangeNum$ 1 | Mandatory$ True | Hidden$ True\n";
    auto supported = [](QString script) {
        const rules::FaceSupport s = rules::checkSupport(rules::CardScript::parse(script).faces[0]);
        return !s.abilities.isEmpty() && s.abilities[0].supported;
    };
    EXPECT_TRUE(supported(QString::fromLatin1(text)));
    // no DifferentNames$: the pick is not the one the server reads
    QString noNames = QString::fromLatin1(text);
    noNames.replace(QStringLiteral("DifferentNames$ True | "), QString());
    EXPECT_FALSE(supported(noNames));
    // a pick with no destination and no Exactly$ stays manual
    QString noExactly = QString::fromLatin1(text);
    noExactly.replace(QStringLiteral("Exactly$ True | "), QString());
    EXPECT_FALSE(supported(noExactly));
    // Exactly$ on a pick that does have a destination stays manual
    EXPECT_FALSE(
        supported(QStringLiteral("Name:Test\nManaCost:B\nTypes:Sorcery\nA:SP$ ChangeZone | Origin$ Sideboard | "
                                 "Destination$ Hand | ChangeType$ Card | ChangeNum$ 2 | Exactly$ True | "
                                 "Hidden$ True\n")));
}

TEST_F(SideboardPickNoDestinationTest, CasterRevealsTwoOpponentPicksOneAndUndoRestores)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Extrapolate", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->responderId, players[0]->getPlayerId());
    const PromptSpec first = game->getPendingResolve()->spec;
    EXPECT_EQ(first.options.size(), 4);
    EXPECT_EQ(first.max, 2);
    const int alpha = optionIndex(first, "Test Alpha");
    const int beta = optionIndex(first, "Test Beta");
    ASSERT_GE(alpha, 0);
    ASSERT_GE(beta, 0);
    Command_PromptResponse pick;
    pick.set_prompt_id(game->getPendingResolve()->promptId);
    pick.add_option(alpha);
    pick.add_option(beta);
    ResponseContainer rc(0);
    GameEventStorage picked;
    ASSERT_EQ(players[0]->cmdPromptResponse(pick, rc, picked), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr) << "the opponent chooses next";
    EXPECT_EQ(game->getPendingResolve()->responderId, players[1]->getPlayerId());
    const PromptSpec second = game->getPendingResolve()->spec;
    ASSERT_EQ(second.options.size(), 2) << "only the two revealed cards";
    EXPECT_EQ(inZone(players[0], ZoneNames::SIDEBOARD, "Test Alpha") +
                  inZone(players[0], ZoneNames::SIDEBOARD, "Test Beta"),
              3)
        << "nothing moved yet";
    const int taken = optionIndex(second, "Test Beta");
    ASSERT_GE(taken, 0);
    Command_PromptResponse choose;
    choose.set_prompt_id(game->getPendingResolve()->promptId);
    choose.add_option(taken);
    ResponseContainer rc2(0);
    GameEventStorage chosen;
    ASSERT_EQ(players[1]->cmdPromptResponse(choose, rc2, chosen), Response::RespOk);
    EXPECT_EQ(inZone(players[0], ZoneNames::HAND, "Test Beta"), 1);
    EXPECT_EQ(inZone(players[0], ZoneNames::HAND, "Test Alpha"), 0);
    EXPECT_EQ(inZone(players[0], ZoneNames::SIDEBOARD, "Test Beta"), 0);
    EXPECT_EQ(inZone(players[0], ZoneNames::SIDEBOARD, "Test Alpha"), 2);
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_EQ(inZone(players[0], ZoneNames::SIDEBOARD, "Test Beta"), 1);
    EXPECT_EQ(inZone(players[0], ZoneNames::SIDEBOARD, "Test Alpha"), 2);
    EXPECT_EQ(inZone(players[0], ZoneNames::SIDEBOARD, "Test Gamma"), 1);
    EXPECT_EQ(inZone(players[0], ZoneNames::HAND, "Test Beta"), 0);
}

TEST_F(SideboardPickNoDestinationTest, TwoCardsWithTheSameNameMoveNothing)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Extrapolate", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    const PromptSpec first = game->getPendingResolve()->spec;
    QList<int> alphas;
    for (int i = 0; i < first.options.size(); ++i) {
        if (first.options[i].label == "Test Alpha") {
            alphas.append(i);
        }
    }
    ASSERT_EQ(alphas.size(), 2);
    Command_PromptResponse pick;
    pick.set_prompt_id(game->getPendingResolve()->promptId);
    pick.add_option(alphas[0]);
    pick.add_option(alphas[1]);
    ResponseContainer rc(0);
    GameEventStorage picked;
    players[0]->cmdPromptResponse(pick, rc, picked);
    EXPECT_EQ(inZone(players[0], ZoneNames::SIDEBOARD, "Test Alpha"), 2);
    EXPECT_EQ(inZone(players[0], ZoneNames::HAND, "Test Alpha"), 0);
}

} // namespace
