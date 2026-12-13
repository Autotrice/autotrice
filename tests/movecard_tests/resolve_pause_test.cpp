#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_draw_cards.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_closed.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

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
    void sendProtocolItem(const GameEventContainer &item) override
    {
        for (const GameEvent &event : item.event_list()) {
            sent.append(event);
        }
    }
    QList<GameEvent> sent; ///< every game event this client received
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
    {"recoil",
     "Name:Test Recoil\nManaCost:U\nTypes:Instant\nA:SP$ ChangeZone | ValidTgts$ Permanent | Origin$ Battlefield | "
     "Destination$ Hand | SubAbility$ DBPick\nSVar:DBPick:DB$ Discard | Defined$ TargetedOwner | NumCards$ 1 | Mode$ "
     "TgtChoose\n"},
    {"levy",
     "Name:Test Levy\nManaCost:B\nTypes:Sorcery\nA:SP$ Token | TokenAmount$ 1 | TokenScript$ g_1_1_snake_test | "
     "TokenOwner$ You | SubAbility$ DBPick\nSVar:DBPick:DB$ Sacrifice | Defined$ You | SacValid$ Creature | Amount$ "
     "1\n"},
    {"study",
     "Name:Test Study\nManaCost:U\nTypes:Sorcery\nA:SP$ ChangeZone | ValidTgts$ Artifact | Origin$ Battlefield | "
     "Destination$ Hand | SubAbility$ DBDraw\n"
     "SVar:DBDraw:DB$ Draw | Defined$ You | NumCards$ 1 | SubAbility$ DBPick\nSVar:DBPick:DB$ Discard | Defined$ "
     "TargetedOwner | NumCards$ 1 | Mode$ TgtChoose\n"},
    {"barrow",
     "Name:Test Barrow\nManaCost:2\nTypes:Enchantment\n"
     "R:Event$ Moved | ActiveZones$ Battlefield | ValidCard$ Creature | Destination$ Graveyard | ReplaceWith$ Exiled\n"
     "SVar:Exiled:DB$ ChangeZone | Origin$ All | Destination$ Exile | Defined$ ReplacedCard\n"},
    {"kiln",
     "Name:Test Kiln\nManaCost:2\nTypes:Enchantment\n"
     "R:Event$ Moved | ActiveZones$ Battlefield | ValidCard$ Artifact | Destination$ Graveyard | ReplaceWith$ Exiled\n"
     "SVar:Exiled:DB$ ChangeZone | Origin$ All | Destination$ Exile | Defined$ ReplacedCard\n"},
    {"witness",
     "Name:Test Witness\nManaCost:1 W\nTypes:Enchantment\nT:Mode$ ChangesZone | Origin$ Any | Destination$ "
     "Battlefield | ValidCard$ Creature.YouCtrl | TriggerZones$ Battlefield | Execute$ TrigGain | "
     "TriggerDescription$ Whenever a creature enters, gain 1 life.\nSVar:TrigGain:DB$ GainLife | Defined$ You | "
     "LifeAmount$ 1\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"rock", "Name:Test Rock\nManaCost:1\nTypes:Artifact\n"},
    {"leaf", "Name:Test Leaf\nManaCost:1\nTypes:Artifact\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Recoil", "Test Levy", "Test Study", "Test Barrow", "Test Kiln", "Test Witness",
                             "Test Rock", "Test Leaf", "Test Bear"}) {
        for (int i = 0; i < 8; ++i) {
            deck.addCard(name, "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

int snakesOn(Server_Player *player)
{
    int n = 0;
    for (const Server_Card *card : player->getZones().value(ZoneNames::TABLE)->getCards()) {
        n += card->getTokenScript() == QLatin1String("g_1_1_snake_test") ? 1 : 0;
    }
    return n;
}

int partialNotices(const GameEventStorage &ges)
{
    int n = 0;
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_GameLogNotice::ext) &&
            event.GetExtension(Event_GameLogNotice::ext).notice_type() ==
                Event_GameLogNotice::CARD_PARTIALLY_RESOLVED) {
            ++n;
        }
    }
    return n;
}

/// The prompt requests @p ui was sent.
QList<ServerInfo_Prompt> promptsSentTo(const QuietUserInterface *ui)
{
    QList<ServerInfo_Prompt> prompts;
    for (const GameEvent &event : ui->sent) {
        if (event.HasExtension(Event_PromptRequest::ext)) {
            prompts.append(event.GetExtension(Event_PromptRequest::ext).prompt());
        }
    }
    return prompts;
}

class ResolvePauseTest : public ::testing::Test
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
        server.library.addTokenScript("c_a_clue_draw", "Name:Clue Token\nManaCost:no cost\nTypes:Artifact Clue\n");
        server.library.addTokenScript(
            "g_1_1_snake_test", "Name:Snake Token\nManaCost:no cost\nTypes:Creature Snake\nPT:1/1\nColors:green\n");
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
    }

    /// Moves the first card called @p name from the library to @p zone.
    static Server_Card *put(Server_Player *player, const QString &name, const char *zone)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *to = player->getZones().value(zone);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                const QList<Server_Card *> before = to->getCards();
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, to, 0, 0), Response::RespOk);
                for (Server_Card *card : to->getCards()) {
                    if (!before.contains(card)) {
                        return card;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    /// Every command goes through processGameCommand, as a client's does: that is where triggers are held or offered.
    static Response::ResponseCode run(Server_Player *player, const GameCommand &command, GameEventStorage &ges)
    {
        ResponseContainer rc(0);
        return player->processGameCommand(command, rc, ges);
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card->getId());
        return run(player, command, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_UndoResolve::ext);
        GameEventStorage ges;
        return run(player, command, ges);
    }

    /// Answers the open question with the option for card @p cardId.
    Response::ResponseCode answer(Server_Player *player, int cardId, GameEventStorage &ges)
    {
        const PendingResolve *pending = game->getPendingResolve();
        if (!pending) {
            ADD_FAILURE() << "no question is open";
            return Response::RespContextError;
        }
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_PromptResponse::ext);
        cmd->set_prompt_id(pending->promptId);
        for (int i = 0; i < pending->spec.options.size(); ++i) {
            if (pending->spec.options[i].cardId == cardId) {
                cmd->add_option(i);
                return run(player, command, ges);
            }
        }
        ADD_FAILURE() << "card " << cardId << " is not an option";
        return Response::RespContextError;
    }

    /// Moves a card between two of @p player's own zones by hand.
    static Response::ResponseCode moveByHand(Server_Player *player, const char *from, const char *to, int cardId)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(from);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(cardId);
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(to);
        cmd->set_x(0);
        cmd->set_y(0);
        GameEventStorage ges;
        return run(player, command, ges);
    }

    static QStringList names(Server_Player *player, const char *zone)
    {
        QStringList out;
        for (const Server_Card *card : player->getZones().value(zone)->getCards()) {
            out.append(card->getName());
        }
        out.sort();
        return out;
    }

    static Server_Card *named(Server_Player *player, const char *zone, const QString &name)
    {
        for (Server_Card *card : player->getZones().value(zone)->getCards()) {
            if (card->getName() == name) {
                return card;
            }
        }
        return nullptr;
    }

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, const Server_Card *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(target->getZone()->getName().toStdString());
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    /// Player 1 controls a Leaf and holds a Rock; player 0 casts Test Recoil at the Leaf, which stops at the discard.
    Server_Card *recoilTheLeaf(GameEventStorage &ges)
    {
        Server_Card *leaf = put(players[1], "Test Leaf", ZoneNames::TABLE);
        put(players[1], "Test Rock", ZoneNames::HAND);
        Server_Card *spell = put(players[0], "Test Recoil", ZoneNames::STACK);
        EXPECT_EQ(arrow(players[0], spell, leaf), Response::RespOk);
        EXPECT_EQ(resolve(players[0], spell, ges), Response::RespOk);
        return spell;
    }

    static Server_Card *offerOn(Server_Player *player)
    {
        for (Server_Card *card : player->getZones().value(ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                return card;
            }
        }
        return nullptr;
    }
};

TEST_F(ResolvePauseTest, BounceThenOwnerDiscardsTheBouncedCard)
{
    startGame();
    GameEventStorage ges;
    recoilTheLeaf(ges);
    EXPECT_TRUE(names(players[1], ZoneNames::TABLE).isEmpty()) << "the first part has happened";
    EXPECT_EQ(names(players[1], ZoneNames::HAND), (QStringList{"Test Leaf", "Test Rock"}));
    const PendingResolve *pending = game->getPendingResolve();
    ASSERT_NE(pending, nullptr);
    EXPECT_EQ(pending->responderId, players[1]->getPlayerId());
    EXPECT_EQ(pending->spec.options.size(), 2);
    EXPECT_EQ(names(players[0], ZoneNames::STACK), QStringList{"Test Recoil"}) << "the spell waits on the stack";

    // Nothing else may resolve, and undo must not take back an earlier spell, while the question is open.
    GameEventStorage other;
    Server_Card *levy = put(players[0], "Test Levy", ZoneNames::STACK);
    EXPECT_EQ(resolve(players[0], levy, other), Response::RespContextError);
    EXPECT_NE(undoResolve(players[0]), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(snakesOn(players[0]), 0);

    GameEventStorage done;
    ASSERT_EQ(answer(players[1], named(players[1], ZoneNames::HAND, "Test Leaf")->getId(), done), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(names(players[1], ZoneNames::HAND), QStringList{"Test Rock"});
    EXPECT_EQ(names(players[1], ZoneNames::GRAVE), QStringList{"Test Leaf"});
    EXPECT_EQ(names(players[0], ZoneNames::STACK), QStringList{"Test Levy"});
    EXPECT_EQ(names(players[0], ZoneNames::GRAVE), QStringList{"Test Recoil"});
    EXPECT_EQ(partialNotices(done), 0);
}

/// With one card in hand there is nothing to choose: the whole spell resolves at once.
TEST_F(ResolvePauseTest, OnlyCardIsDiscardedWithoutAsking)
{
    startGame();
    Server_Card *leaf = put(players[1], "Test Leaf", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Recoil", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, leaf), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(names(players[1], ZoneNames::HAND).isEmpty());
    EXPECT_EQ(names(players[1], ZoneNames::GRAVE), QStringList{"Test Leaf"});
    EXPECT_EQ(names(players[0], ZoneNames::GRAVE), QStringList{"Test Recoil"});
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(names(players[1], ZoneNames::TABLE), QStringList{"Test Leaf"});
}

TEST_F(ResolvePauseTest, TimeoutKeepsFirstPart)
{
    startGame();
    GameEventStorage ges;
    recoilTheLeaf(ges);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    GameEventStorage closed;
    game->closePrompt(Event_PromptClosed::TIMEOUT, QStringLiteral("nobody answered in time"), closed);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(names(players[1], ZoneNames::HAND), (QStringList{"Test Leaf", "Test Rock"})) << "what ran stays";
    EXPECT_EQ(names(players[0], ZoneNames::STACK), QStringList{"Test Recoil"}) << "left to finish by hand";
    EXPECT_EQ(partialNotices(closed), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk) << "the part that ran can be undone";
    EXPECT_EQ(names(players[1], ZoneNames::TABLE), QStringList{"Test Leaf"});
    EXPECT_EQ(names(players[1], ZoneNames::HAND), QStringList{"Test Rock"});
    EXPECT_EQ(names(players[0], ZoneNames::STACK), QStringList{"Test Recoil"});
}

TEST_F(ResolvePauseTest, UndoAfterFinishRevertsAll)
{
    startGame();
    GameEventStorage ges;
    recoilTheLeaf(ges);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(answer(players[1], named(players[1], ZoneNames::HAND, "Test Leaf")->getId(), ges), Response::RespOk);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(names(players[1], ZoneNames::TABLE), QStringList{"Test Leaf"});
    EXPECT_EQ(names(players[1], ZoneNames::HAND), QStringList{"Test Rock"});
    EXPECT_TRUE(names(players[1], ZoneNames::GRAVE).isEmpty());
    EXPECT_EQ(names(players[0], ZoneNames::STACK), QStringList{"Test Recoil"});
    EXPECT_FALSE(game->hasResolveHistory()) << "both parts were one undo unit";
}

/// The token made by the first part is a legal pick, and undo takes both parts back.
TEST_F(ResolvePauseTest, NewTokenMayBeSacrificed)
{
    startGame();
    put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Levy", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const PendingResolve *pending = game->getPendingResolve();
    ASSERT_NE(pending, nullptr);
    EXPECT_EQ(pending->spec.options.size(), 2);
    int snakeId = -1;
    for (const Server_Card *card : players[0]->getZones().value(ZoneNames::TABLE)->getCards()) {
        snakeId = card->getTokenScript().isEmpty() ? snakeId : card->getId();
    }
    ASSERT_EQ(answer(players[0], snakeId, ges), Response::RespOk);
    EXPECT_EQ(names(players[0], ZoneNames::TABLE), QStringList{"Test Bear"});
    EXPECT_EQ(names(players[0], ZoneNames::GRAVE), QStringList{"Test Levy"});
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(names(players[0], ZoneNames::TABLE), QStringList{"Test Bear"});
    EXPECT_EQ(names(players[0], ZoneNames::STACK), QStringList{"Test Levy"});
}

TEST_F(ResolvePauseTest, ManualMoveMakesAnswerStale)
{
    startGame();
    GameEventStorage ges;
    recoilTheLeaf(ges);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    const int rockId = named(players[1], ZoneNames::HAND, "Test Rock")->getId();
    ASSERT_EQ(moveByHand(players[1], ZoneNames::HAND, ZoneNames::EXILE, rockId), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr) << "a hand move leaves the question open";
    GameEventStorage late;
    EXPECT_EQ(answer(players[1], rockId, late), Response::RespContextError);
    EXPECT_EQ(game->getPendingResolve(), nullptr) << "treated as unanswered";
    EXPECT_EQ(names(players[1], ZoneNames::HAND), QStringList{"Test Leaf"}) << "nothing else was discarded";
    EXPECT_EQ(names(players[1], ZoneNames::EXILE), QStringList{"Test Rock"});
    EXPECT_EQ(names(players[0], ZoneNames::STACK), QStringList{"Test Recoil"});
    EXPECT_EQ(partialNotices(late), 1);
}

TEST_F(ResolvePauseTest, OthersSeeNoOptions)
{
    startGame();
    GameEventStorage ges;
    recoilTheLeaf(ges);
    ges.sendToGame(game);
    for (int i = 0; i < 3; ++i) {
        const QList<ServerInfo_Prompt> prompts = promptsSentTo(uis[i]);
        ASSERT_EQ(prompts.size(), 1) << i;
        EXPECT_EQ(prompts.first().options_size(), i == 1 ? 2 : 0) << i;
        for (const char *hidden : {"Test Rock", "Test Leaf"}) {
            const bool shown = prompts.first().ShortDebugString().find(hidden) != std::string::npos;
            EXPECT_EQ(shown, i == 1) << i << hidden;
        }
    }
}

/// One batch of events has one private recipient: the caster's draw and the other player's question need two.
TEST_F(ResolvePauseTest, CastersDrawIsNotShownToTheDiscarder)
{
    startGame();
    put(players[1], "Test Rock", ZoneNames::HAND);
    Server_Card *leaf = put(players[1], "Test Leaf", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Study", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, leaf), Response::RespOk);
    for (auto *ui : uis) {
        ui->sent.clear();
    }
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ges.sendToGame(game);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    for (int i = 0; i < 3; ++i) {
        int cardsShown = 0;
        for (const GameEvent &event : uis[i]->sent) {
            if (event.HasExtension(Event_DrawCards::ext)) {
                cardsShown += event.GetExtension(Event_DrawCards::ext).cards_size();
            }
        }
        EXPECT_EQ(cardsShown, i == 0 ? 1 : 0) << i;
        const QList<ServerInfo_Prompt> prompts = promptsSentTo(uis[i]);
        ASSERT_EQ(prompts.size(), 1) << i;
        EXPECT_EQ(prompts.first().options_size(), i == 1 ? 2 : 0) << i;
    }
}

/// The token entering triggers the Witness, but its trigger goes on the stack only once the spell has finished.
TEST_F(ResolvePauseTest, TriggersWaitForTheLastPart)
{
    startGame();
    put(players[0], "Test Witness", ZoneNames::TABLE);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    const int bearId = bear->getId();
    Server_Card *spell = put(players[0], "Test Levy", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(snakesOn(players[0]), 1);
    EXPECT_EQ(offerOn(players[0]), nullptr) << "the spell has not finished resolving";
    ASSERT_EQ(answer(players[0], bearId, ges), Response::RespOk);
    EXPECT_NE(offerOn(players[0]), nullptr);
    EXPECT_EQ(names(players[0], ZoneNames::STACK).size(), 1) << "offered once";
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(offerOn(players[0]), nullptr) << "undo withdraws the trigger with the spell";
    EXPECT_EQ(names(players[0], ZoneNames::STACK), QStringList{"Test Levy"});
    EXPECT_EQ(names(players[0], ZoneNames::TABLE), (QStringList{"Test Bear", "Test Witness"}));
}

/// Only the paused spell's own triggers wait: a hand move made meanwhile offers its trigger at once.
TEST_F(ResolvePauseTest, HandMoveWhileWaitingOffersItsTriggerAtOnce)
{
    startGame();
    put(players[0], "Test Witness", ZoneNames::TABLE);
    const int bearId = put(players[0], "Test Bear", ZoneNames::TABLE)->getId();
    const int secondId = put(players[0], "Test Bear", ZoneNames::HAND)->getId();
    Server_Card *spell = put(players[0], "Test Levy", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(names(players[0], ZoneNames::STACK).size(), 1);
    ASSERT_EQ(moveByHand(players[0], ZoneNames::HAND, ZoneNames::TABLE, secondId), Response::RespOk);
    EXPECT_EQ(names(players[0], ZoneNames::STACK).size(), 2) << "the spell and the second Bear's trigger";
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(answer(players[0], bearId, ges), Response::RespOk);
    EXPECT_EQ(names(players[0], ZoneNames::STACK).size(), 2) << "the spell left and the token's trigger joined";
}

/// The caster may not start another resolve in the middle of this one, and undo must not reach back past it.
TEST_F(ResolvePauseTest, NothingResolvesOrIsUndoneWhilePaused)
{
    startGame();
    Server_Card *first = put(players[0], "Test Levy", ZoneNames::STACK); // an earlier resolve undo could reach
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], first, ges), Response::RespOk);
    ASSERT_EQ(game->getPendingResolve(), nullptr) << "its only creature was the token";
    ASSERT_TRUE(game->hasResolveHistory());
    Server_Card *other = put(players[0], "Test Levy", ZoneNames::STACK);
    recoilTheLeaf(ges);
    const PendingResolve *pending = game->getPendingResolve();
    ASSERT_NE(pending, nullptr);
    const int promptId = pending->promptId;
    EXPECT_EQ(resolve(players[0], other, ges), Response::RespContextError);
    EXPECT_EQ(undoResolve(players[0]), Response::RespContextError);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->promptId, promptId);
    EXPECT_EQ(snakesOn(players[0]), 0);
    EXPECT_EQ(names(players[0], ZoneNames::GRAVE), QStringList{"Test Levy"}) << "the earlier spell is untouched";
    EXPECT_EQ(names(players[1], ZoneNames::HAND), (QStringList{"Test Leaf", "Test Rock"}));
}

/// The late sacrifice is redirected as an immediate one is.
TEST_F(ResolvePauseTest, SacrificeFollowsAGraveyardReplacement)
{
    startGame();
    put(players[0], "Test Barrow", ZoneNames::TABLE);
    const int bearId = put(players[0], "Test Bear", ZoneNames::TABLE)->getId();
    Server_Card *spell = put(players[0], "Test Levy", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_EQ(answer(players[0], bearId, ges), Response::RespOk);
    EXPECT_EQ(names(players[0], ZoneNames::EXILE), QStringList{"Test Bear"});
    EXPECT_EQ(names(players[0], ZoneNames::GRAVE), QStringList{"Test Levy"});
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(names(players[0], ZoneNames::EXILE).isEmpty());
    EXPECT_EQ(names(players[0], ZoneNames::TABLE), (QStringList{"Test Barrow", "Test Bear"}));
}

/// A redirected discard is left to the players, late or not: no card is put into the wrong zone.
TEST_F(ResolvePauseTest, RedirectedDiscardIsLeftToThePlayers)
{
    startGame();
    put(players[2], "Test Kiln", ZoneNames::TABLE);
    GameEventStorage ges;
    recoilTheLeaf(ges);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    const int rockId = named(players[1], ZoneNames::HAND, "Test Rock")->getId();
    GameEventStorage late;
    EXPECT_EQ(answer(players[1], rockId, late), Response::RespContextError);
    EXPECT_EQ(names(players[1], ZoneNames::HAND), (QStringList{"Test Leaf", "Test Rock"}));
    EXPECT_TRUE(names(players[1], ZoneNames::GRAVE).isEmpty());
    EXPECT_EQ(names(players[0], ZoneNames::STACK), QStringList{"Test Recoil"});
    EXPECT_EQ(partialNotices(late), 1);
}

} // namespace
