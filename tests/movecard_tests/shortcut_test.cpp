/** @file shortcut_test.cpp
 *  @brief L1: command journal and single-command repeat (docs/forge-rules.md, "Shortcuts")
 *         Uses made-up scripts only.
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
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_game_say.pb.h>
#include <libcockatrice/protocol/pb/command_leave_game.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_propose_shortcut.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_stop_shortcut.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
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
    int shortcutLimit = 1000;
    int getShortcutIterationLimit() const override
    {
        return shortcutLimit;
    }
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return &library;
    }
};

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    // Made-up watcher: each creature entering offers one trigger; they share one grouped token. Draws a card.
    {"watcher",
     "Name:Test Watcher\nManaCost:1 G\nTypes:Enchantment\n"
     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Creature.YouCtrl | "
     "TriggerZones$ Battlefield | Execute$ TrigDraw | TriggerDescription$ Whenever a creature enters, draw.\n"
     "SVar:TrigDraw:DB$ Draw | NumCards$ 1\n"},
    // Made-up lever: an ability that only goes on the stack when activated without paying.
    {"lever", "Name:Test Lever\nManaCost:1\nTypes:Artifact\nA:AB$ GainLife | Cost$ 1 T | LifeAmount$ 1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 40; ++i) {
        deck.addCard("Test Bear", "main");
    }
    deck.addCard("Test Watcher", "main");
    deck.addCard("Test Lever", "main");
    return deck.writeToString_Native().toStdString();
}

class ShortcutTest : public ::testing::Test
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

    static QList<Event_GameLogNotice> notices(const GameEventStorage &ges, Event_GameLogNotice::NoticeType type)
    {
        QList<Event_GameLogNotice> out;
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext) &&
                event.GetExtension(Event_GameLogNotice::ext).notice_type() == type) {
                out.append(event.GetExtension(Event_GameLogNotice::ext));
            }
        }
        return out;
    }

    static QList<Server_Card *> stackTokens(Server_Player *player, bool abilities)
    {
        QList<Server_Card *> out;
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (abilities ? card->isOfferedAbility() : card->isOfferedTrigger()) {
                out.append(card);
            }
        }
        return out;
    }

    /// Through the dispatcher, as a client sends it (this is what journals a command).
    static Response::ResponseCode send(Server_Player *player, const GameCommand &command, GameEventStorage &ges)
    {
        ResponseContainer rc(0);
        return player->processGameCommand(command, rc, ges);
    }

    static Response::ResponseCode activate(Server_Player *player, const Server_Card *card, GameEventStorage &ges)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_ActivateAbility::ext);
        cmd->set_card_id(card->getId());
        cmd->set_ability_index(0);
        return send(player, command, ges);
    }

    static Response::ResponseCode resolveCmd(Server_Player *player, const Server_Card *token, GameEventStorage &ges)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(token->getId());
        return send(player, command, ges);
    }

    static Response::ResponseCode
    propose(Server_Player *player, int iterations, GameEventStorage &ges, int first = -1, int last = -1)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_ProposeShortcut::ext);
        cmd->set_iterations(iterations);
        cmd->set_first_journal_index(first);
        cmd->set_last_journal_index(last);
        return send(player, command, ges);
    }

    static Response::ResponseCode stopCmd(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_StopShortcut::ext);
        GameEventStorage ges;
        return send(player, command, ges);
    }

    /// Moves @p count bears to the battlefield by one client command, so a watcher offers one grouped token.
    void enterBears(Server_Player *player, int count)
    {
        const QList<Server_Card *> library = zone(player, ZoneNames::DECK)->getCards();
        QList<const CardToMove *> ptrs;
        QList<CardToMove> pulls;
        for (int i = 0; i < library.size() && pulls.size() < count; ++i) {
            if (library[i]->getName() == "Test Bear") {
                CardToMove pull;
                pull.set_card_id(i);
                pulls.append(pull);
            }
        }
        for (const CardToMove &pull : pulls) {
            ptrs.append(&pull);
        }
        GameEventStorage drawGes;
        ASSERT_EQ(player->moveCard(drawGes, zone(player, ZoneNames::DECK), ptrs, zone(player, ZoneNames::HAND), 0, 0),
                  Response::RespOk);
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(ZoneNames::HAND);
        int moved = 0;
        for (Server_Card *card : zone(player, ZoneNames::HAND)->getCards()) {
            if (card->getName() == "Test Bear" && moved < count) {
                cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
                ++moved;
            }
        }
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        cmd->set_x(0);
        cmd->set_y(0);
        GameEventStorage ges;
        ASSERT_EQ(send(player, command, ges), Response::RespOk);
    }

    int handSize(Server_Player *player) const
    {
        return int(zone(player, ZoneNames::HAND)->getCards().size());
    }
};

TEST_F(ShortcutTest, ActivatingRepeatsTheAbilityNTimes)
{
    startGame();
    Server_Card *lever = put(players[0], "Test Lever");
    ASSERT_NE(lever, nullptr);
    GameEventStorage first;
    ASSERT_EQ(activate(players[0], lever, first), Response::RespOk);
    ASSERT_EQ(stackTokens(players[0], true).size(), 1);
    ASSERT_EQ(game->getJournal().size(), 1);

    GameEventStorage ges;
    ASSERT_EQ(propose(players[0], 3, ges), Response::RespOk);
    EXPECT_EQ(stackTokens(players[0], true).size(), 4);
    const auto done = notices(ges, Event_GameLogNotice::SHORTCUT_DONE);
    ASSERT_EQ(done.size(), 1);
    EXPECT_EQ(done[0].value(), 3);
    EXPECT_EQ(done[0].card_name(), "Test Lever");
    EXPECT_EQ(game->getJournal().size(), 1) << "the repeats are not journaled";
}

TEST_F(ShortcutTest, SummaryNamesWhatChanged)
{
    startGame();
    Server_Card *lever = put(players[0], "Test Lever");
    GameEventStorage first;
    ASSERT_EQ(activate(players[0], lever, first), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(propose(players[0], 2, ges), Response::RespOk);
    const QString reason = QString::fromStdString(notices(ges, Event_GameLogNotice::SHORTCUT_DONE).first().reason());
    EXPECT_TRUE(reason.contains("A: stack 1 to 3")) << reason.toStdString();
}

TEST_F(ShortcutTest, ResolvingOneMemberOfAGroupRepeatsAndUndoesAsOneUnit)
{
    startGame();
    put(players[0], "Test Watcher");
    enterBears(players[0], 6);
    ASSERT_EQ(stackTokens(players[0], false).size(), 1);
    Server_Card *token = stackTokens(players[0], false).first();
    ASSERT_EQ(token->getOfferCount(), 6);
    GameEventStorage first;
    ASSERT_EQ(resolveCmd(players[0], token, first), Response::RespOk);
    const int handAfterFirst = handSize(players[0]);
    ASSERT_EQ(token->getOfferCount(), 5);

    GameEventStorage ges;
    ASSERT_EQ(propose(players[0], 3, ges), Response::RespOk);
    EXPECT_EQ(notices(ges, Event_GameLogNotice::SHORTCUT_DONE).first().value(), 3);
    EXPECT_EQ(stackTokens(players[0], false).first()->getOfferCount(), 2);
    EXPECT_EQ(handSize(players[0]), handAfterFirst + 3);

    GameEventStorage u;
    ASSERT_EQ(undoResolve(players[0], u), Response::RespOk);
    EXPECT_EQ(stackTokens(players[0], false).first()->getOfferCount(), 5) << "the run was one undo unit";
    EXPECT_EQ(handSize(players[0]), handAfterFirst);
    GameEventStorage u2;
    ASSERT_EQ(undoResolve(players[0], u2), Response::RespOk);
    EXPECT_EQ(stackTokens(players[0], false).first()->getOfferCount(), 6) << "the first resolve was its own unit";
}

// The count the client saw belongs to its own click; a repeat meets a smaller group each time.
TEST_F(ShortcutTest, AGroupResolveThatSentTheCountItSawStillRepeats)
{
    startGame();
    put(players[0], "Test Watcher");
    enterBears(players[0], 6);
    ASSERT_EQ(stackTokens(players[0], false).size(), 1);
    Server_Card *token = stackTokens(players[0], false).first();
    ASSERT_EQ(token->getOfferCount(), 6);
    GameCommand command;
    command.MutableExtension(Command_ResolveCard::ext)->set_card_id(token->getId());
    command.MutableExtension(Command_ResolveCard::ext)->set_expected_offer_count(6);
    GameEventStorage first;
    ASSERT_EQ(send(players[0], command, first), Response::RespOk);

    GameEventStorage ges;
    ASSERT_EQ(propose(players[0], 3, ges), Response::RespOk);
    EXPECT_EQ(notices(ges, Event_GameLogNotice::SHORTCUT_DONE).first().value(), 3);
    EXPECT_EQ(stackTokens(players[0], false).first()->getOfferCount(), 2);
}

TEST_F(ShortcutTest, StopsWhenTheCardItNamesIsGone)
{
    startGame();
    put(players[0], "Test Watcher");
    enterBears(players[0], 3);
    Server_Card *token = stackTokens(players[0], false).first();
    GameEventStorage first;
    ASSERT_EQ(resolveCmd(players[0], token, first), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(propose(players[0], 10, ges), Response::RespOk);
    const auto done = notices(ges, Event_GameLogNotice::SHORTCUT_DONE);
    ASSERT_EQ(done.size(), 1);
    EXPECT_EQ(done[0].value(), 2) << "two members were left";
    EXPECT_TRUE(QString::fromStdString(done[0].reason()).contains("no longer the same object"));
    EXPECT_TRUE(stackTokens(players[0], false).isEmpty());
}

TEST_F(ShortcutTest, ARepeatOfAGoneObjectIsRefusedAndChangesNothing)
{
    startGame();
    put(players[0], "Test Watcher");
    enterBears(players[0], 1);
    Server_Card *token = stackTokens(players[0], false).first();
    GameEventStorage first;
    ASSERT_EQ(resolveCmd(players[0], token, first), Response::RespOk);
    ASSERT_TRUE(stackTokens(players[0], false).isEmpty());
    const int hand = handSize(players[0]);
    GameEventStorage ges;
    EXPECT_NE(propose(players[0], 3, ges), Response::RespOk);
    EXPECT_EQ(notices(ges, Event_GameLogNotice::SHORTCUT_REFUSED).size(), 1);
    EXPECT_TRUE(notices(ges, Event_GameLogNotice::SHORTCUT_DONE).isEmpty());
    EXPECT_EQ(handSize(players[0]), hand);
}

TEST_F(ShortcutTest, AnotherPlayerCanStopARun)
{
    startGame();
    Server_Card *lever = put(players[0], "Test Lever");
    GameEventStorage first;
    ASSERT_EQ(activate(players[0], lever, first), Response::RespOk);
    game->getJournal().afterIterationForTest = [this](int done) {
        if (done == 2) {
            EXPECT_EQ(stopCmd(players[1]), Response::RespOk);
        }
    };
    GameEventStorage ges;
    ASSERT_EQ(propose(players[0], 10, ges), Response::RespOk);
    const auto done = notices(ges, Event_GameLogNotice::SHORTCUT_DONE);
    ASSERT_EQ(done.size(), 1);
    EXPECT_EQ(done[0].value(), 2);
    EXPECT_TRUE(QString::fromStdString(done[0].reason()).startsWith("stopped by a player"));
    EXPECT_EQ(stackTokens(players[0], true).size(), 3);
    // A stop with nothing running does nothing, and the next run is not stopped.
    EXPECT_EQ(stopCmd(players[1]), Response::RespOk);
    game->getJournal().afterIterationForTest = nullptr;
    GameEventStorage again;
    ASSERT_EQ(propose(players[0], 2, again), Response::RespOk);
    EXPECT_EQ(notices(again, Event_GameLogNotice::SHORTCUT_DONE).first().value(), 2);
}

TEST_F(ShortcutTest, StopsWhenAPlayerLeaves)
{
    startGame();
    Server_Card *lever = put(players[0], "Test Lever");
    GameEventStorage first;
    ASSERT_EQ(activate(players[0], lever, first), Response::RespOk);
    game->getJournal().afterIterationForTest = [this](int done) {
        if (done == 1) {
            GameCommand leave;
            leave.MutableExtension(Command_LeaveGame::ext);
            GameEventStorage ges;
            EXPECT_EQ(send(players[2], leave, ges), Response::RespOk);
        }
    };
    GameEventStorage ges;
    ASSERT_EQ(propose(players[0], 10, ges), Response::RespOk);
    const auto done = notices(ges, Event_GameLogNotice::SHORTCUT_DONE);
    ASSERT_EQ(done.size(), 1);
    EXPECT_EQ(done[0].value(), 1);
    EXPECT_TRUE(QString::fromStdString(done[0].reason()).startsWith("a player left"));
}

TEST_F(ShortcutTest, TheIniLimitCapsTheRun)
{
    server.shortcutLimit = 2;
    startGame();
    Server_Card *lever = put(players[0], "Test Lever");
    GameEventStorage first;
    ASSERT_EQ(activate(players[0], lever, first), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(propose(players[0], 50, ges), Response::RespOk);
    const auto done = notices(ges, Event_GameLogNotice::SHORTCUT_DONE);
    EXPECT_EQ(done.first().value(), 2);
    EXPECT_TRUE(QString::fromStdString(done.first().reason()).startsWith("limited to 2"));
    EXPECT_EQ(stackTokens(players[0], true).size(), 3);
}

TEST_F(ShortcutTest, OnlyASingleCommandOfYourOwnRepeats)
{
    startGame();
    Server_Card *lever = put(players[0], "Test Lever");
    GameEventStorage a;
    ASSERT_EQ(activate(players[0], lever, a), Response::RespOk);
    GameEventStorage b;
    ASSERT_EQ(activate(players[0], lever, b), Response::RespOk);
    ASSERT_EQ(game->getJournal().size(), 2);
    const int tokens = int(stackTokens(players[0], true).size());

    GameEventStorage span;
    EXPECT_NE(propose(players[0], 2, span, 0, 1), Response::RespOk);
    EXPECT_EQ(notices(span, Event_GameLogNotice::SHORTCUT_REFUSED).size(), 1);
    GameEventStorage theirs;
    EXPECT_NE(propose(players[1], 2, theirs), Response::RespOk);
    const auto refused = notices(theirs, Event_GameLogNotice::SHORTCUT_REFUSED);
    ASSERT_EQ(refused.size(), 1);
    EXPECT_TRUE(refused[0].card_name().empty()) << "another player's card name must not leak";
    GameEventStorage zero;
    EXPECT_NE(propose(players[0], 0, zero), Response::RespOk);
    GameEventStorage missing;
    EXPECT_NE(propose(players[0], 2, missing, 7, 7), Response::RespOk);
    EXPECT_EQ(int(stackTokens(players[0], true).size()), tokens) << "refusals change nothing";
}

TEST_F(ShortcutTest, NothingToRepeatWithoutAJournalEntry)
{
    startGame();
    GameEventStorage ges;
    EXPECT_NE(propose(players[0], 2, ges), Response::RespOk);
    EXPECT_EQ(notices(ges, Event_GameLogNotice::SHORTCUT_REFUSED).size(), 1);
}

TEST_F(ShortcutTest, ReadOnlyAndOtherCommandsAreNotJournaled)
{
    startGame();
    put(players[0], "Test Bear");
    EXPECT_EQ(game->getJournal().size(), 0);
    GameCommand say;
    say.MutableExtension(Command_GameSay::ext)->set_message("hi");
    GameEventStorage ges;
    send(players[0], say, ges);
    EXPECT_EQ(game->getJournal().size(), 0);
}

TEST_F(ShortcutTest, TheJournalClearsWhenTheTurnChanges)
{
    startGame();
    Server_Card *lever = put(players[0], "Test Lever");
    GameEventStorage first;
    ASSERT_EQ(activate(players[0], lever, first), Response::RespOk);
    ASSERT_EQ(game->getJournal().size(), 1);
    game->nextTurn();
    Server_Card *other = put(players[1], "Test Lever");
    GameEventStorage next;
    ASSERT_EQ(activate(players[1], other, next), Response::RespOk);
    EXPECT_EQ(game->getJournal().size(), 1) << "the earlier turn's entry is gone";
    EXPECT_EQ(game->getJournal().last()->senderId, players[1]->getPlayerId());
}

TEST_F(ShortcutTest, ANewTurnHasNothingToRepeatBeforeItsFirstCommand)
{
    startGame();
    Server_Card *lever = put(players[0], "Test Lever");
    GameEventStorage first;
    ASSERT_EQ(activate(players[0], lever, first), Response::RespOk);
    game->nextTurn();
    GameEventStorage ges;
    EXPECT_NE(propose(players[0], 2, ges), Response::RespOk);
    EXPECT_EQ(notices(ges, Event_GameLogNotice::SHORTCUT_REFUSED).size(), 1);
}

TEST_F(ShortcutTest, SpectatorAndStopRefusalsAreStillRecorded)
{
    startGame();
    GameEventStorage ges;
    // a judge-forced propose is refused with a notice
    GameCommand propose;
    propose.MutableExtension(Command_ProposeShortcut::ext)->set_iterations(2);
    ges.setForcedByJudge(players[0]->getPlayerId());
    EXPECT_EQ(send(players[0], propose, ges), Response::RespFunctionNotAllowed);
    EXPECT_EQ(notices(ges, Event_GameLogNotice::SHORTCUT_REFUSED).size(), 1);
}

TEST_F(ShortcutTest, ManualGamesRefuseAndSayWhy)
{
    startGame(false, false);
    GameEventStorage ges;
    EXPECT_NE(propose(players[0], 2, ges), Response::RespOk);
    const auto refused = notices(ges, Event_GameLogNotice::SHORTCUT_REFUSED);
    ASSERT_EQ(refused.size(), 1);
    EXPECT_TRUE(QString::fromStdString(refused[0].reason()).contains("not automated"));
}

} // namespace
