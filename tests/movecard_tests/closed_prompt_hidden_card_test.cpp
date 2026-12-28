/** @file closed_prompt_hidden_card_test.cpp
 *  @brief A question that is cancelled, times out or goes stale is announced to the table. A card the others can't see
 *         (in a hand or a library) is named only to the player who was asked. Uses made-up scripts only.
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
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_draw_cards.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_closed.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr;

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
    void sendProtocolItem(const GameEventContainer &container) override
    {
        for (const GameEvent &event : container.event_list()) {
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                notices.append(event.GetExtension(Event_GameLogNotice::ext));
            }
        }
    }
    QList<Event_GameLogNotice> notices; ///< what this player was really sent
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
    {"miracle", "Name:Test Miracle\nManaCost:5 R\nTypes:Sorcery\nK:Miracle:R\nA:SP$ Draw | NumCards$ 1\n"},
    {"salvage", "Name:Test Salvage\nManaCost:2 G\nTypes:Sorcery\nA:SP$ ChangeZone | Origin$ Graveyard | Destination$ "
                "Exile | ChangeType$ Creature.YouOwn | ChangeNum$ 1 | Mandatory$ True | SubAbility$ DBHand\n"
                "SVar:DBHand:DB$ ChangeZone | Origin$ Hand | Destination$ Battlefield | ChangeType$ Creature.YouOwn | "
                "ChangeNum$ 1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    deck.addCard("Test Miracle", "main");
    deck.addCard("Test Salvage", "main");
    deck.addCard("Test Unscripted", "main"); // no script: the server can't tell what it is
    return deck.writeToString_Native().toStdString();
}

class ClosedPromptHiddenCardTest : public ::testing::Test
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

    /// Starts a fresh turn (the opening hand counts as cards drawn in the first one), puts @p name on top of
    /// player 0's library and draws one card.
    Server_Card *drawOnTopOfLibrary(const QString &name, int count = 1)
    {
        game->nextTurn();
        Server_Card *card = onTop(name);
        draw(count);
        return card;
    }

    /// Moves @p name (through the hand) to the top of player 0's library.
    Server_Card *onTop(const QString &name)
    {
        if (!find(players[0], ZoneNames::HAND, name)) {
            put(players[0], name, ZoneNames::HAND);
        }
        Server_Card *card = put(players[0], name, ZoneNames::DECK);
        EXPECT_NE(card, nullptr);
        EXPECT_EQ(zone(players[0], ZoneNames::DECK)->getCards().first(), card);
        return card;
    }

    void draw(int count)
    {
        Command_DrawCards cmd;
        cmd.set_number(count);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(players[0]->cmdDrawCards(cmd, rc, ges), Response::RespOk);
        ges.sendToGame(game);
    }

    /// The same draw, keeping the events so a test can read what the others were sent.
    void drawEvents(int count, GameEventStorage &ges)
    {
        Command_DrawCards cmd;
        cmd.set_number(count);
        ResponseContainer rc(0);
        EXPECT_EQ(players[0]->cmdDrawCards(cmd, rc, ges), Response::RespOk);
        ges.sendToGame(game);
    }

    /// The prompt sent to everyone but the responder.
    static Event_PromptRequest othersPrompt(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_PromptRequest::ext) &&
                item->getRecipients().testFlag(GameEventStorageItem::SendToOthers)) {
                return event.GetExtension(Event_PromptRequest::ext);
            }
        }
        return {};
    }

    Response::ResponseCode answer(int option)
    {
        const PendingResolve *pending = game->getPendingResolve();
        EXPECT_NE(pending, nullptr);
        Command_PromptResponse cmd;
        cmd.set_prompt_id(pending ? pending->promptId : 0);
        cmd.add_option(option);
        GameEventStorage ges;
        ResponseContainer rc(0);
        const auto code = players[0]->cmdPromptResponse(cmd, rc, ges);
        ges.sendToGame(game);
        return code;
    }

    QString previewCost(Server_Card *spell)
    {
        Command_PayCost pay;
        pay.set_card_id(spell->getId());
        pay.set_preview(true);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(players[0]->cmdPayCost(pay, rc, ges), Response::RespOk);
        auto *re = dynamic_cast<Response_PayCost *>(rc.getResponseExtension());
        return re ? QString::fromStdString(re->cost()) : QStringLiteral("<no response>");
    }

    static Server_Card *find(Server_Player *player, const char *z, const QString &name)
    {
        for (Server_Card *c : zone(player, z)->getCards()) {
            if (c->getName() == name) {
                return c;
            }
        }
        return nullptr;
    }
};

/// The text of every notice @p ui was sent: card name, then reason.
QStringList noticesOf(const QuietUserInterface *ui)
{
    QStringList lines;
    for (const Event_GameLogNotice &notice : ui->notices) {
        lines << QString::fromStdString(notice.card_name()) + QLatin1Char('|') +
                     QString::fromStdString(notice.reason());
    }
    return lines;
}

class ClosedMiracleQuestion : public ClosedPromptHiddenCardTest
{
protected:
    void askMiracle()
    {
        startGame();
        drawOnTopOfLibrary(QStringLiteral("Test Miracle"));
        ASSERT_NE(game->getPendingResolve(), nullptr);
        ASSERT_TRUE(game->getPendingResolve()->miracle);
        forgetNotices();
    }

    void forgetNotices()
    {
        for (auto *ui : uis) {
            ui->notices.clear();
        }
    }

    void expectNamedOnlyToOwner(const QString &reason)
    {
        EXPECT_EQ(noticesOf(uis[0]), QStringList(QStringLiteral("Test Miracle|") + reason));
        EXPECT_EQ(noticesOf(uis[1]), QStringList(QStringLiteral("a card|") + reason));
        EXPECT_EQ(noticesOf(uis[2]), QStringList(QStringLiteral("a card|") + reason));
    }
};

TEST_F(ClosedMiracleQuestion, ATimeoutNamesTheCardOnlyToItsOwner)
{
    askMiracle();
    GameEventStorage ges;
    game->closePrompt(Event_PromptClosed::TIMEOUT, QStringLiteral("nobody answered in time"), ges);
    ges.sendToGame(game);
    expectNamedOnlyToOwner(QStringLiteral("nobody answered in time"));
}

TEST_F(ClosedMiracleQuestion, ACancelNamesTheCardOnlyToItsOwner)
{
    askMiracle();
    Command_PromptResponse cmd;
    cmd.set_prompt_id(game->getPendingResolve()->promptId);
    cmd.set_cancel(true);
    GameEventStorage ges;
    ResponseContainer rc(0);
    ASSERT_EQ(players[0]->cmdPromptResponse(cmd, rc, ges), Response::RespOk);
    ges.sendToGame(game);
    expectNamedOnlyToOwner(QStringLiteral("cancelled"));
}

TEST_F(ClosedMiracleQuestion, AStaleAnswerNamesTheCardOnlyToItsOwner)
{
    askMiracle();
    // Back into the library: the others never saw it.
    ASSERT_NE(put(players[0], "Test Miracle", ZoneNames::DECK), nullptr);
    forgetNotices();
    EXPECT_EQ(answer(0), Response::RespContextError);
    expectNamedOnlyToOwner(QStringLiteral("the card is no longer in hand"));
}

class ClosedResolveQuestion : public ClosedMiracleQuestion
{
protected:
    /// Test Salvage asks which of two creature cards to exile from the graveyard.
    void askSalvage()
    {
        startGame();
        ASSERT_NE(put(players[0], "Test Bear", ZoneNames::GRAVE), nullptr);
        ASSERT_NE(put(players[0], "Test Bear", ZoneNames::GRAVE), nullptr);
        Server_Card *spell = put(players[0], "Test Salvage", ZoneNames::STACK);
        GameEventStorage ges;
        ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
        ASSERT_NE(game->getPendingResolve(), nullptr);
        ASSERT_EQ(game->getPendingResolve()->spec.options.size(), 2);
        forgetNotices();
    }
};

// The spell on the stack is public: everyone is told which question ended.
TEST_F(ClosedResolveQuestion, ASpellOnTheStackIsStillNamedToEveryone)
{
    askSalvage();
    GameEventStorage ges;
    game->closePrompt(Event_PromptClosed::TIMEOUT, QStringLiteral("nobody answered in time"), ges);
    ges.sendToGame(game);
    for (const auto *ui : uis) {
        EXPECT_EQ(noticesOf(ui), QStringList(QStringLiteral("Test Salvage|nobody answered in time")));
    }
}

// The answer goes stale over a card in the caster's hand, and the reason names that card.
TEST_F(ClosedResolveQuestion, AReasonThatNamesAHandCardIsToldOnlyToItsOwner)
{
    askSalvage();
    ASSERT_NE(put(players[0], "Test Unscripted", ZoneNames::HAND), nullptr);
    forgetNotices();
    EXPECT_EQ(answer(0), Response::RespContextError);
    ASSERT_EQ(uis[0]->notices.size(), 1);
    EXPECT_TRUE(noticesOf(uis[0]).first().contains(QStringLiteral("Test Unscripted")))
        << noticesOf(uis[0]).first().toStdString();
    for (const auto *ui : {uis[1], uis[2]}) {
        ASSERT_EQ(ui->notices.size(), 1);
        EXPECT_EQ(noticesOf(ui).first(),
                  QStringLiteral("Test Salvage|the answer no longer fits, because of a card you can't see"));
    }
}

/// A question from player 0's spell that player 1 answers, which ends with a reason that names a card.
class QuestionToAnOpponent : public ClosedMiracleQuestion
{
protected:
    const QString neutral = QStringLiteral("Spell|the answer no longer fits, because of a card you can't see");

    PendingResolve pending;

    void SetUp() override
    {
        ClosedMiracleQuestion::SetUp();
        startGame();
        pending.casterId = players[0]->getPlayerId();
        pending.responderId = players[1]->getPlayerId();
        pending.cardName = QStringLiteral("Spell");
    }

    static void toLibrary(Server_Player *player)
    {
        put(player, "Test Salvage", ZoneNames::HAND);
        ASSERT_NE(put(player, "Test Salvage", ZoneNames::DECK), nullptr); // from hand to the top of the library
    }

    void end(const QString &why)
    {
        forgetNotices();
        GameEventStorage ges;
        game->enqueuePromptNotice(
            pending, why,
            [](const QString &cardName, const QString &reason) {
                Event_GameLogNotice notice;
                notice.set_card_name(cardName.toStdString());
                notice.set_reason(reason.toStdString());
                return notice;
            },
            ges);
        ges.sendToGame(game);
    }

    void expectTold(const QString &first, const QString &second, const QString &third)
    {
        EXPECT_EQ(noticesOf(uis[0]), QStringList(first));
        EXPECT_EQ(noticesOf(uis[1]), QStringList(second));
        EXPECT_EQ(noticesOf(uis[2]), QStringList(third));
    }
};

TEST_F(QuestionToAnOpponent, TheirHandCardIsNamedOnlyToThem)
{
    // The others may have one in their library: that tells them nothing.
    toLibrary(players[0]);
    put(players[1], "Test Salvage", ZoneNames::HAND);
    end(QStringLiteral("can't read Test Salvage"));
    expectTold(neutral, QStringLiteral("Spell|can't read Test Salvage"), neutral);
}

TEST_F(QuestionToAnOpponent, TheCastersHandCardIsNamedOnlyToTheCaster)
{
    put(players[0], "Test Salvage", ZoneNames::HAND);
    toLibrary(players[1]);
    toLibrary(players[2]);
    end(QStringLiteral("can't read Test Salvage"));
    expectTold(QStringLiteral("Spell|can't read Test Salvage"), neutral, neutral);
}

TEST_F(QuestionToAnOpponent, WhenBothHoldOneNeitherIsToldWhoseItWas)
{
    put(players[0], "Test Salvage", ZoneNames::HAND);
    put(players[1], "Test Salvage", ZoneNames::HAND);
    end(QStringLiteral("can't read Test Salvage"));
    expectTold(neutral, neutral, neutral);
}

TEST_F(QuestionToAnOpponent, APartOfALongerWordIsNoCardName)
{
    put(players[0], "Test Salvage", ZoneNames::HAND);
    const QString told = QStringLiteral("Spell|can't read Test Salvagers");
    end(QStringLiteral("can't read Test Salvagers"));
    expectTold(told, told, told);
}

TEST_F(QuestionToAnOpponent, ALibraryCardIsNamedOnlyToOneWhoWasShownIt)
{
    toLibrary(players[1]);
    toLibrary(players[2]);
    toLibrary(players[0]);
    end(QStringLiteral("can't read Test Salvage"));
    expectTold(neutral, neutral, neutral);
    PromptOption option;
    option.playerId = players[0]->getPlayerId();
    option.zoneName = ZoneNames::DECK;
    option.cardId = 0; // a library option carries the position
    option.label = QStringLiteral("Test Salvage");
    pending.spec.options = {option};
    end(QStringLiteral("can't read Test Salvage"));
    expectTold(neutral, QStringLiteral("Spell|can't read Test Salvage"), neutral);
}

TEST_F(QuestionToAnOpponent, AFaceDownPermanentIsNamedOnlyToItsController)
{
    toLibrary(players[1]);
    toLibrary(players[2]);
    Server_Card *card = put(players[0], "Test Salvage");
    ASSERT_NE(card, nullptr);
    card->setFaceDown(true);
    end(QStringLiteral("can't read Test Salvage"));
    expectTold(QStringLiteral("Spell|can't read Test Salvage"), neutral, neutral);
}

TEST_F(QuestionToAnOpponent, APublicCardIsNamedToEveryone)
{
    for (auto *player : players) {
        put(player, "Test Salvage", ZoneNames::GRAVE);
    }
    const QString told = QStringLiteral("Spell|can't read Test Salvage");
    end(QStringLiteral("can't read Test Salvage"));
    expectTold(told, told, told);
}

TEST_F(QuestionToAnOpponent, APublicCardStaysNamedThoughOneIsInALibrary)
{
    toLibrary(players[0]);
    put(players[1], "Test Salvage", ZoneNames::GRAVE);
    put(players[2], "Test Salvage", ZoneNames::GRAVE);
    const QString told = QStringLiteral("Spell|can't read Test Salvage");
    end(QStringLiteral("can't read Test Salvage"));
    expectTold(told, told, told);
}

} // namespace
