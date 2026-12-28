/** @file must_block_chooser_test.cpp
 *  @brief MustBlock with Choices$ / Chooser$: the defending player picks which untapped creature they control must
 *         block the attacker (W24-10). Made-up cards; three players.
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
#include <QList>
#include <QProcessEnvironment>
#include <QString>
#include <gtest/gtest.h>
#include <iostream>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_draw_cards.pb.h>
#include <libcockatrice/protocol/pb/command_flip_card.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_set_phase_stops.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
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
    void sendProtocolItem(const GameEventContainer &container) override
    {
        for (const GameEvent &event : container.event_list()) {
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                notices.append(event.GetExtension(Event_GameLogNotice::ext).notice_type());
            }
        }
    }
    QList<int> notices;
    void sendProtocolItem(const RoomEvent &) override
    {
    }
};

/// A server with a card script library, as Servatrice has when game/forge_cardsfolder is set.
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
    {"boar", "Name:Test Boar\nManaCost:G\nTypes:Creature Boar\nPT:3/3\n"
             "T:Mode$ Attacks | ValidCard$ Card.Self | Execute$ TrigBlock\n"
             "SVar:TrigBlock:DB$ MustBlock | Choices$ Creature.untapped+DefenderCtrl | "
             "Chooser$ TriggeredDefendingPlayer\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"longboar", "Name:Test Long Boar\nManaCost:G\nTypes:Creature Boar\nPT:3/3\n"
                 "T:Mode$ Attacks | ValidCard$ Card.Self | Execute$ TrigBlock\n"
                 "SVar:TrigBlock:DB$ MustBlock | Choices$ Creature.untapped+DefenderCtrl | "
                 "Chooser$ TriggeredDefendingPlayer | Duration$ UntilEndOfCombat\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Test Boar", "main");
    deck.addCard("Test Long Boar", "main");
    for (int i = 0; i < 6; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

Event_PromptRequest requestOf(const GameEventStorage &ges)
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

class MustBlockChooserTest : public ::testing::Test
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
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from the library to the battlefield outside any command.
    static Server_Card *place(Server_Player *player, const QString &name)
    {
        const QList<Server_Card *> cards = zone(player, ZoneNames::DECK)->getCards();
        for (int index = 0; index < cards.size(); ++index) {
            if (cards[index]->getName() != name) {
                continue;
            }
            const QList<Server_Card *> before = zone(player, ZoneNames::TABLE)->getCards();
            CardToMove move;
            move.set_card_id(index); // hidden zones address a card by position
            GameEventStorage ges;
            EXPECT_EQ(
                player->moveCard(ges, zone(player, ZoneNames::DECK), {&move}, zone(player, ZoneNames::TABLE), 0, 0),
                Response::RespOk);
            for (Server_Card *card : zone(player, ZoneNames::TABLE)->getCards()) {
                if (!before.contains(card)) {
                    return card;
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static constexpr int kDeclareAttackers = 5;

    /// Declares @p card against @p defender and confirms; returns the offered trigger of player 0.
    Server_Card *attack(Server_Card *card, int defender)
    {
        game->setActivePhase(kDeclareAttackers);
        Command_DeclareAttacker declareCmd;
        declareCmd.set_card_id(card->getId());
        declareCmd.set_defender_player_id(defender);
        declareCmd.set_defender_card_id(-1);
        GameEventStorage ges;
        EXPECT_EQ(players[0]->cmdDeclareAttacker(declareCmd, rc, ges), Response::RespOk);
        ges.sendToGame(game);
        Command_ConfirmCombat confirmCmd;
        confirmCmd.set_step(Command_ConfirmCombat::ATTACKERS);
        confirmCmd.set_unconfirm(false);
        GameEventStorage confirmed;
        EXPECT_EQ(players[0]->cmdConfirmCombat(confirmCmd, rc, confirmed), Response::RespOk);
        confirmed.sendToGame(game);
        for (Server_Card *each : zone(players[0], ZoneNames::STACK)->getCards()) {
            if (each->isOfferedTrigger()) {
                return each;
            }
        }
        ADD_FAILURE() << "no trigger was offered";
        return nullptr;
    }

    /// Resolves the offered trigger as player 0; returns the prompt it asked.
    Event_PromptRequest resolve(Server_Card *offer, Response::ResponseCode expected = Response::RespOk)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(offer->getId());
        GameEventStorage ges;
        EXPECT_EQ(players[0]->cmdResolveCard(cmd, rc, ges), expected);
        return requestOf(ges);
    }

    Response::ResponseCode answer(Server_Player *who, const Event_PromptRequest &request, int option)
    {
        Command_PromptResponse reply;
        reply.set_prompt_id(request.prompt().prompt_id());
        reply.add_option(option);
        GameEventStorage ges;
        return who->cmdPromptResponse(reply, rc, ges);
    }

    int mustBlockBuffs() const
    {
        int count = 0;
        for (const EndOfTurnBuff &buff : game->getEotBuffs()) {
            count += buff.mustBlockAttackerCardId >= 0 ? 1 : 0;
        }
        return count;
    }
};

} // namespace

TEST_F(MustBlockChooserTest, SupportCheck)
{
    const auto reasons = [](const char *line) { return rules::checkAbilityLink(rules::ScriptAbility::parse(line)); };
    EXPECT_EQ(reasons("DB$ MustBlock | Choices$ Creature.untapped+DefenderCtrl | Chooser$ TriggeredDefendingPlayer"),
              QStringList{});
    EXPECT_NE(reasons("DB$ MustBlock | Choices$ Creature.untapped+DefenderCtrl | Chooser$ Player.Opponent"),
              QStringList{})
        << "several possible choosers stay manual";
    EXPECT_NE(reasons("DB$ MustBlock | Choices$ Creature.bogusProp+DefenderCtrl | Chooser$ TriggeredDefendingPlayer"),
              QStringList{});
}

TEST_F(MustBlockChooserTest, TheDefendingPlayerPicksAmongTheirOwnUntappedCreaturesAndUndoRemovesIt)
{
    startGame();
    Server_Card *boar = place(players[0], "Test Boar");
    Server_Card *tapped = place(players[1], "Test Bear");
    tapped->setTapped(true);
    Server_Card *first = place(players[1], "Test Bear");
    Server_Card *second = place(players[1], "Test Bear");
    Server_Card *bystander = place(players[2], "Test Bear");
    ASSERT_TRUE(boar && tapped && first && second && bystander);

    Server_Card *offer = attack(boar, 1);
    ASSERT_NE(offer, nullptr);
    const Event_PromptRequest request = resolve(offer);
    ASSERT_EQ(request.prompt().options_size(), 2) << "only the defender's untapped creatures";
    EXPECT_EQ(mustBlockBuffs(), 0) << "nothing happens until the defending player answers";
    EXPECT_NE(answer(players[0], request, 0), Response::RespOk) << "the attacker's controller doesn't choose";
    EXPECT_NE(answer(players[2], request, 0), Response::RespOk) << "nor does another opponent";
    ASSERT_EQ(answer(players[1], request, 1), Response::RespOk);

    ASSERT_EQ(mustBlockBuffs(), 1);
    const EndOfTurnBuff buff = [&] {
        for (const EndOfTurnBuff &each : game->getEotBuffs()) {
            if (each.mustBlockAttackerCardId >= 0) {
                return each;
            }
        }
        return EndOfTurnBuff();
    }();
    EXPECT_EQ(buff.targetPlayerId, players[1]->getPlayerId());
    EXPECT_TRUE(buff.targetCardId == first->getId() || buff.targetCardId == second->getId());
    EXPECT_NE(buff.targetCardId, tapped->getId());
    EXPECT_NE(buff.targetCardId, bystander->getId());
    EXPECT_EQ(buff.mustBlockAttackerCardId, boar->getId());
    EXPECT_EQ(buff.mustBlockAttackerPlayerId, players[0]->getPlayerId());

    Command_UndoResolve undo;
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdUndoResolve(undo, rc, ges), Response::RespOk);
    EXPECT_EQ(mustBlockBuffs(), 0);
}

TEST_F(MustBlockChooserTest, TheCreatureThePlayerAttackedChoosesNotAnotherOpponent)
{
    startGame();
    Server_Card *boar = place(players[0], "Test Boar");
    Server_Card *mine = place(players[1], "Test Bear");
    Server_Card *theirsA = place(players[2], "Test Bear");
    Server_Card *theirsB = place(players[2], "Test Bear");
    ASSERT_TRUE(boar && mine && theirsA && theirsB);

    Server_Card *offer = attack(boar, 2);
    ASSERT_NE(offer, nullptr);
    const Event_PromptRequest request = resolve(offer);
    ASSERT_EQ(request.prompt().options_size(), 2);
    EXPECT_NE(answer(players[1], request, 0), Response::RespOk) << "player 1 wasn't attacked";
    ASSERT_EQ(answer(players[2], request, 0), Response::RespOk);
    ASSERT_EQ(mustBlockBuffs(), 1);
    for (const EndOfTurnBuff &each : game->getEotBuffs()) {
        if (each.mustBlockAttackerCardId >= 0) {
            EXPECT_EQ(each.targetPlayerId, players[2]->getPlayerId());
        }
    }
}

TEST_F(MustBlockChooserTest, AnOnlyChoiceNeedsNoQuestion)
{
    startGame();
    Server_Card *boar = place(players[0], "Test Boar");
    Server_Card *only = place(players[1], "Test Bear");
    ASSERT_TRUE(boar && only);
    Server_Card *offer = attack(boar, 1);
    ASSERT_NE(offer, nullptr);
    const Event_PromptRequest request = resolve(offer);
    EXPECT_EQ(request.prompt().options_size(), 0) << "one candidate is chosen without asking";
    ASSERT_EQ(mustBlockBuffs(), 1);

    Command_UndoResolve undo;
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdUndoResolve(undo, rc, ges), Response::RespOk);
    ASSERT_EQ(mustBlockBuffs(), 0);
}

TEST_F(MustBlockChooserTest, NoUntappedCreatureMeansNothingToChoose)
{
    startGame();
    Server_Card *boar = place(players[0], "Test Boar");
    Server_Card *only = place(players[1], "Test Bear");
    ASSERT_TRUE(boar && only);
    only->setTapped(true);
    Server_Card *offer = attack(boar, 1);
    ASSERT_NE(offer, nullptr);
    EXPECT_EQ(resolve(offer).prompt().options_size(), 0);
    EXPECT_EQ(mustBlockBuffs(), 0);
}

// CR 511.2: "until end of combat" lapses with the combat phase, so the buff carries that duration.
TEST_F(MustBlockChooserTest, UntilEndOfCombatIsKeptAsAnEndOfCombatBuff)
{
    startGame();
    Server_Card *boar = place(players[0], "Test Long Boar");
    place(players[1], "Test Bear");
    ASSERT_TRUE(boar);
    Server_Card *offer = attack(boar, 1);
    ASSERT_NE(offer, nullptr);
    (void)resolve(offer); // one candidate: taken without asking
    ASSERT_EQ(mustBlockBuffs(), 1);
    bool endOfCombat = false;
    for (const EndOfTurnBuff &buff : game->getEotBuffs()) {
        if (buff.mustBlockAttackerCardId >= 0) {
            endOfCombat = buff.duration.kind == serverrules::Duration::Kind::EndOfCombat;
        }
    }
    EXPECT_TRUE(endOfCombat) << "not an end-of-turn buff";
}
