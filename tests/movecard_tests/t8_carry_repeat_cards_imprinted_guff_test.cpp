/** @file t8_carry_repeat_cards_imprinted_guff_test.cpp
 *  @brief Guff Rewrites History: the parser reads the real card (a TargetedController player loop whose body digs and
 *         imprints, then a RepeatCards Card.IsImprinted loop over the exile), and the server runs it: each owner
 *         exiles to a nonland card, the rest go to the bottom, each owner may cast theirs free (active player first),
 *         a declined card stays exiled, and an undo puts everything back.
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

#include <QFile>
#include <QString>
#include <QStringList>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_closed.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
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

/// The real script from the Forge cardsfolder, or an empty string when FORGE_CARDSFOLDER is unset.
QString guffText()
{
    const QString folder = qEnvironmentVariable("FORGE_CARDSFOLDER");
    if (folder.isEmpty()) {
        return {};
    }
    QFile file(folder + QStringLiteral("/g/guff_rewrites_history.txt"));
    EXPECT_TRUE(file.open(QIODevice::ReadOnly)) << file.fileName().toStdString();
    return QString::fromUtf8(file.readAll());
}

std::string makeDeck(const char *own, bool guff)
{
    DeckList deck;
    if (guff) {
        deck.addCard("Guff Rewrites History", "main");
    }
    for (int i = 0; i < 4; ++i) {
        deck.addCard(own, "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class GuffTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};
    QString refusal;       ///< the game-log notice of the last resolve, when the server refused it
    QList<int> askedOrder; ///< the responders of the prompts, in the order asked

    void SetUp() override
    {
        rng = &testRng;
        const QString guff = guffText();
        if (guff.isEmpty()) {
            GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
        }
        server.library.addScript("guff", guff);
        server.library.addScript("forest", "Name:Forest\nTypes:Basic Land Forest\n");
        server.library.addScript("alpha", "Name:Test Alpha\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n");
        server.library.addScript("beta", "Name:Test Beta\nManaCost:1 G\nTypes:Creature Bear\nPT:3/3\n");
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

    /// Seat 1 holds Guff; seat 0 (own: Alpha) is the active player.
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
            cmd.set_deck(i == 0 ? makeDeck("Test Alpha", false) : makeDeck("Test Beta", true));
            GameEventStorage ges;
            ASSERT_EQ(players[i]->cmdDeckSelect(cmd, rc, ges), Response::RespOk);
            players[i]->setReadyStart(true);
        }
        QMetaObject::invokeMethod(game, "doStartGameIfReady", Qt::DirectConnection, Q_ARG(bool, false));
        ASSERT_TRUE(game->getGameStarted());
        keepAllOpeningHands(game);
        ASSERT_EQ(game->getActivePlayer(), players[0]->getPlayerId());
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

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

    static int countNamed(Server_Player *p, const char *zoneName, const QString &name)
    {
        int n = 0;
        for (Server_Card *c : zone(p, zoneName)->getCards()) {
            n += c->getName() == name ? 1 : 0;
        }
        return n;
    }

    /// Seat 1 casts Guff at one permanent of each player and resolves it. Returns the resolve's response.
    Response::ResponseCode castGuff()
    {
        Server_Card *mine = put(players[0], "Test Alpha", ZoneNames::TABLE);
        Server_Card *theirs = put(players[1], "Test Beta", ZoneNames::TABLE);
        Server_Card *spell = put(players[1], "Guff Rewrites History", ZoneNames::STACK);
        if (!mine || !theirs || !spell) {
            return Response::RespNameNotFound;
        }
        for (const auto &[seat, target] : {std::pair<int, Server_Card *>{0, mine}, {1, theirs}}) {
            Command_CreateArrow arrow;
            arrow.set_start_player_id(players[1]->getPlayerId());
            arrow.set_start_zone(ZoneNames::STACK);
            arrow.set_start_card_id(spell->getId());
            arrow.set_target_player_id(players[seat]->getPlayerId());
            arrow.set_target_zone(ZoneNames::TABLE);
            arrow.set_target_card_id(target->getId());
            ResponseContainer arc(0);
            GameEventStorage aes;
            EXPECT_EQ(players[1]->cmdCreateArrow(arrow, arc, aes), Response::RespOk) << "arrow " << seat;
        }
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(spell->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        const Response::ResponseCode code = players[1]->processGameCommand(command, rc, ges);
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_PromptClosed::ext)) {
                refusal += QString::number(event.GetExtension(Event_PromptClosed::ext).reason()) + QStringLiteral("|");
            }
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                refusal = QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
            }
        }
        ges.sendToGame(game);
        return code;
    }

    /// Answers the pending prompt: the Confirm yes/no (@p yes) or a card pick (the first option).
    Response::ResponseCode answer(bool yes)
    {
        const PendingResolve *pending = game->getPendingResolve();
        askedOrder.append(pending->responderId);
        Command_PromptResponse response;
        response.set_prompt_id(pending->promptId);
        response.add_option(yes ? 0 : 1);
        auto *responder = qobject_cast<Server_Player *>(game->getPlayers().value(pending->responderId));
        GameEventStorage ges;
        ResponseContainer rc2(0);
        const Response::ResponseCode code = responder->cmdPromptResponse(response, rc2, ges);
        ges.sendToGame(game);
        return code;
    }

    void undo()
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        const auto code = players[1]->cmdUndoResolve(cmd, rc, ges);
        ges.sendToGame(game);
        ASSERT_EQ(code, Response::RespOk);
    }
};

} // namespace

TEST(GuffParser, TheRealCardIsAutomated)
{
    const QString guff = guffText();
    if (guff.isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    const rules::CardScript script = rules::CardScript::parse(guff);
    const rules::FaceSupport support = rules::checkSupport(script.faces.first());
    ASSERT_FALSE(support.abilities.isEmpty());
    EXPECT_TRUE(support.abilities.first().supported) << support.abilities.first().reasons.join(",").toStdString();
}

TEST_F(GuffTest, EachOwnerExilesANonlandCardAndCastsItFreeActivePlayerFirst)
{
    startGame();
    ASSERT_EQ(castGuff(), Response::RespOk) << refusal.toStdString();
    ASSERT_NE(game->getPendingResolve(), nullptr) << "each owner is asked whether to cast";
    EXPECT_EQ(game->getPendingResolve()->responderId, players[0]->getPlayerId()) << "the active player first";
    EXPECT_EQ(answer(true), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->responderId, players[1]->getPlayerId());
    EXPECT_EQ(answer(true), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    // The free casts are on the stack, the targets went to the libraries, and nothing stays exiled.
    EXPECT_EQ(countNamed(players[0], ZoneNames::STACK, "Test Alpha"), 1);
    EXPECT_EQ(countNamed(players[1], ZoneNames::STACK, "Test Beta"), 1);
    EXPECT_EQ(countNamed(players[0], ZoneNames::TABLE, "Test Alpha"), 0);
    EXPECT_EQ(countNamed(players[1], ZoneNames::TABLE, "Test Beta"), 0);
    EXPECT_EQ(zone(players[0], ZoneNames::EXILE)->getCards().size(), 0);
    EXPECT_EQ(zone(players[1], ZoneNames::EXILE)->getCards().size(), 0);
}

TEST_F(GuffTest, ADeclinedCardStaysExiled)
{
    startGame();
    ASSERT_EQ(castGuff(), Response::RespOk) << refusal.toStdString();
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(answer(false), Response::RespOk); // the active player declines
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(answer(true), Response::RespOk);
    EXPECT_EQ(countNamed(players[0], ZoneNames::EXILE, "Test Alpha"), 1);
    EXPECT_EQ(countNamed(players[0], ZoneNames::STACK, "Test Alpha"), 0);
    EXPECT_EQ(countNamed(players[1], ZoneNames::STACK, "Test Beta"), 1);
}

TEST_F(GuffTest, UndoWhileAskedPutsEveryCardBack)
{
    startGame();
    const int alphaBefore = countNamed(players[0], ZoneNames::DECK, "Test Alpha");
    const int betaBefore = countNamed(players[1], ZoneNames::DECK, "Test Beta");
    ASSERT_EQ(castGuff(), Response::RespOk) << refusal.toStdString();
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(answer(true), Response::RespOk); // the first free cast is on the stack, the second is still asked
    ASSERT_NE(game->getPendingResolve(), nullptr);
    undo();
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(countNamed(players[0], ZoneNames::STACK, "Test Alpha"), 0);
    EXPECT_EQ(countNamed(players[1], ZoneNames::STACK, "Test Beta"), 0);
    EXPECT_EQ(countNamed(players[0], ZoneNames::TABLE, "Test Alpha"), 1);
    EXPECT_EQ(countNamed(players[1], ZoneNames::TABLE, "Test Beta"), 1);
    EXPECT_EQ(countNamed(players[1], ZoneNames::STACK, "Guff Rewrites History"), 1);
    EXPECT_EQ(zone(players[0], ZoneNames::EXILE)->getCards().size(), 0);
    EXPECT_EQ(zone(players[1], ZoneNames::EXILE)->getCards().size(), 0);
    EXPECT_EQ(countNamed(players[0], ZoneNames::DECK, "Test Alpha"),
              alphaBefore - 1); // castGuff() draws the bear out of the deck
    EXPECT_EQ(countNamed(players[1], ZoneNames::DECK, "Test Beta"), betaBefore - 1);
}
