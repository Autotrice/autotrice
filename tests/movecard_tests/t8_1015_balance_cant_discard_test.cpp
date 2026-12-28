/** @file t8_1015_balance_cant_discard_test.cpp
 *  @brief Balance's hand form respects CantDiscard (t8-1015): a player an opposing effect can't make discard keeps
 *         their hand (it still counts toward the minimum), the others discard as usual, a caster protected only
 *         from opponents still discards, and every resolve undoes as one unit.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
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

#include <QCoreApplication>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_closed.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// Standalone test (not in grouped-tests.cmake): it defines the `rng` the server library references.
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
    {"balance", "Name:Test Balance\nManaCost:2 W\nTypes:Sorcery\n"
                "A:SP$ Balance | Valid$ Permanent | SubAbility$ DBHand\n"
                "SVar:DBHand:DB$ Balance | Zone$ Hand\n"},
    {"chain", "Name:Test Chain Balance\nManaCost:2 W\nTypes:Sorcery\n"
              "A:SP$ Balance | Valid$ Land | SubAbility$ DBCreature\n"
              "SVar:DBCreature:DB$ Balance | Valid$ Creature | SubAbility$ DBHand\n"
              "SVar:DBHand:DB$ Balance | Zone$ Hand\n"},
    {"handonly", "Name:Test Hand Balance\nManaCost:1 W\nTypes:Sorcery\nA:SP$ Balance | Zone$ Hand\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"ogre", "Name:Test Ogre\nManaCost:4 G\nTypes:Creature Ogre\nPT:4/4\n"},
    {"forest", "Name:Test Forest\nTypes:Land Forest\n"},
    {"island", "Name:Test Island\nTypes:Land Island\n"},
    {"landcreature", "Name:Test Land Creature\nTypes:Creature Land\nPT:2/2\n"},
    {"sigarda", "Name:Test Sigarda\nManaCost:3 W W\nTypes:Creature Angel\nPT:4/4\n"
                "S:Mode$ CantSacrifice | ValidCard$ Card.Self\n"},
    {"ward", "Name:Test Ward\nManaCost:2\nTypes:Enchantment\n"
             "S:Mode$ CantDiscard | ValidPlayer$ You | ValidCause$ SpellAbility.OppCtrl | ForCost$ False | "
             "Description$ Your opponents' effects can't make you discard.\n"},
    {"nosac", "Name:Test No Sacrifice\nManaCost:2\nTypes:Artifact\n"
              "S:Mode$ CantSacrifice | ValidCard$ Permanent.YouCtrl\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Balance", "Test Chain Balance"}) {
        for (int i = 0; i < 4; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 3; ++i) {
        deck.addCard("Test Hand Balance", "main");
    }
    for (const char *name : {"Test Bear", "Test Ogre", "Test Forest", "Test Island", "Test Land Creature",
                             "Test Sigarda", "Test No Sacrifice", "Test Ward"}) {
        for (int i = 0; i < 10; ++i) {
            deck.addCard(name, "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

} // namespace

class BalanceCantDiscardTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};
    ResponseContainer rc{0};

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
        return player->getZones().value(name);
    }

    static int countIn(Server_Player *player, const char *name)
    {
        return int(zone(player, name)->getCards().size());
    }

    static bool inZone(Server_Player *player, const char *name, const Server_Card *card)
    {
        for (const Server_Card *each : zone(player, name)->getCards()) {
            if (each->getId() == card->getId()) {
                return true;
            }
        }
        return false;
    }

    /// Moves the first card called @p name from the library to @p to.
    static Server_Card *put(Server_Player *player, const QString &name, const char *to)
    {
        Server_CardZone *deck = zone(player, ZoneNames::DECK);
        Server_CardZone *target = zone(player, to);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() != name) {
                continue;
            }
            const QList<Server_Card *> before = target->getCards();
            CardToMove move;
            move.set_card_id(i); // the library addresses cards by position
            GameEventStorage ges;
            EXPECT_EQ(player->moveCard(ges, deck, {&move}, target, 0, 0), Response::RespOk);
            for (Server_Card *card : target->getCards()) {
                if (!before.contains(card)) {
                    return card; // the position in the target depends on the zone
                }
            }
            return nullptr;
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    /// Empties @p player's hand into their graveyard, so a test can deal exact hands.
    static void emptyHand(Server_Player *player)
    {
        Server_CardZone *hand = zone(player, ZoneNames::HAND);
        Server_CardZone *grave = zone(player, ZoneNames::GRAVE);
        while (!hand->getCards().isEmpty()) {
            CardToMove move;
            move.set_card_id(hand->getCards().first()->getId());
            GameEventStorage ges;
            EXPECT_EQ(player->moveCard(ges, hand, {&move}, grave, 0, 0), Response::RespOk);
        }
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer resolveRc(0);
        return player->cmdResolveCard(cmd, resolveRc, ges);
    }

    Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    /// Everything the server said in @p ges, for a failing assertion's message.
    static QString diagnostics(const GameEventStorage &ges)
    {
        QStringList out;
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                const Event_GameLogNotice &notice = event.GetExtension(Event_GameLogNotice::ext);
                out.append(QStringLiteral("notice %1: %2")
                               .arg(notice.notice_type())
                               .arg(QString::fromStdString(notice.reason())));
            }
            if (event.HasExtension(Event_PromptClosed::ext)) {
                const Event_PromptClosed &closed = event.GetExtension(Event_PromptClosed::ext);
                out.append(QStringLiteral("prompt %1 closed: %2").arg(closed.prompt_id()).arg(closed.reason()));
            }
        }
        return out.join(QStringLiteral("; "));
    }

    /// The pending question, for a failing assertion's message.
    QString pendingInfo() const
    {
        const PendingResolve *pending = game->getPendingResolve();
        if (!pending) {
            return QStringLiteral("no pending resolve");
        }
        QStringList options;
        for (const PromptOption &option : pending->spec.options) {
            options.append(option.key);
        }
        return QStringLiteral("pending prompt %1, responder %2, text \"%3\", min %4 max %5, options [%6]")
            .arg(pending->promptId)
            .arg(pending->responderId)
            .arg(pending->spec.text)
            .arg(pending->spec.min)
            .arg(pending->spec.max)
            .arg(options.join(QLatin1Char(',')));
    }

    /// The newest prompt that lists options (the responder's copy; the others get one without them).
    static Event_PromptRequest lastPrompt(const GameEventStorage &ges)
    {
        Event_PromptRequest request;
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (!event.HasExtension(Event_PromptRequest::ext)) {
                continue;
            }
            const Event_PromptRequest candidate = event.GetExtension(Event_PromptRequest::ext);
            if (candidate.prompt().options_size() > 0) {
                request = candidate;
            }
        }
        return request;
    }

    /// Answers @p prompt picking the options that stand for the cards @p cardIds, in that order.
    static Response::ResponseCode
    answer(Server_Player *player, const Event_PromptRequest &prompt, const QList<int> &cardIds, GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(prompt.prompt().prompt_id());
        for (int cardId : cardIds) {
            int index = -1;
            for (int i = 0; i < prompt.prompt().options_size(); ++i) {
                if (prompt.prompt().options(i).card_id() == cardId) {
                    index = i;
                }
            }
            EXPECT_GE(index, 0) << "card " << cardId << " is not an option";
            cmd.add_option(index);
        }
        ResponseContainer answerRc(0);
        return player->cmdPromptResponse(cmd, answerRc, ges);
    }
};

TEST_F(BalanceCantDiscardTest, AProtectedHandIsKeptAndUndoIsClean)
{
    startGame();
    for (auto *p : players) {
        emptyHand(p);
    }
    put(players[1], "Test Ward", ZoneNames::TABLE);
    // A (caster): 1 card. B (protected): 3 cards. C: 1 card.
    put(players[0], "Test Bear", ZoneNames::HAND);
    Server_Card *b1 = put(players[1], "Test Bear", ZoneNames::HAND);
    Server_Card *b2 = put(players[1], "Test Forest", ZoneNames::HAND);
    Server_Card *b3 = put(players[1], "Test Ogre", ZoneNames::HAND);
    put(players[2], "Test Bear", ZoneNames::HAND);

    Server_Card *spell = put(players[0], "Test Hand Balance", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(lastPrompt(ges).prompt().prompt_id(), 0) << "nothing is chosen for a player who can't discard";
    EXPECT_EQ(countIn(players[1], ZoneNames::HAND), 3);
    EXPECT_TRUE(inZone(players[1], ZoneNames::HAND, b1));
    EXPECT_TRUE(inZone(players[1], ZoneNames::HAND, b2));
    EXPECT_TRUE(inZone(players[1], ZoneNames::HAND, b3));
    EXPECT_EQ(countIn(players[0], ZoneNames::HAND), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(countIn(players[1], ZoneNames::HAND), 3);
    EXPECT_EQ(countIn(players[0], ZoneNames::HAND), 1);
}

TEST_F(BalanceCantDiscardTest, TheProtectedHandStillSetsTheMinimum)
{
    startGame();
    for (auto *p : players) {
        emptyHand(p);
    }
    put(players[1], "Test Ward", ZoneNames::TABLE);
    // B (protected) holds 1 card, the smallest hand: A and C bring theirs down to 1; B discards nothing.
    Server_Card *a1 = put(players[0], "Test Bear", ZoneNames::HAND);
    Server_Card *a2 = put(players[0], "Test Forest", ZoneNames::HAND);
    put(players[1], "Test Bear", ZoneNames::HAND);
    put(players[2], "Test Bear", ZoneNames::HAND);
    put(players[2], "Test Forest", ZoneNames::HAND);
    put(players[2], "Test Ogre", ZoneNames::HAND);

    const int graveBefore = countIn(players[0], ZoneNames::GRAVE);
    Server_Card *spell = put(players[0], "Test Hand Balance", ZoneNames::STACK);
    GameEventStorage first;
    ASSERT_EQ(resolve(players[0], spell, first), Response::RespOk);
    const Event_PromptRequest p1 = lastPrompt(first);
    ASSERT_NE(p1.prompt().prompt_id(), 0);
    ASSERT_EQ(p1.prompt().responder_player_id(), players[0]->getPlayerId());
    ASSERT_EQ(p1.prompt().min(), 1);
    GameEventStorage second;
    ASSERT_EQ(answer(players[0], p1, {a1->getId()}, second), Response::RespOk);
    // The protected B is skipped; C is next.
    const Event_PromptRequest p2 = lastPrompt(second);
    ASSERT_NE(p2.prompt().prompt_id(), 0);
    ASSERT_EQ(p2.prompt().responder_player_id(), players[2]->getPlayerId());
    ASSERT_EQ(p2.prompt().min(), 2);
    GameEventStorage third;
    ASSERT_EQ(answer(players[2], p2, {p2.prompt().options(0).card_id(), p2.prompt().options(1).card_id()}, third),
              Response::RespOk);
    EXPECT_EQ(countIn(players[0], ZoneNames::HAND), 1);
    EXPECT_TRUE(inZone(players[0], ZoneNames::HAND, a2));
    EXPECT_EQ(countIn(players[1], ZoneNames::HAND), 1);
    EXPECT_EQ(countIn(players[2], ZoneNames::HAND), 1);
    EXPECT_EQ(countIn(players[0], ZoneNames::GRAVE), graveBefore + 2) << "the discarded card and the resolved spell";

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(countIn(players[0], ZoneNames::HAND), 2);
    EXPECT_TRUE(inZone(players[0], ZoneNames::HAND, a1));
    EXPECT_EQ(countIn(players[1], ZoneNames::HAND), 1);
    EXPECT_EQ(countIn(players[2], ZoneNames::HAND), 3);
    EXPECT_EQ(countIn(players[0], ZoneNames::GRAVE), graveBefore);
}

TEST_F(BalanceCantDiscardTest, ACasterProtectedOnlyFromOpponentsStillDiscardsItsOwn)
{
    startGame();
    for (auto *p : players) {
        emptyHand(p);
    }
    put(players[0], "Test Ward", ZoneNames::TABLE);
    // A (caster, warded against opponents only): 3 cards. B and C: 1 card each.
    Server_Card *a1 = put(players[0], "Test Bear", ZoneNames::HAND);
    Server_Card *a2 = put(players[0], "Test Forest", ZoneNames::HAND);
    Server_Card *a3 = put(players[0], "Test Ogre", ZoneNames::HAND);
    put(players[1], "Test Bear", ZoneNames::HAND);
    put(players[2], "Test Bear", ZoneNames::HAND);

    Server_Card *spell = put(players[0], "Test Hand Balance", ZoneNames::STACK);
    GameEventStorage first;
    ASSERT_EQ(resolve(players[0], spell, first), Response::RespOk);
    const Event_PromptRequest prompt = lastPrompt(first);
    ASSERT_NE(prompt.prompt().prompt_id(), 0);
    ASSERT_EQ(prompt.prompt().responder_player_id(), players[0]->getPlayerId());
    ASSERT_EQ(prompt.prompt().min(), 2);
    GameEventStorage second;
    ASSERT_EQ(answer(players[0], prompt, {a1->getId(), a2->getId()}, second), Response::RespOk);
    EXPECT_EQ(countIn(players[0], ZoneNames::HAND), 1);
    EXPECT_TRUE(inZone(players[0], ZoneNames::HAND, a3));

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(countIn(players[0], ZoneNames::HAND), 3);
    EXPECT_TRUE(inZone(players[0], ZoneNames::HAND, a1));
    EXPECT_TRUE(inZone(players[0], ZoneNames::HAND, a2));
    EXPECT_EQ(countIn(players[1], ZoneNames::HAND), 1);
    EXPECT_EQ(countIn(players[2], ZoneNames::HAND), 1);
}
