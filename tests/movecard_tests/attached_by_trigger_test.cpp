/** @file attached_by_trigger_test.cpp
 *  @brief ATTACHED-BY-VALID: `Card.AttachedBy` / `EquippedBy` / `EnchantedBy` in trigger Valid* selectors, with the
 *         real Drossclaw (Attacks) and Bequeathal (dies) scripts; skipped when FORGE_CARDSFOLDER is unset.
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
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    // Mode$ Attached: the host watches for anything attaching to it, the attachment watches for attaching itself.
    {"host", "Name:Test Host\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"
             "T:Mode$ Attached | ValidSource$ Aura | ValidTarget$ Card.Self | Execute$ TrigLife\n"
             "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"blade", "Name:Test Blade\nManaCost:1\nTypes:Artifact Equipment\n"
              "T:Mode$ Attached | ValidSource$ Card.Self | ValidTarget$ Creature | Execute$ TrigLife\n"
              "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"aura", "Name:Test Aura\nManaCost:G\nTypes:Enchantment Aura\nK:Enchant:Creature\n"
             "A:SP$ Attach | Cost$ G | ValidTgts$ Creature\n"},
    // Saw: the cost can be neither the attacker nor the Saw itself.
    {"saw", "Name:Test Saw\nManaCost:2\nTypes:Artifact Equipment\n"
            "T:Mode$ Attacks | ValidCard$ Card.EquippedBy | Execute$ TrigDraw\n"
            "SVar:TrigDraw:AB$ Draw | Cost$ Sac<1/Permanent.Other+NotDefinedTriggeredAttacker/another permanent>\n"},
    // A host whose Attached trigger compares the host with the source: not read yet, so it stays manual.
    {"oddhost", "Name:Test Odd Host\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"
                "T:Mode$ Attached | ValidSource$ Aura | ValidTarget$ Card.Self | "
                "TargetRelativeToSource$ Permanent.nonLand | Execute$ TrigLife\n"
                "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
};

/// Real Forge scripts (FORGE_CARDSFOLDER); the tests skip when it is unset.
QString realScript(const QString &file)
{
    const QString folder = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    QFile f(folder + "/" + file);
    return !folder.isEmpty() && f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
}

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 4; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (const char *name : {"Test Host", "Test Blade", "Test Aura", "Test Odd Host", "Test Saw"}) {
        deck.addCard(name, "main");
    }
    if (!realScript("d/drossclaw.txt").isEmpty()) {
        deck.addCard("Drossclaw", "main");
        deck.addCard("Bequeathal", "main");
        deck.addCard("Bequeathal", "main");
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class AttachedByTest : public ::testing::Test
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
        for (const char *file : {"d/drossclaw.txt", "b/bequeathal.txt"}) {
            if (const QString text = realScript(file); !text.isEmpty()) {
                server.library.addScript(file, text);
            }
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

    void startGame(bool automate = true)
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
                          .automateCardEffects = automate};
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
        ASSERT_EQ(game->getActivePlayer(), players[0]->getPlayerId());
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from the library to @p to (a zone name) outside any command.
    static Server_Card *place(Server_Player *player, const QString &name, const char *to)
    {
        for (const char *from : {ZoneNames::DECK, ZoneNames::HAND}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int index = 0; index < cards.size(); ++index) {
                if (cards[index]->getName() != name || from == to) {
                    continue;
                }
                const QList<Server_Card *> before = zone(player, to)->getCards();
                CardToMove move;
                move.set_card_id(index); // hidden zones address a card by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0), Response::RespOk);
                for (Server_Card *card : zone(player, to)->getCards()) {
                    if (!before.contains(card)) {
                        return card;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    /// A client's Command_MoveCard of @p card from @p from to the same player's @p to.
    Response::ResponseCode moveCmd(Server_Player *player, Server_Card *card, const char *from, const char *to,
                                   int faceDown = -1)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(from);
        CardToMove *item = cmd->mutable_cards_to_move()->add_card();
        item->set_card_id(card->getId());
        if (faceDown >= 0) {
            item->set_face_down(faceDown != 0);
        }
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(to);
        cmd->set_x(0);
        cmd->set_y(0);
        GameEventStorage ges;
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    /// Draws @p name into @p player's hand and casts it.
    Response::ResponseCode cast(Server_Player *player, const QString &name, int faceDown = -1)
    {
        Server_Card *card = place(player, name, ZoneNames::HAND);
        return card ? moveCmd(player, card, ZoneNames::HAND, ZoneNames::STACK, faceDown) : Response::RespNameNotFound;
    }

    static QList<Server_Card *> offers(Server_Player *player)
    {
        QList<Server_Card *> result;
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                result.append(card);
            }
        }
        return result;
    }

    int noticeCount(Event_GameLogNotice::NoticeType type) const
    {
        return int(uis[0]->notices.count(int(type)));
    }

    static constexpr int kDeclareAttackers = 5;

    Response::ResponseCode declare(Server_Player *player, const Server_Card *card, int defender, int defenderCard = -1)
    {
        Command_DeclareAttacker cmd;
        cmd.set_card_id(card->getId());
        cmd.set_defender_player_id(defender);
        cmd.set_defender_card_id(defenderCard);
        GameEventStorage ges;
        const Response::ResponseCode response = player->cmdDeclareAttacker(cmd, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode confirm(Server_Player *player, bool unconfirm = false)
    {
        Command_ConfirmCombat cmd;
        cmd.set_step(Command_ConfirmCombat::ATTACKERS);
        cmd.set_unconfirm(unconfirm);
        GameEventStorage ges;
        const Response::ResponseCode response = player->cmdConfirmCombat(cmd, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    /// Puts @p name on player 0's battlefield and declares it against @p defender.
    Server_Card *attacker(const QString &name, int defender = 1, int defenderCard = -1)
    {
        Server_Card *card = place(players[0], name, ZoneNames::TABLE);
        EXPECT_EQ(declare(players[0], card, defender, defenderCard), Response::RespOk);
        return card;
    }

    Response::ResponseCode attach(Server_Player *player, Server_Card *card, Server_Card *host)
    {
        Command_AttachCard cmd;
        cmd.set_start_zone(ZoneNames::TABLE);
        cmd.set_card_id(card->getId());
        cmd.set_target_player_id(player->getPlayerId());
        cmd.set_target_zone(ZoneNames::TABLE);
        cmd.set_target_card_id(host->getId());
        GameEventStorage ges;
        const Response::ResponseCode response = player->cmdAttachCard(cmd, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    /// A client's ATTACH_CARD through the command gate, so its Attached triggers are offered (attach() above is a
    /// setup shortcut that never offers).
    Response::ResponseCode attachCmd(Server_Player *player, Server_Card *card, Server_Card *host)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_AttachCard::ext);
        cmd->set_start_zone(ZoneNames::TABLE);
        cmd->set_card_id(card->getId());
        cmd->set_target_player_id(host->getZone()->getPlayer()->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        cmd->set_target_card_id(host->getId());
        GameEventStorage ges;
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    /// Points a spell on the stack at @p target.
    Response::ResponseCode arrow(Server_Player *player, Server_Card *spell, Server_Card *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(player->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(target->getZone()->getName().toStdString());
        cmd.set_target_card_id(target->getId());
        GameEventStorage ges;
        const Response::ResponseCode response = player->cmdCreateArrow(cmd, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    /// A RESOLVE_CARD through the command gate, so the resolve's triggers are offered (and kept with its undo).
    Response::ResponseCode resolveCmd(Server_Player *player, Server_Card *card)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card->getId());
        GameEventStorage ges;
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode undoCmd(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_UndoResolve::ext);
        GameEventStorage ges;
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    /// Resolves the one offered trigger of @p player and returns it.
    Server_Card *resolveOffer(Server_Player *player)
    {
        const QList<Server_Card *> mine = offers(player);
        if (mine.size() != 1) {
            ADD_FAILURE() << "expected one offer, got " << mine.size();
            return nullptr;
        }
        EXPECT_EQ(resolveCmd(player, mine.first()), Response::RespOk);
        return mine.first();
    }
};

#define NEED_FORGE()                                                                                                   if (realScript("d/drossclaw.txt").isEmpty()) {                                                                         GTEST_SKIP() << "FORGE_CARDSFOLDER not set";                                                                       }

TEST_F(AttachedByTest, EquippedCreatureAttacksOffersTheEquipmentsTrigger)
{
    NEED_FORGE();
    startGame();
    Server_Card *drossclaw = place(players[0], "Drossclaw", ZoneNames::TABLE);
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_EQ(attach(players[0], drossclaw, bear), Response::RespOk);
    game->setActivePhase(kDeclareAttackers);
    ASSERT_EQ(declare(players[0], bear, 1), Response::RespOk);
    ASSERT_EQ(confirm(players[0]), Response::RespOk);
    const QList<Server_Card *> mine = offers(players[0]);
    ASSERT_EQ(mine.size(), 1);
    EXPECT_EQ(mine[0]->getName(), "Drossclaw");
}

/// `Permanent.Other+NotDefinedTriggeredAttacker` as a trigger's cost: with only the attacker and the Equipment there is
/// nothing to sacrifice; a third permanent pays for the card.
TEST_F(AttachedByTest, ASacrificeCostLeavesOutTheAttackerAndTheSource)
{
    for (const bool withThird : {false, true}) {
        SCOPED_TRACE(withThird);
        delete game;
        game = nullptr;
        startGame();
        Server_Card *saw = place(players[0], "Test Saw", ZoneNames::TABLE);
        Server_Card *bear = place(players[0], "Test Bear", ZoneNames::TABLE);
        Server_Card *third = withThird ? place(players[0], "Test Bear", ZoneNames::TABLE) : nullptr;
        ASSERT_EQ(attach(players[0], saw, bear), Response::RespOk);
        game->setActivePhase(kDeclareAttackers);
        ASSERT_EQ(declare(players[0], bear, 1), Response::RespOk);
        ASSERT_EQ(confirm(players[0]), Response::RespOk);
        const int hand = zone(players[0], ZoneNames::HAND)->getCards().size();
        ASSERT_NE(resolveOffer(players[0]), nullptr);
        EXPECT_EQ(game->getPendingResolve() != nullptr, withThird);
        for (int guard = 0; guard < 4 && game->getPendingResolve(); ++guard) {
            Command_PromptResponse answer;
            answer.set_prompt_id(game->getPendingResolve()->promptId);
            answer.add_option(0);
            GameEventStorage ges;
            ASSERT_EQ(players[0]->cmdPromptResponse(answer, rc, ges), Response::RespOk);
        }
        const QList<Server_Card *> table = zone(players[0], ZoneNames::TABLE)->getCards();
        EXPECT_TRUE(table.contains(saw));
        EXPECT_TRUE(table.contains(bear));
        EXPECT_FALSE(table.contains(third));
        EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), hand + (withThird ? 1 : 0));
    }
}

TEST_F(AttachedByTest, AnUnequippedCreatureAttackingOffersNothing)
{
    NEED_FORGE();
    startGame();
    Server_Card *drossclaw = place(players[0], "Drossclaw", ZoneNames::TABLE);
    Server_Card *equipped = place(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *other = place(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_EQ(attach(players[0], drossclaw, equipped), Response::RespOk);
    game->setActivePhase(kDeclareAttackers);
    ASSERT_EQ(declare(players[0], other, 1), Response::RespOk);
    ASSERT_EQ(confirm(players[0]), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "the equipment is on the other bear";
}

TEST_F(AttachedByTest, MovingTheEquipmentMovesTheTrigger)
{
    NEED_FORGE();
    startGame();
    Server_Card *drossclaw = place(players[0], "Drossclaw", ZoneNames::TABLE);
    Server_Card *first = place(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *second = place(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_EQ(attach(players[0], drossclaw, first), Response::RespOk);
    ASSERT_EQ(attach(players[0], drossclaw, second), Response::RespOk);
    game->setActivePhase(kDeclareAttackers);
    ASSERT_EQ(declare(players[0], first, 1), Response::RespOk);
    ASSERT_EQ(confirm(players[0]), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "it moved off the first bear";
    ASSERT_EQ(confirm(players[0], true), Response::RespOk);
    ASSERT_EQ(declare(players[0], second, 1), Response::RespOk);
    ASSERT_EQ(confirm(players[0]), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 1) << "it is on the second bear now";
}

TEST_F(AttachedByTest, AnAuraAttachingOffersTheHostsAttachedTrigger)
{
    startGame();
    Server_Card *host = place(players[0], "Test Host", ZoneNames::TABLE);
    Server_Card *aura = place(players[0], "Test Aura", ZoneNames::TABLE);
    ASSERT_EQ(attachCmd(players[0], aura, host), Response::RespOk);
    const QList<Server_Card *> mine = offers(players[0]);
    ASSERT_EQ(mine.size(), 1);
    EXPECT_EQ(mine[0]->getName(), "Test Host");
    const int life = players[0]->getLifeTotal();
    ASSERT_EQ(resolveCmd(players[0], mine[0]), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), life + 1);
}

TEST_F(AttachedByTest, AnEquipmentAttachingOffersItsOwnAttachedTrigger)
{
    startGame();
    Server_Card *host = place(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *blade = place(players[0], "Test Blade", ZoneNames::TABLE);
    ASSERT_EQ(attachCmd(players[0], blade, host), Response::RespOk);
    const QList<Server_Card *> mine = offers(players[0]);
    ASSERT_EQ(mine.size(), 1);
    EXPECT_EQ(mine[0]->getName(), "Test Blade");
}

TEST_F(AttachedByTest, MovingTheAttachmentOffersTheTriggerAgain)
{
    startGame();
    Server_Card *first = place(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *second = place(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *blade = place(players[0], "Test Blade", ZoneNames::TABLE);
    ASSERT_EQ(attachCmd(players[0], blade, first), Response::RespOk);
    ASSERT_EQ(attachCmd(players[0], blade, second), Response::RespOk);
    int total = 0;
    for (const Server_Card *offer : offers(players[0])) {
        total += offer->getOfferCount();
    }
    EXPECT_EQ(total, 2) << "once for each host it became attached to";
}

TEST_F(AttachedByTest, AttachingToAnotherPlayersPermanentOffersThemTheTrigger)
{
    startGame();
    Server_Card *host = place(players[1], "Test Host", ZoneNames::TABLE);
    Server_Card *aura = place(players[0], "Test Aura", ZoneNames::TABLE);
    ASSERT_EQ(attachCmd(players[0], aura, host), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty());
    ASSERT_EQ(offers(players[1]).size(), 1);
    EXPECT_EQ(offers(players[1]).first()->getName(), "Test Host");
}

TEST_F(AttachedByTest, AnUnsupportedAttachedParamStaysManual)
{
    startGame();
    Server_Card *host = place(players[0], "Test Odd Host", ZoneNames::TABLE);
    Server_Card *aura = place(players[0], "Test Aura", ZoneNames::TABLE);
    ASSERT_EQ(attachCmd(players[0], aura, host), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty());
}

TEST_F(AttachedByTest, UndoingTheAuraResolveWithdrawsTheAttachedOffer)
{
    startGame();
    Server_Card *host = place(players[0], "Test Host", ZoneNames::TABLE);
    Server_Card *aura = place(players[0], "Test Aura", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], aura, host), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], aura), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1) << "the Aura entered attached";
    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty());
}

TEST_F(AttachedByTest, EnchantedCreatureDyingOffersTheAurasTrigger)
{
    NEED_FORGE();
    startGame();
    Server_Card *aura = place(players[0], "Bequeathal", ZoneNames::TABLE);
    Server_Card *enchanted = place(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *bystander = place(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_EQ(attach(players[0], aura, enchanted), Response::RespOk);
    ASSERT_EQ(moveCmd(players[0], bystander, ZoneNames::TABLE, ZoneNames::GRAVE), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "an unenchanted creature died";
    ASSERT_EQ(moveCmd(players[0], enchanted, ZoneNames::TABLE, ZoneNames::GRAVE), Response::RespOk);
    const QList<Server_Card *> mine = offers(players[0]);
    ASSERT_EQ(mine.size(), 1);
    EXPECT_EQ(mine[0]->getName(), "Bequeathal");
}


} // namespace
