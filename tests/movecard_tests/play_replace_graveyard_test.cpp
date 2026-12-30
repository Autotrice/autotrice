/** @file play_replace_graveyard_test.cpp
 *  @brief PLAY-REPLACE-GRAVEYARD: a Play with ReplaceGraveyard$ Exile exiles the spell it cast instead of
 *         graveyarding it; the flag clears on any other move, and the Play undo restores it. Made-up scripts only.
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
#include <QProcessEnvironment>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_query_valid_targets.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/response_valid_targets.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/flow_spec.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (this test is in grouped-tests.cmake).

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

const char *const kScripts[][2] = {
    {"replay", "Name:Test Replay\nManaCost:U\nTypes:Sorcery\n"
               "A:SP$ Play | Valid$ Card.YouOwn | ValidZone$ Graveyard | ValidSA$ Spell | WithoutManaCost$ True | "
               "ReplaceGraveyard$ Exile\n"},
    {"two_drop", "Name:Test Two Drop\nManaCost:1 U\nTypes:Sorcery\nA:SP$ Draw | NumCards$ 1\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

QString cardsFolder()
{
    QString root = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    if (!root.isEmpty() && QFile::exists(root + QStringLiteral("/forge-gui/res/cardsfolder"))) {
        root += QStringLiteral("/forge-gui/res/cardsfolder");
    }
    return root;
}

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Replay", "Test Two Drop"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

Event_PromptRequest promptRequestOf(const GameEventStorage &ges)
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

class PlayReplaceGraveyardTest : public ::testing::Test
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
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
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

    void startGame(bool automate)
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

    static Server_Card *moveFromDeck(Server_Player *player, const QString &name, const QString &destZoneName)
    {
        for (const char *fromName : {ZoneNames::DECK, ZoneNames::HAND}) {
            Server_CardZone *from = player->getZones().value(fromName);
            Server_CardZone *dest = player->getZones().value(destZoneName);
            if (from == dest) {
                continue;
            }
            const QList<Server_Card *> cards = from->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() == name) {
                    CardToMove move;
                    move.set_card_id(i);
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, from, {&move}, dest, dest->getCards().size(), 0), Response::RespOk);
                    return dest->getCards().last();
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static Response::ResponseCode resolveCard(Server_Player *caster, const Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        return caster->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode
    answerPrompt(Server_Player *responder, int promptId, unsigned optionIndex, GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(promptId);
        cmd.add_option(optionIndex);
        ResponseContainer rc(0);
        return responder->cmdPromptResponse(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *caster)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return caster->cmdUndoResolve(cmd, rc, ges);
    }

    static bool inZone(Server_Player *player, const char *zoneName, const QString &name)
    {
        for (const Server_Card *c : player->getZones().value(zoneName)->getCards()) {
            if (c->getName() == name) {
                return true;
            }
        }
        return false;
    }
};

TEST(PlayReplaceGraveyardSupport, OnlyExileOnTheCastCardIsAutomated)
{
    auto reasons = [](const char *line) {
        const rules::CardScript script =
            rules::CardScript::parse(QStringLiteral("Name:T\nManaCost:U\nTypes:Sorcery\n") + QString::fromLatin1(line));
        return rules::checkSupport(script.faces.first()).abilities.first().reasons;
    };
    const QString base =
        "A:SP$ Play | Valid$ Card.YouOwn | ValidZone$ Graveyard | ValidSA$ Spell | WithoutManaCost$ True";
    EXPECT_TRUE(reasons((base + " | ReplaceGraveyard$ Exile\n").toLatin1()).isEmpty());
    EXPECT_FALSE(reasons((base + " | ReplaceGraveyard$ True\n").toLatin1()).isEmpty());
    // The narrowed form is read per cast card now; an unreadable selector still stays manual.
    EXPECT_TRUE(reasons((base + " | ReplaceGraveyard$ Exile | ReplaceGraveyardValid$ Instant\n").toLatin1()).isEmpty());
    EXPECT_FALSE(reasons((base + " | ReplaceGraveyardValid$ Instant\n").toLatin1()).isEmpty());
    EXPECT_FALSE(
        reasons((base + " | ReplaceGraveyard$ Exile | ReplaceGraveyardValid$ Card.NotedForArcaneSavant\n").toLatin1())
            .isEmpty());
}

TEST_F(PlayReplaceGraveyardTest, CastSpellIsExiledOnResolveAndUndoRestores)
{
    startGame(true);
    Server_Player *me = players[0];
    Server_Card *two = moveFromDeck(me, "Test Two Drop", ZoneNames::GRAVE);
    ASSERT_NE(two, nullptr);
    Server_Card *replay = moveFromDeck(me, "Test Replay", ZoneNames::STACK);
    ASSERT_NE(replay, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolveCard(me, replay, ges), Response::RespOk);
    const Event_PromptRequest req = promptRequestOf(ges);
    if (req.has_prompt()) {
        GameEventStorage answerGes;
        ASSERT_EQ(answerPrompt(me, req.prompt().prompt_id(), 0, answerGes), Response::RespOk);
    }
    Server_Card *cast = nullptr;
    for (Server_Card *c : me->getZones().value(ZoneNames::STACK)->getCards()) {
        if (c->getName() == "Test Two Drop") {
            cast = c;
        }
    }
    ASSERT_NE(cast, nullptr);
    EXPECT_TRUE(cast->getExileInsteadOfGrave());

    GameEventStorage resolveGes;
    ASSERT_EQ(resolveCard(me, cast, resolveGes), Response::RespOk);
    EXPECT_TRUE(inZone(me, ZoneNames::EXILE, "Test Two Drop"));
    EXPECT_FALSE(inZone(me, ZoneNames::GRAVE, "Test Two Drop"));
    for (const Server_Card *c : me->getZones().value(ZoneNames::EXILE)->getCards()) {
        EXPECT_FALSE(c->getExileInsteadOfGrave());
    }

    ASSERT_EQ(undoResolve(me), Response::RespOk);
    EXPECT_TRUE(inZone(me, ZoneNames::STACK, "Test Two Drop"));
    ASSERT_EQ(undoResolve(me), Response::RespOk);
    EXPECT_TRUE(inZone(me, ZoneNames::GRAVE, "Test Two Drop"));
    for (const Server_Card *c : me->getZones().value(ZoneNames::GRAVE)->getCards()) {
        EXPECT_FALSE(c->getExileInsteadOfGrave());
    }
}

TEST_F(PlayReplaceGraveyardTest, MovingTheSpellElsewhereClearsTheFlag)
{
    startGame(true);
    Server_Player *me = players[0];
    moveFromDeck(me, "Test Two Drop", ZoneNames::GRAVE);
    Server_Card *replay = moveFromDeck(me, "Test Replay", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolveCard(me, replay, ges), Response::RespOk);
    const Event_PromptRequest req = promptRequestOf(ges);
    if (req.has_prompt()) {
        GameEventStorage answerGes;
        ASSERT_EQ(answerPrompt(me, req.prompt().prompt_id(), 0, answerGes), Response::RespOk);
    }
    Server_CardZone *stack = me->getZones().value(ZoneNames::STACK);
    Server_Card *cast = nullptr;
    for (Server_Card *c : stack->getCards()) {
        if (c->getName() == "Test Two Drop") {
            cast = c;
        }
    }
    ASSERT_NE(cast, nullptr);
    ASSERT_TRUE(cast->getExileInsteadOfGrave());
    // Countered by hand: it goes to the graveyard, and the flag does not outlive the stack.
    CardToMove move;
    move.set_card_id(cast->getId());
    GameEventStorage moveGes;
    ASSERT_EQ(me->moveCard(moveGes, stack, {&move}, me->getZones().value(ZoneNames::GRAVE), 0, 0), Response::RespOk);
    EXPECT_TRUE(inZone(me, ZoneNames::GRAVE, "Test Two Drop"));
    for (const Server_Card *c : me->getZones().value(ZoneNames::GRAVE)->getCards()) {
        EXPECT_FALSE(c->getExileInsteadOfGrave());
    }
}

} // namespace
