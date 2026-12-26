/** @file t8_185_balance_handler_test.cpp
 *  @brief Balance (t8-185): the support check and the resolve handler: each player brings their permanents (or
 *         their hand) down to the smallest count, the picks are made in turn order, the chain skips a card an
 *         earlier link already takes, and the whole resolve undoes as one unit.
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
    for (int i = 0; i < 2; ++i) {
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

class BalanceHandlerTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};
    ResponseContainer rc{0};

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

TEST_F(BalanceHandlerTest, SupportCheck)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    const auto link = [](const char *text) { return checkAbilityLink(ScriptAbility::parse(text), false, nullptr); };
    // Battlefield form (no Zone$) and hand form (Zone$ Hand, no Valid$).
    EXPECT_EQ(link("DB$ Balance | Valid$ Land"), QStringList{});
    EXPECT_EQ(link("DB$ Balance | Valid$ Permanent"), QStringList{});
    EXPECT_EQ(link("DB$ Balance | Zone$ Hand"), QStringList{});
    // Other zones, both forms at once, another parameter, no set at all and an unreadable selector stay manual.
    EXPECT_FALSE(link("DB$ Balance | Zone$ Graveyard").isEmpty());
    EXPECT_FALSE(link("DB$ Balance | Valid$ Land | Zone$ Hand").isEmpty());
    EXPECT_FALSE(link("DB$ Balance | Valid$ Land | Defined$ You").isEmpty());
    EXPECT_FALSE(link("DB$ Balance").isEmpty());
    EXPECT_FALSE(link("DB$ Balance | Valid$ Creature.blockingSource").isEmpty());
}

TEST_F(BalanceHandlerTest, PermanentsAndHandsBalanceDownAndUndoRestores)
{
    startGame();
    emptyHand(players[0]);
    emptyHand(players[1]);
    // A: 3 permanents, 1 card in hand. B: 1 permanent, 3 cards in hand.
    Server_Card *aBear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *aForest = put(players[0], "Test Forest", ZoneNames::TABLE);
    Server_Card *aOgre = put(players[0], "Test Ogre", ZoneNames::TABLE);
    Server_Card *bIsland = put(players[1], "Test Island", ZoneNames::TABLE);
    put(players[0], "Test Bear", ZoneNames::HAND);
    Server_Card *hBear = put(players[1], "Test Bear", ZoneNames::HAND);
    Server_Card *hForest = put(players[1], "Test Forest", ZoneNames::HAND);
    Server_Card *hOgre = put(players[1], "Test Ogre", ZoneNames::HAND);

    Server_Card *spell = put(players[0], "Test Balance", ZoneNames::STACK);
    GameEventStorage first;
    ASSERT_EQ(resolve(players[0], spell, first), Response::RespOk);

    // A has two permanents over B's one: A picks two to sacrifice.
    const Event_PromptRequest sacrificePrompt = lastPrompt(first);
    ASSERT_NE(sacrificePrompt.prompt().prompt_id(), 0);
    ASSERT_EQ(sacrificePrompt.prompt().responder_player_id(), players[0]->getPlayerId());
    ASSERT_EQ(sacrificePrompt.prompt().min(), 2);
    GameEventStorage second;
    ASSERT_EQ(answer(players[0], sacrificePrompt, {aBear->getId(), aForest->getId()}, second), Response::RespOk);

    // B has two hand cards over A's one: B picks two to discard.
    const Event_PromptRequest discardPrompt = lastPrompt(second);
    ASSERT_NE(discardPrompt.prompt().prompt_id(), 0)
        << diagnostics(second).toStdString() << " / " << pendingInfo().toStdString() << " / A table "
        << countIn(players[0], ZoneNames::TABLE) << ", B hand " << countIn(players[1], ZoneNames::HAND);
    ASSERT_EQ(discardPrompt.prompt().responder_player_id(), players[1]->getPlayerId());
    ASSERT_EQ(discardPrompt.prompt().min(), 2);
    EXPECT_EQ(countIn(players[0], ZoneNames::TABLE), 3) << "nothing runs before the last question is answered";
    GameEventStorage third;
    const Response::ResponseCode answered =
        answer(players[1], discardPrompt, {hBear->getId(), hForest->getId()}, third);
    ASSERT_EQ(answered, Response::RespOk) << diagnostics(third).toStdString() << " / " << pendingInfo().toStdString();

    EXPECT_EQ(countIn(players[0], ZoneNames::TABLE), 1);
    EXPECT_EQ(countIn(players[1], ZoneNames::TABLE), 1);
    EXPECT_EQ(countIn(players[0], ZoneNames::HAND), 1);
    EXPECT_EQ(countIn(players[1], ZoneNames::HAND), 1);
    EXPECT_TRUE(inZone(players[0], ZoneNames::GRAVE, aBear));
    EXPECT_TRUE(inZone(players[0], ZoneNames::GRAVE, aForest));
    EXPECT_TRUE(inZone(players[0], ZoneNames::TABLE, aOgre));
    EXPECT_TRUE(inZone(players[1], ZoneNames::TABLE, bIsland));
    EXPECT_TRUE(inZone(players[1], ZoneNames::GRAVE, hBear));
    EXPECT_TRUE(inZone(players[1], ZoneNames::GRAVE, hForest));
    EXPECT_TRUE(inZone(players[1], ZoneNames::HAND, hOgre));

    // One undo puts every pick of the whole resolve back.
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(countIn(players[0], ZoneNames::TABLE), 3);
    EXPECT_EQ(countIn(players[1], ZoneNames::TABLE), 1);
    EXPECT_EQ(countIn(players[0], ZoneNames::HAND), 1);
    EXPECT_EQ(countIn(players[1], ZoneNames::HAND), 3);
}

TEST_F(BalanceHandlerTest, AChainDoesNotCountALandCreatureTwice)
{
    startGame();
    emptyHand(players[0]);
    emptyHand(players[1]);
    Server_Card *forest = put(players[0], "Test Forest", ZoneNames::TABLE);
    Server_Card *landCreature = put(players[0], "Test Land Creature", ZoneNames::TABLE);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *island = put(players[1], "Test Island", ZoneNames::TABLE);
    Server_Card *ogre = put(players[1], "Test Ogre", ZoneNames::TABLE);

    Server_Card *spell = put(players[0], "Test Chain Balance", ZoneNames::STACK);
    GameEventStorage first;
    ASSERT_EQ(resolve(players[0], spell, first), Response::RespOk);

    // Land link: A has two lands to B's one, so A sacrifices one.
    const Event_PromptRequest landPrompt = lastPrompt(first);
    ASSERT_NE(landPrompt.prompt().prompt_id(), 0);
    ASSERT_EQ(landPrompt.prompt().responder_player_id(), players[0]->getPlayerId());
    ASSERT_EQ(landPrompt.prompt().min(), 1);
    GameEventStorage second;
    ASSERT_EQ(answer(players[0], landPrompt, {landCreature->getId()}, second), Response::RespOk);

    // Creature link: the land creature is already leaving, so A has one creature (the Bear) to B's one (the Ogre):
    // nothing more is asked and nothing more is sacrificed. The hand link has nothing to do either.
    EXPECT_EQ(lastPrompt(second).prompt().prompt_id(), 0);
    EXPECT_TRUE(inZone(players[0], ZoneNames::GRAVE, landCreature));
    EXPECT_TRUE(inZone(players[0], ZoneNames::TABLE, forest));
    EXPECT_TRUE(inZone(players[0], ZoneNames::TABLE, bear));
    EXPECT_TRUE(inZone(players[1], ZoneNames::TABLE, island));
    EXPECT_TRUE(inZone(players[1], ZoneNames::TABLE, ogre));

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(countIn(players[0], ZoneNames::TABLE), 3);
    EXPECT_EQ(countIn(players[1], ZoneNames::TABLE), 2);
}

TEST_F(BalanceHandlerTest, EverythingIsTakenWithoutAskingWhenTheOtherPlayerHasNone)
{
    startGame();
    emptyHand(players[0]);
    emptyHand(players[1]);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::HAND);
    Server_Card *ogre = put(players[0], "Test Ogre", ZoneNames::HAND);

    Server_Card *spell = put(players[0], "Test Hand Balance", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    // B has an empty hand, so A's whole hand goes with no question.
    EXPECT_EQ(lastPrompt(ges).prompt().prompt_id(), 0);
    EXPECT_EQ(countIn(players[0], ZoneNames::HAND), 0);
    EXPECT_TRUE(inZone(players[0], ZoneNames::GRAVE, bear));
    EXPECT_TRUE(inZone(players[0], ZoneNames::GRAVE, ogre));

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(countIn(players[0], ZoneNames::HAND), 2);
}

TEST_F(BalanceHandlerTest, ACantSacrificeStaticStillCountsAndRefusesWhenTheExcessCannotBePaid)
{
    startGame();
    emptyHand(players[0]);
    emptyHand(players[1]);
    // A: 3 permanents. B: 5, every one covered by a CantSacrifice static.
    put(players[0], "Test Bear", ZoneNames::TABLE);
    put(players[0], "Test Forest", ZoneNames::TABLE);
    put(players[0], "Test Ogre", ZoneNames::TABLE);
    put(players[1], "Test No Sacrifice", ZoneNames::TABLE);
    for (int i = 0; i < 4; ++i) {
        put(players[1], "Test Bear", ZoneNames::TABLE);
    }

    Server_Card *spell = put(players[0], "Test Balance", ZoneNames::STACK);
    GameEventStorage ges;
    // The minimum is B's five against A's three, so A sacrifices nothing; B owes two it can't pay, so the
    // resolve is refused instead of taking A's three.
    EXPECT_EQ(resolve(players[0], spell, ges), Response::RespContextError);
    EXPECT_EQ(countIn(players[0], ZoneNames::TABLE), 3);
    EXPECT_EQ(countIn(players[1], ZoneNames::TABLE), 5);
}

TEST_F(BalanceHandlerTest, ACantSacrificeStaticOnlyRestrictsThePick)
{
    startGame();
    emptyHand(players[0]);
    emptyHand(players[1]);
    put(players[0], "Test Bear", ZoneNames::TABLE);
    put(players[0], "Test Forest", ZoneNames::TABLE);
    put(players[0], "Test Ogre", ZoneNames::TABLE);
    // B: five permanents, only Sigarda covered by CantSacrifice.
    Server_Card *sigarda = put(players[1], "Test Sigarda", ZoneNames::TABLE);
    QList<Server_Card *> bears;
    for (int i = 0; i < 4; ++i) {
        bears.append(put(players[1], "Test Bear", ZoneNames::TABLE));
    }

    Server_Card *spell = put(players[0], "Test Balance", ZoneNames::STACK);
    GameEventStorage first;
    ASSERT_EQ(resolve(players[0], spell, first), Response::RespOk);
    // B still has five permanents for the minimum (3), so it picks two, from the four it can sacrifice.
    const Event_PromptRequest prompt = lastPrompt(first);
    ASSERT_NE(prompt.prompt().prompt_id(), 0);
    ASSERT_EQ(prompt.prompt().responder_player_id(), players[1]->getPlayerId());
    ASSERT_EQ(prompt.prompt().min(), 2);
    ASSERT_EQ(prompt.prompt().options_size(), 4);
    for (int i = 0; i < prompt.prompt().options_size(); ++i) {
        EXPECT_NE(prompt.prompt().options(i).card_id(), sigarda->getId());
    }
    GameEventStorage second;
    ASSERT_EQ(answer(players[1], prompt, {bears[0]->getId(), bears[1]->getId()}, second), Response::RespOk);

    EXPECT_EQ(countIn(players[0], ZoneNames::TABLE), 3);
    EXPECT_EQ(countIn(players[1], ZoneNames::TABLE), 3);
    EXPECT_TRUE(inZone(players[1], ZoneNames::TABLE, sigarda));
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(countIn(players[1], ZoneNames::TABLE), 5);
}

TEST_F(BalanceHandlerTest, ACantDiscardStaticKeepsTheProtectedHandAndUndoIsClean)
{
    startGame();
    emptyHand(players[0]);
    emptyHand(players[1]);
    put(players[1], "Test Ward", ZoneNames::TABLE);
    put(players[0], "Test Ward", ZoneNames::TABLE);
    // A (caster): 1 card in hand. B (protected from opposing discard effects): 3 cards in hand.
    put(players[0], "Test Bear", ZoneNames::HAND);
    Server_Card *b1 = put(players[1], "Test Bear", ZoneNames::HAND);
    Server_Card *b2 = put(players[1], "Test Forest", ZoneNames::HAND);
    Server_Card *b3 = put(players[1], "Test Ogre", ZoneNames::HAND);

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
