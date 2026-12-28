/** @file draw_then_land_test.cpp
 *  @brief ChangeZone `DefinedPlayer$ Player` from the hand with `RememberChanged$`, and `Draw | Defined$
 * OppNonRememberedOwner`: each player may put a land, the opponents who did not draw; the caster may put the card the
 * earlier draw gives them.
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
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>


namespace
{

class LowestRng : public RNG_Abstract
{
public:
    int calls = 0; ///< how often something drew a number (a shuffle draws one per card)
    unsigned int rand(int min, int) override
    {
        ++calls;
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
    {"forest", "Name:Test Forest\nTypes:Basic Land Forest\n"},
    // The chain of an "each player may put a land, then each opponent who didn't draws" trigger, as a sorcery.
    {"feast", "Name:Test Feast\nManaCost:1 G\nTypes:Sorcery\n"
              "A:SP$ Draw | Defined$ You | NumCards$ 1 | SubAbility$ EachPlayLand\n"
              "SVar:EachPlayLand:DB$ ChangeZone | Origin$ Hand | Destination$ Battlefield | ChangeType$ Land | "
              "DefinedPlayer$ Player | ChangeNum$ 1 | RememberChanged$ True | SubAbility$ DrawAbstainers\n"
              "SVar:DrawAbstainers:DB$ Draw | Defined$ OppNonRememberedOwner | SubAbility$ DBCleanup\n"
              "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"},
};

/// The real script, read from the Forge cardsfolder (skipped when FORGE_CARDSFOLDER is not set).
QString realScript(const QString &relative)
{
    const QString folder = qEnvironmentVariable("FORGE_CARDSFOLDER");
    QFile file(folder + QLatin1Char('/') + relative);
    return !folder.isEmpty() && file.open(QIODevice::ReadOnly | QIODevice::Text) ? QString::fromUtf8(file.readAll())
                                                                                 : QString();
}

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Feast", "Test Forest"}) {
        for (int i = 0; i < 4; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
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

class DrawThenLandTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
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

    void startGame()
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
                          .commanderRules = false,
                          .automateCardEffects = true};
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

    /// Moves the first card called @p name from the library to @p zone.
    static Server_Card *put(Server_Player *player, const QString &name, const char *zone)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *to = player->getZones().value(zone);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, to, 0, 0), Response::RespOk);
                return to->getCards().last();
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static int count(Server_Player *player, const char *zone)
    {
        return int(player->getZones().value(zone)->getCards().size());
    }

    /// Answers the open question as @p player (the first option, or none), leaving the next question in @p next.
    static void answer(Server_Player *player, const Event_PromptRequest &request, bool take, Event_PromptRequest *next)
    {
        Command_PromptResponse reply;
        reply.set_prompt_id(request.prompt().prompt_id());
        if (take) {
            reply.add_option(0);
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(player->cmdPromptResponse(reply, rc, ges), Response::RespOk);
        if (next) {
            *next = requestOf(ges);
        }
    }
};

} // namespace

TEST_F(DrawThenLandTest, SupportCheck)
{
    const auto lookup = server.library.find(QStringLiteral("Test Feast"));
    ASSERT_TRUE(lookup);
    for (const rules::AbilitySupport &ability : rules::checkSupport(lookup.script->faces[lookup.face]).abilities) {
        EXPECT_TRUE(ability.supported) << ability.reasons.join(',').toStdString();
    }
    server.library.addScript(QStringLiteral("nobody"), "Name:Test Nobody\nManaCost:1\nTypes:Sorcery\n"
                                                       "A:SP$ Draw | Defined$ OppNonRememberedOwner\n");
    const auto bare = server.library.find(QStringLiteral("Test Nobody"));
    ASSERT_TRUE(bare);
    EXPECT_FALSE(rules::checkSupport(bare.script->faces[bare.face]).abilities.first().supported);
    // The real printed trigger, when the Forge cardsfolder is available.
    const QString real = realScript(QStringLiteral("k/kynaios_and_tiro_of_meletis.txt"));
    if (!real.isEmpty()) {
        server.library.addScript(QStringLiteral("real"), real);
        const auto printed = server.library.find(QStringLiteral("Kynaios and Tiro of Meletis"));
        ASSERT_TRUE(printed);
        const rules::FaceSupport support = rules::checkSupport(printed.script->faces[printed.face]);
        EXPECT_FALSE(support.abilities.isEmpty());
        for (const rules::AbilitySupport &ability : support.abilities) {
            EXPECT_TRUE(ability.supported) << ability.reasons.join(',').toStdString();
        }
    }
}

TEST_F(DrawThenLandTest, EachPlayerMayPutALandAndOpponentsWhoDidNotDraw)
{
    startGame();
    // The caster's only land is the card on top of the library, so it is offered only as the planned draw.
    Server_Card *top = put(players[0], QStringLiteral("Test Forest"), ZoneNames::HAND);
    {
        CardToMove move;
        move.set_card_id(top->getId());
        GameEventStorage ges;
        ASSERT_EQ(players[0]->moveCard(ges, players[0]->getZones().value(ZoneNames::HAND), {&move},
                                       players[0]->getZones().value(ZoneNames::DECK), 0, 0),
                  Response::RespOk);
    }
    ASSERT_EQ(players[0]->getZones().value(ZoneNames::DECK)->getCards().first()->getName(),
              QLatin1String("Test Forest"));
    put(players[1], QStringLiteral("Test Forest"), ZoneNames::HAND);
    put(players[2], QStringLiteral("Test Forest"), ZoneNames::HAND);
    Server_Card *spell = put(players[0], QStringLiteral("Test Feast"), ZoneNames::STACK);

    Command_ResolveCard cmd;
    cmd.set_card_id(spell->getId());
    ResponseContainer rc(0);
    GameEventStorage asked;
    ASSERT_EQ(players[0]->cmdResolveCard(cmd, rc, asked), Response::RespOk);
    Event_PromptRequest request = requestOf(asked);
    ASSERT_EQ(request.prompt().options_size(), 1);
    EXPECT_EQ(count(players[0], ZoneNames::HAND), 0) << "nothing moves until everyone has answered";

    Event_PromptRequest second;
    answer(players[0], request, true, &second); // the caster puts the drawn land
    Event_PromptRequest third;
    answer(players[1], second, true, &third);  // the first opponent puts one too
    answer(players[2], third, false, nullptr); // the second declines

    EXPECT_EQ(count(players[0], ZoneNames::TABLE), 1);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE), 1);
    EXPECT_EQ(count(players[2], ZoneNames::TABLE), 0);
    EXPECT_EQ(count(players[0], ZoneNames::HAND), 0);
    EXPECT_EQ(count(players[1], ZoneNames::HAND), 0) << "put a land: no card";
    EXPECT_EQ(count(players[2], ZoneNames::HAND), 2) << "declined: draws";

    Command_UndoResolve undo;
    GameEventStorage undone;
    ASSERT_EQ(players[0]->cmdUndoResolve(undo, rc, undone), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE), 0);
    EXPECT_EQ(count(players[1], ZoneNames::HAND), 1);
    EXPECT_EQ(count(players[2], ZoneNames::HAND), 1);
}
