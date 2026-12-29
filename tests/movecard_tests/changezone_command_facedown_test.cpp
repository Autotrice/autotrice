/** @file changezone_command_facedown_test.cpp
 *  @brief Q2c: Effect self-exile from the command zone and ExileFaceDown moves.
 *         Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_effect_statics.h"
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
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_move_card.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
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
    {"trinket", "Name:Test Trinket\nManaCost:1\nTypes:Artifact\n"},
    // Form 1: an Effect's static trigger exiles the Effect itself. Its triggers are in the command zone by
    // default, so TriggerZones$ Command is not written.
    {"hush", "Name:Test Hush\nManaCost:1 W\nTypes:Sorcery\nA:SP$ Effect | Triggers$ Cast | Duration$ EOT\n"
             "SVar:Cast:Mode$ SpellCast | ValidActivatingPlayer$ You | Execute$ Gone | Static$ True\n"
             "SVar:Gone:DB$ ChangeZone | Defined$ Self | Origin$ Command | Destination$ Exile\n"},
    // Form 2: a hand pick that exiles the card face down.
    {"cloister", "Name:Test Cloister\nManaCost:1\nTypes:Sorcery\n"
                 "A:SP$ ChangeZone | Origin$ Hand | Destination$ Exile | ChangeType$ Card | ExileFaceDown$ True | "
                 "Mandatory$ True\n"},
    // Form 2: a library search that exiles the card face down.
    {"broodlord", "Name:Test Broodlord\nManaCost:1\nTypes:Sorcery\n"
                  "A:SP$ ChangeZone | Origin$ Library | Destination$ Exile | ChangeType$ Card | ChangeNum$ 1 | "
                  "ExileFaceDown$ True | Mandatory$ True\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 16; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 4; ++i) {
        deck.addCard("Test Trinket", "main");
        deck.addCard("Test Hush", "main");
        deck.addCard("Test Cloister", "main");
        deck.addCard("Test Broodlord", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ChangezoneCommandFacedownTest : public ::testing::Test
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

    /// Answers the open prompt with its first option.
    void answerFirst(Server_Player *chooser, GameEventStorage &ges)
    {
        const PendingResolve *prompt = game->getPendingResolve();
        ASSERT_NE(prompt, nullptr);
        ASSERT_FALSE(prompt->spec.options.isEmpty());
        Command_PromptResponse cmd;
        cmd.set_prompt_id(prompt->promptId);
        cmd.add_option(0);
        ResponseContainer rc(0);
        ASSERT_EQ(chooser->cmdPromptResponse(cmd, rc, ges), Response::RespOk);
    }

    ResponseContainer commandRc{0};

    Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        GameEventStorage ges;
        const Response::ResponseCode response = player->processGameCommand(command, commandRc, ges);
        ges.sendToGame(game);
        return response;
    }

    /// A real move command, as a client sends it (a cast when it goes from the hand to the stack).
    Response::ResponseCode moveCmd(Server_Player *player, Server_Card *card, const char *from, const char *to)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(from);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(to);
        cmd->set_x(0);
        cmd->set_y(0);
        return send(player, command);
    }

    Response::ResponseCode undoCmd(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_UndoResolve::ext);
        return send(player, command);
    }

    static QString noticeText(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                return QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
            }
        }
        return {};
    }

    /// The table does not learn what was exiled face down: the public move event carries no card name and says the
    /// card is face down.
    static void expectExileHiddenFromOthers(const GameEventStorage &ges)
    {
        int othersMoves = 0;
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (!event.HasExtension(Event_MoveCard::ext)) {
                continue;
            }
            const Event_MoveCard &move = event.GetExtension(Event_MoveCard::ext);
            if (move.target_zone() != ZoneNames::EXILE ||
                !item->getRecipients().testFlag(GameEventStorageItem::SendToOthers)) {
                continue;
            }
            ++othersMoves;
            EXPECT_TRUE(move.face_down());
            EXPECT_TRUE(move.card_name().empty());
        }
        EXPECT_GT(othersMoves, 0);
    }
};

TEST_F(ChangezoneCommandFacedownTest, StaticSelfExileEndsTheEffectWithoutTriggerZones)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Hush", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << noticeText(ges).toStdString();
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    const int id = game->getEffectStatics().first().id;

    // Another player's cast is not "you cast".
    ASSERT_EQ(moveCmd(players[1], put(players[1], "Test Trinket", ZoneNames::HAND), ZoneNames::HAND, ZoneNames::STACK),
              Response::RespOk);
    EXPECT_EQ(game->getEffectStatics().size(), 1);

    // The caster's own cast ends the Effect in that command; undo puts the same Effect back.
    ASSERT_EQ(moveCmd(players[0], put(players[0], "Test Trinket", ZoneNames::HAND), ZoneNames::HAND, ZoneNames::STACK),
              Response::RespOk);
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    EXPECT_EQ(game->getEffectStatics().first().id, id);
}

TEST_F(ChangezoneCommandFacedownTest, HandPickExilesFaceDownAndUndoReturnsIt)
{
    startGame();
    // Two cards in hand: the pick asks which one.
    ASSERT_NE(put(players[0], "Test Bear", ZoneNames::HAND), nullptr);
    ASSERT_NE(put(players[0], "Test Bear", ZoneNames::HAND), nullptr);
    Server_Card *spell = put(players[0], "Test Cloister", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    const int handBefore = zone(players[0], ZoneNames::HAND)->getCards().size();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);

    GameEventStorage answer;
    answerFirst(players[0], answer);
    const QList<Server_Card *> exiled = zone(players[0], ZoneNames::EXILE)->getCards();
    ASSERT_EQ(exiled.size(), 1);
    EXPECT_TRUE(exiled.first()->getFaceDown());
    EXPECT_FALSE(exiled.first()->getName().isEmpty()); // the owner still knows it
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), handBefore - 1);
    expectExileHiddenFromOthers(answer);

    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_TRUE(zone(players[0], ZoneNames::EXILE)->getCards().isEmpty());
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), handBefore);
}

TEST_F(ChangezoneCommandFacedownTest, LibrarySearchExilesFaceDown)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Broodlord", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);

    GameEventStorage answer;
    answerFirst(players[0], answer);
    const QList<Server_Card *> exiled = zone(players[0], ZoneNames::EXILE)->getCards();
    ASSERT_EQ(exiled.size(), 1);
    EXPECT_TRUE(exiled.first()->getFaceDown());
    expectExileHiddenFromOthers(answer);
    // The search is public but the card is not: the notice does not name it.
    const QString notice = noticeText(answer);
    EXPECT_FALSE(notice.isEmpty());
    EXPECT_FALSE(notice.contains(exiled.first()->getName()));
}

TEST_F(ChangezoneCommandFacedownTest, AutomationOffMovesNothing)
{
    startGame(false, false);
    Server_Card *spell = put(players[0], "Test Cloister", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    EXPECT_EQ(resolve(players[0], spell, ges), Response::RespFunctionNotAllowed);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(zone(players[0], ZoneNames::EXILE)->getCards().isEmpty());
}

} // namespace
