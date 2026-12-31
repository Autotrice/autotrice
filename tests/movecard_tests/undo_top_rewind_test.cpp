/** @file undo_snapshot_entries_test.cpp
 *  @brief UNDO-S3: a command of an automated game that pushes no resolve record gets a Snapshot entry holding its
 *  reverse delta; the server's untap and turn draw do too. Undo and undo-to-point apply the deltas (and records, in
 *  between) newest first. Made-up cards.
 */

#include "game/game_config.h"
#include "game/game_state_snapshot.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/undo_entries.h"
#include "game_state_dump.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QElapsedTimer>
#include <gtest/gtest.h>
#include <iostream>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_draw_cards.pb.h>
#include <libcockatrice/protocol/pb/command_game_say.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/event_resolve_history_changed.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>
#include <optional>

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

const char *kScripts[][2] = {
    {"gain1", "Name:Test Gain1\nManaCost:1 G\nTypes:Instant\nA:SP$ GainLife | LifeAmount$ 1\n"},
    {"rush", "Name:Test Rush\nManaCost:R\nTypes:Instant\nA:SP$ Pump | ValidTgts$ Creature.YouCtrl | NumAtt$ +2\n"},
    // Satsuki, the Living Lore under another name (#4732).
    {"keeper", "Name:Test Keeper\nManaCost:G W\nTypes:Legendary Creature Human Druid\nPT:1/3\n"
               "A:AB$ PutCounterAll | Cost$ T | ValidCards$ Saga.YouCtrl | CounterType$ LORE | CounterNum$ 1 | "
               "SorcerySpeed$ True\n"},
    {"tale", "Name:Test Tale\nManaCost:2 W\nTypes:Enchantment Saga\nK:Chapter:3:DBOne,DBOne,DBOne\n"
             "SVar:DBOne:DB$ GainLife | LifeAmount$ 1\n"},
    {"engine", "Name:Test Engine\nManaCost:1\nTypes:Artifact\nA:AB$ GainLife | Cost$ 1 T | LifeAmount$ 1\n"},
    {"meadow", "Name:Test Meadow\nTypes:Land\n"},
    {"top", "Name:Test Top\nManaCost:1\nTypes:Artifact\n"
            "A:AB$ RearrangeTopOfLibrary | Cost$ 0 | Defined$ You | NumCards$ 3\n"
            "A:AB$ Draw | Cost$ T | Defined$ You | NumCards$ 1 | SubAbility$ DBChangeZone\n"
            "SVar:DBChangeZone:DB$ ChangeZone | Defined$ Self | Origin$ Battlefield | Destination$ Library | "
            "LibraryPosition$ 0\n"},
    {"clock", "Name:Test Clock\nManaCost:2\nTypes:Artifact\n"
              "A:AB$ Draw | Cost$ T | Defined$ You | NumCards$ 1 | SubAbility$ DBExile\n"
              "SVar:DBExile:DB$ ChangeZone | Origin$ Battlefield | Destination$ Exile\n"},
    {"flicker", "Name:Test Flicker\nManaCost:2\nTypes:Artifact\n"
                "A:AB$ ChangeZone | Cost$ 0 | Defined$ Self | Origin$ Battlefield | Destination$ Exile | "
                "SubAbility$ DBReturn\n"
                "SVar:DBReturn:DB$ ChangeZone | Defined$ Self | Origin$ Exile | Destination$ Battlefield\n"},
    {"sphere", "Name:Test Sphere\nManaCost:2\nTypes:Artifact\n"
               "A:AB$ ChangeZone | Cost$ 0 | Defined$ Self | Origin$ Battlefield | Destination$ Exile | "
               "SubAbility$ DBExileAll\n"
               "SVar:DBExileAll:DB$ ChangeZoneAll | Origin$ Battlefield | Destination$ Exile | "
               "ChangeType$ Creature.cmcLEY\n"
               "SVar:Y:Count$CardCounters.VOID\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"watcher", "Name:Test Watcher\nManaCost:G\nTypes:Creature Elf\nPT:1/1\n"
                "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Land | "
                "TriggerZones$ Battlefield | Static$ True | Execute$ TrigLife | TriggerDescription$ Landfall.\n"
                "SVar:TrigLife:DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ 1\n"},
    {"elf", "Name:Test Elf\nManaCost:1 G\nTypes:Creature Elf\nPT:1/1\n"
            "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | "
            "Execute$ TrigLife | TriggerDescription$ When CARDNAME enters, gain 1 life.\n"
            "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Gain1", "Test Bear", "Test Elf", "Test Rush", "Test Watcher", "Test Top",
                             "Test Clock", "Test Flicker", "Test Sphere", "Test Keeper", "Test Tale", "Test Engine"}) {
        for (int i = 0; i < 4; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 60; ++i) {
        deck.addCard("Test Meadow", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class UndoTopRewindTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};
    QuietUserInterface *judgeUi = nullptr;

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
        game->setActivePhase(3); // the first main phase, where lands are played
    }

    void TearDown() override
    {
        delete game;
        delete judgeUi;
        for (auto *ui : uis) {
            delete ui;
        }
        rng = nullptr;
    }

    /// Moves the first library card called @p name to @p zone (outside any command, so no entry).
    static Server_Card *put(Server_Player *player, const QString &name, const char *zone)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *to = player->getZones().value(zone);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                const QList<Server_Card *> already = to->getCards();
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, to, 0, 0), Response::RespOk);
                for (Server_Card *card : to->getCards()) { // a zone may put the card at either end
                    if (!already.contains(card)) {
                        return card;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static Response::ResponseCode run(Server_Player *player, const GameCommand &command)
    {
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->processGameCommand(command, rc, ges);
    }

    static GameCommand moveCommand(Server_Player *player, const char *from, const char *to, Server_Card *card)
    {
        GameCommand command;
        auto *move = command.MutableExtension(Command_MoveCard::ext);
        move->set_start_player_id(player->getPlayerId());
        move->set_start_zone(from);
        move->set_target_player_id(player->getPlayerId());
        move->set_target_zone(to);
        move->set_x(0);
        move->set_y(0);
        move->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        return command;
    }

    static GameCommand tokenCommand(const char *name)
    {
        GameCommand command;
        auto *token = command.MutableExtension(Command_CreateToken::ext);
        token->set_zone(ZoneNames::TABLE);
        token->set_card_name(name);
        token->set_pt("1/1");
        token->set_destroy_on_zone_change(true);
        token->set_x(2);
        token->set_y(1);
        return command;
    }

    static GameCommand resolveCommand(Server_Card *card)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card->getId());
        return command;
    }

    Response::ResponseCode undo(Server_Player *player, std::optional<int> toId = std::nullopt)
    {
        GameCommand command;
        auto *undoCmd = command.MutableExtension(Command_UndoResolve::ext);
        if (toId) {
            undoCmd->set_to_record_id(*toId);
        }
        return run(player, command);
    }

    QStringList dump() const
    {
        return gamedump::dumpState(game);
    }

    void expectSame(const QStringList &want)
    {
        EXPECT_TRUE(dump() == want) << gamedump::firstDifference(want, dump()).toStdString();
    }

    int entries() const
    {
        return game->resolveRecordCount();
    }

    const ResolveRecord &newest() const
    {
        return game->lastUndoEntry();
    }

    static int handIndex(Server_Player *player, const Server_Card *card)
    {
        return int(player->getZones().value(ZoneNames::HAND)->getCards().indexOf(const_cast<Server_Card *>(card)));
    }

    /// The player whose turn it is (the one whose commands the manual-play checks allow).
    Server_Player *active() const
    {
        return players[game->getActivePlayer()];
    }
};

/** @file undo_top_rewind_test.cpp
 *  @brief The history gets an entry published the moment a land is played, "rewind to here" restores the state just
 *         before the picked entry, and every action of a Sensei's Divining Top style card undoes exactly.
 */

bool publishesHistory(const GameEventStorage &ges)
{
    for (const auto *item : ges.getGameEventList()) {
        if (item->getGameEvent().HasExtension(Event_ResolveHistoryChanged::ext)) {
            return true;
        }
    }
    return false;
}

QList<int> libraryIds(Server_Player *player)
{
    QList<int> ids;
    for (const Server_Card *c : player->getZones().value(ZoneNames::DECK)->getCards()) {
        ids.append(c->getId());
    }
    return ids;
}

TEST_F(UndoTopRewindTest, PlayingALandPublishesTheHistoryInTheSameCommand)
{
    Server_Player *p = active();
    Server_Card *land = put(p, "Test Meadow", ZoneNames::HAND);
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(p->processGameCommand(moveCommand(p, ZoneNames::HAND, ZoneNames::TABLE, land), rc, ges),
              Response::RespOk);
    EXPECT_TRUE(publishesHistory(ges)) << "the land's entry waits for the next command";
}

TEST_F(UndoTopRewindTest, RewindToAnEarlyEntryRestoresTheStateJustBeforeIt)
{
    Server_Player *p = active();
    Server_Card *land = put(p, "Test Meadow", ZoneNames::HAND);
    Server_Card *bear = put(p, "Test Bear", ZoneNames::HAND);
    Server_Card *elf = put(p, "Test Elf", ZoneNames::HAND);
    ASSERT_EQ(run(p, moveCommand(p, ZoneNames::HAND, ZoneNames::TABLE, land)), Response::RespOk);
    const QStringList afterLand = dump();
    const int entriesAfterLand = entries();
    ASSERT_EQ(run(p, moveCommand(p, ZoneNames::HAND, ZoneNames::TABLE, bear)), Response::RespOk);
    const int bearEntryId = newest().id;
    const QStringList beforeBear = afterLand;
    ASSERT_EQ(run(p, moveCommand(p, ZoneNames::HAND, ZoneNames::TABLE, elf)), Response::RespOk);
    GameCommand draw;
    draw.MutableExtension(Command_DrawCards::ext)->set_number(2);
    ASSERT_EQ(run(p, draw), Response::RespOk);
    ASSERT_GT(entries(), entriesAfterLand + 1);

    ASSERT_EQ(undo(p, bearEntryId), Response::RespOk);
    EXPECT_EQ(entries(), entriesAfterLand);
    expectSame(beforeBear);
    EXPECT_EQ(land->getZone()->getName(), QString(ZoneNames::TABLE));
}

class TopFixture : public UndoTopRewindTest
{
protected:
    Server_Card *top = nullptr;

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

    Response::ResponseCode activate(Server_Player *p, int index, GameEventStorage &ges)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_ActivateAbility::ext);
        cmd->set_card_id(top->getId());
        cmd->set_ability_index(index);
        cmd->set_pay_cost(true);
        ResponseContainer rc(0);
        return p->processGameCommand(command, rc, ges);
    }

    /// Resolves the newest stack card; answers an order prompt (reversing) when one comes up.
    void resolveStack(Server_Player *p)
    {
        const QList<Server_Card *> stack = p->getZones().value(ZoneNames::STACK)->getCards();
        ASSERT_FALSE(stack.isEmpty());
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(stack.last()->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(p->processGameCommand(command, rc, ges), Response::RespOk);
        const Event_PromptRequest request = requestOf(ges);
        if (request.prompt().options_size() > 0) {
            Command_PromptResponse answer;
            answer.set_prompt_id(request.prompt().prompt_id());
            for (int o = request.prompt().options_size() - 1; o >= 0; --o) {
                answer.add_option(unsigned(o));
            }
            GameCommand answerCommand;
            *answerCommand.MutableExtension(Command_PromptResponse::ext) = answer;
            GameEventStorage done;
            ASSERT_EQ(p->processGameCommand(answerCommand, rc, done), Response::RespOk);
        }
    }

    /// Moves `top` between zones outside any command (so no history entry), as a removal or a return would.
    void moveTop(Server_Player *p, const char *from, const char *to)
    {
        CardToMove move;
        move.set_card_id(top->getId());
        GameEventStorage ges;
        ASSERT_EQ(p->moveCard(ges, p->getZones().value(from), {&move}, p->getZones().value(to), 0, 0),
                  Response::RespOk);
        ASSERT_EQ(top->getZone()->getName(), QString(to));
    }

    /// Resolves the ability on the stack, whose source is no longer the permanent it was: a card is drawn, `top` stays
    /// in @p zone and one notice says so. Then undoes it, and checks that a second resolve does the same.
    void expectDrawsAndLeavesSource(Server_Player *p, const char *zone)
    {
        const QStringList before = dump();
        const int entriesBefore = entries();
        Server_CardZone *hand = p->getZones().value(ZoneNames::HAND);
        const int handBefore = int(hand->getCards().size());
        for (int pass = 0; pass < 2; ++pass) {
            const QList<Server_Card *> stack = p->getZones().value(ZoneNames::STACK)->getCards();
            ASSERT_EQ(stack.size(), 1);
            ResponseContainer rc(0);
            GameEventStorage ges;
            ASSERT_EQ(p->processGameCommand(resolveCommand(stack.first()), rc, ges), Response::RespOk);
            int notices = 0;
            for (const auto *item : ges.getGameEventList()) {
                const GameEvent &event = item->getGameEvent();
                if (event.HasExtension(Event_GameLogNotice::ext) &&
                    QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason())
                        .contains(QStringLiteral("no longer the permanent it was"))) {
                    ++notices;
                }
            }
            EXPECT_EQ(notices, 1);
            EXPECT_EQ(hand->getCards().size(), handBefore + 1) << "the draw still happens";
            EXPECT_EQ(top->getZone()->getName(), QString(zone)) << "the source is not moved";
            EXPECT_TRUE(p->getZones().value(ZoneNames::STACK)->getCards().isEmpty());
            while (entries() > entriesBefore) {
                ASSERT_EQ(undo(p), Response::RespOk);
            }
            expectSame(before);
        }
    }

    void castTop(Server_Player *p)
    {
        top = put(p, "Test Top", ZoneNames::HAND);
        ASSERT_NE(top, nullptr);
        ASSERT_EQ(run(p, moveCommand(p, ZoneNames::HAND, ZoneNames::STACK, top)), Response::RespOk);
        resolveStack(p);
        ASSERT_EQ(top->getZone()->getName(), QString(ZoneNames::TABLE));
    }
};

TEST_F(TopFixture, UndoOfCastingTheTopReturnsItToHandAndTheStackIsEmpty)
{
    Server_Player *p = active();
    top = put(p, "Test Top", ZoneNames::HAND);
    const QStringList start = dump();
    ASSERT_EQ(run(p, moveCommand(p, ZoneNames::HAND, ZoneNames::STACK, top)), Response::RespOk);
    const QStringList onStack = dump();
    resolveStack(p);
    ASSERT_EQ(top->getZone()->getName(), QString(ZoneNames::TABLE));
    while (entries() > 0 && top->getZone()->getName() != QString(ZoneNames::HAND)) {
        ASSERT_EQ(undo(p), Response::RespOk);
    }
    expectSame(start);
}

TEST_F(TopFixture, UndoOfLookAndReorderPutsTheTopThreeBackInOrder)
{
    Server_Player *p = active();
    castTop(p);
    const QList<int> lib = libraryIds(p);
    GameEventStorage ges;
    ASSERT_EQ(activate(p, 0, ges), Response::RespOk);
    const QStringList onStack = dump(); // the ability waits on the stack: activating is not a history entry
    const int entriesBefore2 = entries();
    if (!p->getZones().value(ZoneNames::STACK)->getCards().isEmpty()) {
        resolveStack(p);
    }
    EXPECT_NE(libraryIds(p), lib) << "the reversed order took effect";
    EXPECT_EQ(libraryIds(p).size(), lib.size());
    while (entries() > entriesBefore2) {
        ASSERT_EQ(undo(p), Response::RespOk);
    }
    EXPECT_EQ(libraryIds(p), lib);
    expectSame(onStack);
}

TEST_F(TopFixture, UndoOfDrawAndPutTopOnLibraryRestoresHandLibraryAndTopOnTable)
{
    Server_Player *p = active();
    castTop(p);
    const QList<int> lib = libraryIds(p);
    GameEventStorage ges;
    ASSERT_EQ(activate(p, 1, ges), Response::RespOk);
    const QStringList onStack = dump(); // the ability waits on the stack: activating is not a history entry
    const int entriesBefore2 = entries();
    if (!p->getZones().value(ZoneNames::STACK)->getCards().isEmpty()) {
        resolveStack(p);
    }
    EXPECT_EQ(top->getZone()->getName(), QString(ZoneNames::DECK)) << "top went to the library";
    while (entries() > entriesBefore2) {
        ASSERT_EQ(undo(p), Response::RespOk);
    }
    EXPECT_EQ(libraryIds(p), lib);
    expectSame(onStack);
}

// #4174: the Top was destroyed with its ability on the stack.
TEST_F(TopFixture, DrawStillHappensWhenTheTopHasLeft)
{
    Server_Player *p = active();
    castTop(p);
    GameEventStorage ges;
    ASSERT_EQ(activate(p, 1, ges), Response::RespOk);
    moveTop(p, ZoneNames::TABLE, ZoneNames::GRAVE);
    expectDrawsAndLeavesSource(p, ZoneNames::GRAVE);
}

// CR 400.7: a Top that left and came back is a new object, which the ability doesn't move.
TEST_F(TopFixture, ATopThatCameBackIsNotPutOnTheLibrary)
{
    Server_Player *p = active();
    castTop(p);
    GameEventStorage ges;
    ASSERT_EQ(activate(p, 1, ges), Response::RespOk);
    moveTop(p, ZoneNames::TABLE, ZoneNames::GRAVE);
    moveTop(p, ZoneNames::GRAVE, ZoneNames::TABLE);
    expectDrawsAndLeavesSource(p, ZoneNames::TABLE);
}

// #4066: "Exile CARDNAME" with no Defined$ (Midnight Clock) follows the same rule.
TEST_F(TopFixture, SelfExileIsSkippedWhenTheSourceHasLeftOrCameBack)
{
    Server_Player *p = active();
    top = put(p, "Test Clock", ZoneNames::TABLE);
    ASSERT_NE(top, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(activate(p, 0, ges), Response::RespOk);
    moveTop(p, ZoneNames::TABLE, ZoneNames::GRAVE);
    expectDrawsAndLeavesSource(p, ZoneNames::GRAVE);
    moveTop(p, ZoneNames::GRAVE, ZoneNames::TABLE);
    expectDrawsAndLeavesSource(p, ZoneNames::TABLE);
}

// A later link that names the source can't be judged once the move is skipped: the whole ability stays by hand, and a
// card something else exiled is not returned.
TEST_F(TopFixture, AFlickerWhoseSourceWasExiledIsLeftByHand)
{
    Server_Player *p = active();
    top = put(p, "Test Flicker", ZoneNames::TABLE);
    ASSERT_NE(top, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(activate(p, 0, ges), Response::RespOk);
    moveTop(p, ZoneNames::TABLE, ZoneNames::EXILE);
    const QList<Server_Card *> stack = p->getZones().value(ZoneNames::STACK)->getCards();
    ASSERT_EQ(stack.size(), 1);
    ResponseContainer rc(0);
    GameEventStorage refused;
    EXPECT_NE(p->processGameCommand(resolveCommand(stack.first()), rc, refused), Response::RespOk);
    QString why;
    for (const auto *item : refused.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_GameLogNotice::ext)) {
            why += QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
        }
    }
    EXPECT_TRUE(why.contains(QStringLiteral("no longer the permanent this ability came from"))) << why.toStdString();
    EXPECT_EQ(top->getZone()->getName(), QString(ZoneNames::EXILE));
}

// The same for a link that reads the source only through an amount inside its selector (Sphere of Annihilation).
TEST_F(TopFixture, ASphereWhoseSourceWasExiledIsLeftByHand)
{
    Server_Player *p = active();
    top = put(p, "Test Sphere", ZoneNames::TABLE);
    ASSERT_NE(top, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(activate(p, 0, ges), Response::RespOk);
    moveTop(p, ZoneNames::TABLE, ZoneNames::EXILE);
    const QList<Server_Card *> stack = p->getZones().value(ZoneNames::STACK)->getCards();
    ASSERT_EQ(stack.size(), 1);
    ResponseContainer rc(0);
    GameEventStorage refused;
    EXPECT_NE(p->processGameCommand(resolveCommand(stack.first()), rc, refused), Response::RespOk);
    QString why;
    for (const auto *item : refused.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_GameLogNotice::ext)) {
            why += QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
        }
    }
    EXPECT_TRUE(why.contains(QStringLiteral("no longer the permanent this ability came from"))) << why.toStdString();
    EXPECT_EQ(top->getZone()->getName(), QString(ZoneNames::EXILE));
}

TEST_F(TopFixture, RewindAcrossEveryTopActionRestoresTheStateBeforeTheCast)
{
    Server_Player *p = active();
    top = put(p, "Test Top", ZoneNames::HAND);
    const QStringList start = dump();
    const QList<int> lib = libraryIds(p);
    ASSERT_EQ(run(p, moveCommand(p, ZoneNames::HAND, ZoneNames::STACK, top)), Response::RespOk);
    const int firstId = newest().id;
    resolveStack(p);
    GameEventStorage a;
    ASSERT_EQ(activate(p, 0, a), Response::RespOk);
    if (!p->getZones().value(ZoneNames::STACK)->getCards().isEmpty()) {
        resolveStack(p);
    }
    GameEventStorage b;
    ASSERT_EQ(activate(p, 1, b), Response::RespOk);
    if (!p->getZones().value(ZoneNames::STACK)->getCards().isEmpty()) {
        resolveStack(p);
    }
    ASSERT_EQ(undo(p, firstId), Response::RespOk);
    EXPECT_EQ(libraryIds(p), lib);
    expectSame(start);
}

class OwnTapUndoTest : public TopFixture
{
protected:
    Server_Card *keeper = nullptr;
    Server_Card *tale = nullptr;

    void setUpKeeper(Server_Player *p)
    {
        keeper = put(p, "Test Keeper", ZoneNames::TABLE);
        tale = put(p, "Test Tale", ZoneNames::TABLE);
        ASSERT_TRUE(keeper && tale);
        keeper->setSummoningSick(false);
        // The first command writes the P/T text of a card put here outside any command; chat makes no undo entry.
        GameCommand say;
        say.MutableExtension(Command_GameSay::ext)->set_message("ready");
        ASSERT_EQ(run(p, say), Response::RespOk);
    }

    /// Activates as the client does for a cost of only {T}: without pay_cost.
    Response::ResponseCode activateKeeper(Server_Player *p)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_ActivateAbility::ext);
        cmd->set_card_id(keeper->getId());
        cmd->set_ability_index(0);
        return run(p, command);
    }

    static int stackSize(Server_Player *p)
    {
        return int(p->getZones().value(ZoneNames::STACK)->getCards().size());
    }

    static Server_Counter *manaCounter(Server_Player *p, const QString &name)
    {
        for (Server_Counter *counter : p->getCounters()) {
            if (counter->getName() == name) {
                return counter;
            }
        }
        return nullptr;
    }
};

// #4732: the tap is part of the activation's own entry, so one undo takes both back and activating again pays again.
TEST_F(OwnTapUndoTest, TheTapIsUndoneWithTheActivationAndPaidAgain)
{
    Server_Player *p = active();
    setUpKeeper(p);
    const QStringList start = dump();
    const int entriesBefore = entries();
    for (int pass = 0; pass < 2; ++pass) {
        ASSERT_EQ(activateKeeper(p), Response::RespOk);
        EXPECT_TRUE(keeper->getTapped());
        EXPECT_EQ(stackSize(p), 1);
        EXPECT_EQ(entries(), entriesBefore + 1) << "the activation has an entry of its own";
        ASSERT_EQ(undo(p), Response::RespOk);
        EXPECT_FALSE(keeper->getTapped());
        EXPECT_EQ(entries(), entriesBefore);
        expectSame(start);
    }
}

TEST_F(OwnTapUndoTest, ARewindOverAResolvedAbilityUntapsItsSource)
{
    Server_Player *p = active();
    setUpKeeper(p);
    const QStringList start = dump();
    for (int pass = 0; pass < 2; ++pass) {
        ASSERT_EQ(activateKeeper(p), Response::RespOk);
        const int activation = newest().id;
        const QStringList activated = dump();
        resolveStack(p);
        EXPECT_EQ(tale->getCounters().value(tale->counterIdForType(QStringLiteral("lore")), 0), 1);
        ASSERT_EQ(undo(p), Response::RespOk); // only the resolve: the cost stays paid
        EXPECT_TRUE(keeper->getTapped());
        expectSame(activated);
        resolveStack(p);
        ASSERT_EQ(undo(p, activation), Response::RespOk);
        EXPECT_FALSE(keeper->getTapped());
        expectSame(start);
    }
}

// {1}, {T}: the tap goes with the mana it was paid with, and names no card that a rewind past the cast could trip on.
TEST_F(OwnTapUndoTest, ARewindPastTheCastOfASourceThatPaidManaAndItsTapIsNotRefused)
{
    Server_Player *p = active();
    top = put(p, "Test Engine", ZoneNames::HAND);
    Server_Counter *green = manaCounter(p, QStringLiteral("g"));
    ASSERT_TRUE(top && green);
    ASSERT_TRUE(green->setCount(1));
    ASSERT_EQ(run(p, moveCommand(p, ZoneNames::HAND, ZoneNames::STACK, top)), Response::RespOk);
    const int cast = newest().id;
    resolveStack(p);
    GameEventStorage ges;
    ASSERT_EQ(activate(p, 0, ges), Response::RespOk);
    EXPECT_TRUE(top->getTapped());
    EXPECT_EQ(green->getCount(), 0);
    resolveStack(p);

    ASSERT_EQ(undo(p, cast), Response::RespOk);
    EXPECT_EQ(top->getZone()->getName(), QString(ZoneNames::HAND));
    EXPECT_FALSE(top->getTapped());
    EXPECT_EQ(green->getCount(), 1) << "the mana is back";
    EXPECT_EQ(stackSize(p), 0);
}

} // namespace
