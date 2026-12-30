/** @file t8_773_setstate_reveal_and_faces_test.cpp
 *  @brief SetState Mode$ TurnFaceUp (face-down trigger effect)
 *         Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_prompt.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_flip_card.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_reveal_cards.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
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

int gRevealEvents = 0;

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
    void sendProtocolItem(const GameEventContainer &container) override
    {
        for (const GameEvent &event : container.event_list()) {
            if (event.HasExtension(Event_RevealCards::ext)) {
                ++gRevealEvents;
            }
        }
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
    {"unmask",
     "Name:Test Unmask\nManaCost:1 U\nTypes:Instant\nA:SP$ SetState | ValidTgts$ Creature | Mode$ TurnFaceUp\n"},
    {"peek",
     "Name:Test Peek\nManaCost:1 U\nTypes:Instant\nA:SP$ SetState | ValidTgts$ Card.faceDown | Mode$ TurnFaceUp | "
     "RevealFirst$ True | ValidNewFace$ Creature\n"},
    {"peekmay",
     "Name:Test Peek May\nManaCost:1 U\nTypes:Instant\nA:SP$ SetState | ValidTgts$ Card.faceDown | Mode$ TurnFaceUp | "
     "Optional$ True | RevealFirst$ True | ValidNewFace$ Creature\n"},
    {"relic", "Name:Test Relic\nManaCost:2\nTypes:Artifact\n"},
    {"wall",
     "Name:Test Wall\nManaCost:1 U\nTypes:Creature Wall\nPT:0/5\n"
     "T:Mode$ TurnFaceUp | ValidCard$ Card.Self | Execute$ TrigDraw | TriggerDescription$ When turned up, draw.\n"
     "SVar:TrigDraw:DB$ Draw | NumCards$ 1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Test Bear", "main");
        deck.addCard("Test Unmask", "main");
        deck.addCard("Test Wall", "main");
        deck.addCard("Test Peek", "main");
        deck.addCard("Test Peek May", "main");
        deck.addCard("Test Relic", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class RevealFaceTest : public ::testing::Test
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
        gRevealEvents = 0;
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

    template <typename Command> Response::ResponseCode send(Server_Player *player, const Command &cmd)
    {
        GameCommand command;
        command.MutableExtension(Command::ext)->CopyFrom(cmd);
        ResponseContainer rc(0);
        GameEventStorage ges;
        const Response::ResponseCode code = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return code;
    }

    Response::ResponseCode castAt(Server_Player *caster, const QString &spellName, const Server_Card *target)
    {
        Server_Card *spell = put(caster, spellName, ZoneNames::STACK);
        Command_CreateArrow cmd;
        cmd.set_start_player_id(caster->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(ZoneNames::TABLE);
        cmd.set_target_card_id(target->getId());
        EXPECT_EQ(send(caster, cmd), Response::RespOk);
        Command_ResolveCard rcmd;
        rcmd.set_card_id(spell->getId());
        return send(caster, rcmd);
    }

    /// Answers the open prompt with option @p index.
    void answer(Server_Player *player, int index)
    {
        const PendingResolve *prompt = game->getPendingResolve();
        ASSERT_NE(prompt, nullptr);
        Command_PromptResponse cmd;
        cmd.set_prompt_id(prompt->promptId);
        cmd.add_option(index);
        EXPECT_EQ(send(player, cmd), Response::RespOk);
    }

    static int offers(Server_Player *player)
    {
        int n = 0;
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            n += card->isOfferedTrigger() ? 1 : 0;
        }
        return n;
    }

    Server_Card *faceDownWall(Server_Player *owner, const char *name = "Test Wall")
    {
        Server_Card *wall = put(owner, name);
        Command_FlipCard flip;
        flip.set_zone(ZoneNames::TABLE);
        flip.set_card_id(wall->getId());
        flip.set_face_down(true);
        EXPECT_EQ(send(owner, flip), Response::RespOk);
        EXPECT_TRUE(wall->getFaceDown());
        return wall;
    }
};

TEST_F(RevealFaceTest, TheRevealAndNewFaceKeysAreRead)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("AB$ SetState | ValidTgts$ Card.faceDown | Cost$ 1 G | Mode$ "
                                                    "TurnFaceUp | Optional$ True | RevealFirst$ True | "
                                                    "ValidNewFace$ Creature")),
              QStringList{});
    // Only turning a permanent face up reads them, and only the true reveal.
    EXPECT_NE(checkAbilityLink(ScriptAbility::parse("DB$ SetState | ValidTgts$ Creature | Mode$ Transform | "
                                                    "RevealFirst$ True")),
              QStringList{});
    EXPECT_NE(checkAbilityLink(ScriptAbility::parse("DB$ SetState | ValidTgts$ Creature | Mode$ Transform | "
                                                    "ValidNewFace$ Creature")),
              QStringList{});
    EXPECT_NE(checkAbilityLink(ScriptAbility::parse("DB$ SetState | ValidTgts$ Card.faceDown | Mode$ TurnFaceUp | "
                                                    "RevealFirst$ False")),
              QStringList{});
    // MinAmount belongs to the Choices form and stays manual here.
    EXPECT_NE(checkAbilityLink(ScriptAbility::parse("DB$ SetState | ValidTgts$ Card.faceDown | Mode$ TurnFaceUp | "
                                                    "MinAmount$ 0")),
              QStringList{});
}

TEST_F(RevealFaceTest, ACreatureCardIsRevealedAndTurnedUpAndUndoTurnsItDown)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *wall = faceDownWall(p);
    ASSERT_EQ(castAt(p, "Test Peek", wall), Response::RespOk);
    EXPECT_FALSE(wall->getFaceDown());
    EXPECT_EQ(offers(p), 1);
    ASSERT_EQ(send(p, Command_UndoResolve()), Response::RespOk);
    EXPECT_TRUE(wall->getFaceDown());
}

TEST_F(RevealFaceTest, ANonCreatureCardStaysFaceDownAfterTheReveal)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *relic = faceDownWall(p, "Test Relic");
    ASSERT_EQ(castAt(p, "Test Peek", relic), Response::RespOk);
    EXPECT_TRUE(relic->getFaceDown());
    EXPECT_EQ(offers(p), 0);
}

TEST_F(RevealFaceTest, TheOptionalTurnUpWaitsForTheAnswer)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *wall = faceDownWall(p);
    ASSERT_EQ(castAt(p, "Test Peek May", wall), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    // The card is shown before the caster is asked whether to turn it up.
    EXPECT_GE(gRevealEvents, 1);
    EXPECT_TRUE(wall->getFaceDown());
    answer(p, 0); // yes
    EXPECT_FALSE(wall->getFaceDown());
    ASSERT_EQ(send(p, Command_UndoResolve()), Response::RespOk);
    EXPECT_TRUE(wall->getFaceDown());
}

TEST_F(RevealFaceTest, AnOpponentsFaceDownCreatureIsRevealedThenAskedAboutByTheCaster)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *wall = faceDownWall(players[1]);
    ASSERT_EQ(castAt(p, "Test Peek May", wall), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->responderId, p->getPlayerId());
    EXPECT_GE(gRevealEvents, 1);
    EXPECT_TRUE(wall->getFaceDown());
    answer(p, 0);
    EXPECT_FALSE(wall->getFaceDown());
    ASSERT_EQ(send(p, Command_UndoResolve()), Response::RespOk);
    EXPECT_TRUE(wall->getFaceDown());
}

TEST_F(RevealFaceTest, ANonCreatureIsRevealedButNeverAsked)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *relic = faceDownWall(p, "Test Relic");
    ASSERT_EQ(castAt(p, "Test Peek May", relic), Response::RespOk);
    EXPECT_GE(gRevealEvents, 1);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(relic->getFaceDown());
}

TEST_F(RevealFaceTest, DecliningTheOptionalTurnUpLeavesItFaceDown)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *wall = faceDownWall(p);
    ASSERT_EQ(castAt(p, "Test Peek May", wall), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    answer(p, 1); // no
    EXPECT_TRUE(wall->getFaceDown());
    EXPECT_EQ(offers(p), 0);
}

} // namespace
