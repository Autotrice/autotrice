/** @file train_t8_355_for_each_loop_bodies_smaller_keys_part_p5_test.cpp
 *  @brief t8-355: for-each loop bodies, smaller keys (part 5). The RepeatEach body reader reads a per-iteration
 *         player selector on `Tap.CardChoices`, `PutCounter.Choices` and `GainControl.Choices`, a per-iteration
 *         amount on `Tap.ChoiceAmount`, a card reference on `MakeCard.DefinedName`, and a `ConditionPresent$` that
 *         names the pass's own imprinted card. Made-up scripts in the shape of the blocked cards.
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

#include <QMap>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/repeat_each.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

using rules::RepeatEachPlan;
using rules::ScriptAbility;

/// The plan of a RepeatEach link with @p body as its `RepeatSubAbility$` SVar.
RepeatEachPlan planOf(const QString &repeatLine, const QString &body)
{
    return RepeatEachPlan::parse(ScriptAbility::parse(repeatLine), {{QStringLiteral("DBBody"), body}});
}

QString reasonsText(const RepeatEachPlan &plan)
{
    return plan.reasons.join(QLatin1Char(' '));
}

// ---------------------------------------------------------------------------------------------------------------
// Parser side: the body reader reads each smaller key inside the loop instead of refusing it.
// ---------------------------------------------------------------------------------------------------------------

// Raiding Party: the tap-any-number pool and its size name the iteration player.
TEST(ForEachSmallerKeysTest, TapCardChoicesAndChoiceAmountAreReadPerPass)
{
    const RepeatEachPlan plan =
        planOf(QStringLiteral("SP$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBBody"),
               QStringLiteral(
                   "DB$ Tap | CardChoices$ Creature.untapped+White+RememberedPlayerCtrl | Tapper$ RememberedPlayer | "
                   "AnyNumber$ True | ChoiceAmount$ Count$Valid Creature.untapped+White+RememberedPlayerCtrl | "
                   "RememberTapped$ True"));
    EXPECT_FALSE(plan.reasons.contains(QStringLiteral("repeat:Tap.CardChoices"))) << reasonsText(plan).toStdString();
    EXPECT_FALSE(plan.reasons.contains(QStringLiteral("repeat:Tap.ChoiceAmount"))) << reasonsText(plan).toStdString();
    ASSERT_EQ(plan.amounts.size(), 1);
    EXPECT_EQ(plan.amounts.first().key, QStringLiteral("ChoiceAmount"));
    EXPECT_TRUE(plan.amounts.first().count);
}

// Promise of Loyalty: the counter's pool is the iteration player's creatures.
TEST(ForEachSmallerKeysTest, PutCounterChoicesIsReadPerPass)
{
    const RepeatEachPlan plan =
        planOf(QStringLiteral("SP$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBBody"),
               QStringLiteral("DB$ PutCounter | Choices$ Creature.ControlledBy Player.IsRemembered | "
                              "ChoiceTitle$ Choose a creature you control | Chooser$ Player.IsRemembered | "
                              "Placer$ Player.IsRemembered | CounterType$ VOW | CounterNum$ 1 | RememberCards$ True"));
    EXPECT_FALSE(plan.reasons.contains(QStringLiteral("repeat:PutCounter.Choices"))) << reasonsText(plan).toStdString();
}

// Seize the Spotlight: the creature taken is one the iteration player controls.
TEST(ForEachSmallerKeysTest, GainControlChoicesIsReadPerPass)
{
    const RepeatEachPlan plan = planOf(
        QStringLiteral("SP$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBBody"),
        QStringLiteral("DB$ GainControl | Choices$ Creature.RememberedPlayerCtrl | LoseControl$ EOT | Untap$ True | "
                       "AddKWs$ Haste"));
    EXPECT_FALSE(plan.reasons.contains(QStringLiteral("repeat:GainControl.Choices")))
        << reasonsText(plan).toStdString();
}

// Sinister Reflections: the conjured card is the iteration card.
TEST(ForEachSmallerKeysTest, MakeCardDefinedNameIsReadPerPass)
{
    const RepeatEachPlan plan =
        planOf(QStringLiteral("SP$ RepeatEach | RepeatCards$ Creature.YouCtrl | RepeatSubAbility$ DBBody"),
               QStringLiteral("DB$ MakeCard | Conjure$ True | DefinedName$ Remembered | Zone$ Hand"));
    EXPECT_FALSE(plan.reasons.contains(QStringLiteral("repeat:MakeCard.DefinedName")))
        << reasonsText(plan).toStdString();
}

// Hint of Insanity: the condition names the pass's own imprinted card (same name, not the card itself).
TEST(ForEachSmallerKeysTest, CleanupConditionPresentReadsThePassImprint)
{
    const RepeatEachPlan plan =
        planOf(QStringLiteral("SP$ RepeatEach | RepeatCards$ Card | Zone$ Hand | UseImprinted$ True | "
                              "RepeatSubAbility$ DBBody"),
               QStringLiteral("DB$ Cleanup | ConditionZone$ Hand | "
                              "ConditionPresent$ Card.sharesNameWith Imprinted+!IsImprinted+RememberedPlayerCtrl | "
                              "ConditionCompare$ EQ0"));
    EXPECT_FALSE(plan.reasons.contains(QStringLiteral("repeat:Cleanup.ConditionPresent")))
        << reasonsText(plan).toStdString();
}

// A positive `IsImprinted` asks about the source's own imprinted cards, not the pass's card: still manual.
TEST(ForEachSmallerKeysTest, CleanupConditionPresentOnTheSourcesImprintStaysManual)
{
    const RepeatEachPlan plan =
        planOf(QStringLiteral("SP$ RepeatEach | RepeatCards$ Card | Zone$ Hand | UseImprinted$ True | "
                              "RepeatSubAbility$ DBBody"),
               QStringLiteral("DB$ Cleanup | ConditionPresent$ Card.IsImprinted | ConditionCompare$ EQ0"));
    EXPECT_TRUE(plan.reasons.contains(QStringLiteral("repeat:Cleanup.ConditionPresent")))
        << reasonsText(plan).toStdString();
}

// ---------------------------------------------------------------------------------------------------------------
// Resolve side: the tap-any-number pick is offered for each iteration player's own pool.
// ---------------------------------------------------------------------------------------------------------------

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
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"elf", "Name:Test Elf\nManaCost:G\nTypes:Creature Elf\nPT:1/1\n"},
    {"tapany", "Name:Test Tap Any\nManaCost:B\nTypes:Sorcery\n"
               "A:SP$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBTap\n"
               "SVar:DBTap:DB$ Tap | CardChoices$ Creature.untapped+RememberedPlayerCtrl | AnyNumber$ True | "
               "ChoiceAmount$ Count$Valid Creature.untapped+RememberedPlayerCtrl\n"},
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Test Tap Any", "main");
    for (int i = 0; i < 6; ++i) {
        deck.addCard("Test Bear", "main");
        deck.addCard("Test Elf", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ForEachSmallerKeysResolveTest : public ::testing::Test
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
    static Server_Card *put(Server_Player *player, const QString &name, const char *to = ZoneNames::TABLE)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            Server_CardZone *source = zone(player, from);
            const QList<Server_Card *> cards = source->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() == name) {
                    const QList<Server_Card *> before = zone(player, to)->getCards();
                    CardToMove move;
                    move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, source, {&move}, zone(player, to), 0, 0), Response::RespOk);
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
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Event_PromptRequest requestOf(const GameEventStorage &ges)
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

    /// The reason of a refused resolve, for the test message.
    static QString refusalOf(const GameEventStorage &ges)
    {
        QStringList out;
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                const auto &notice = event.GetExtension(Event_GameLogNotice::ext);
                out << QString::fromStdString(notice.reason());
            }
        }
        return out.join(QLatin1String(" | "));
    }

    static Response::ResponseCode
    answer(Server_Player *player, unsigned promptId, std::initializer_list<unsigned> options, GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(promptId);
        for (unsigned o : options) {
            cmd.add_option(o);
        }
        ResponseContainer rc(0);
        return player->cmdPromptResponse(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        return player->cmdUndoResolve(cmd, rc, ges);
    }
};

// Each pass offers that player's own untapped creatures, and the answer taps the ones picked.
TEST_F(ForEachSmallerKeysResolveTest, TapAnyNumberOffersEachIterationPlayersPool)
{
    startGame();
    put(players[0], "Test Bear");
    put(players[0], "Test Elf");
    put(players[1], "Test Bear");
    Server_Card *spell = put(players[0], "Test Tap Any", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    // First pass: player A (the caster), whose pool holds two creatures.
    Event_PromptRequest ask = requestOf(ges);
    ASSERT_EQ(ask.prompt().options_size(), 2) << "A's own creatures";
    GameEventStorage second;
    ASSERT_EQ(answer(players[0], ask.prompt().prompt_id(), {0, 1}, second), Response::RespOk);
    // Second pass: player B, whose pool holds one.
    ask = requestOf(second);
    ASSERT_EQ(ask.prompt().options_size(), 1) << "B's own creatures, not A's";
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], ask.prompt().prompt_id(), {0}, done), Response::RespOk);
    int tapped = 0;
    for (Server_Player *p : players) {
        for (Server_Card *card : zone(p, ZoneNames::TABLE)->getCards()) {
            tapped += card->getTapped();
        }
    }
    EXPECT_EQ(tapped, 3) << "two of A's and one of B's";
    // The whole loop is one undoable unit: undoing the resolve untaps everything it tapped.
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    for (Server_Player *p : players) {
        for (Server_Card *card : zone(p, ZoneNames::TABLE)->getCards()) {
            EXPECT_FALSE(card->getTapped()) << card->getName().toStdString();
        }
    }
}

} // namespace
