/** @file triggered_source_counter_test.cpp
 *  @brief DamageDone `DB$ PutCounter | Defined$ TriggeredSourceLKICopy`: the counters go on the creature that dealt the
 *         damage, not on the watcher. Scripts are made-up cards in Forge syntax.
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

#include <QList>
#include <QMap>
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
#include <libcockatrice/protocol/pb/command_deal_combat_damage.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_declare_blocker.pb.h>
#include <libcockatrice/protocol/pb/command_draw_cards.pb.h>
#include <libcockatrice/protocol/pb/command_flip_card.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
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
#include <libcockatrice/protocol/pb/response_combat_damage_plan.pb.h>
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
    {"mentor", "Name:Test Mentor\nManaCost:3 G\nTypes:Creature Human\nPT:3/3\n"
               "T:Mode$ DamageDone | ValidSource$ Creature.YouCtrl | ValidTarget$ Player | CombatDamage$ True | "
               "TriggerZones$ Battlefield | Execute$ TrigPut\n"
               "SVar:TrigPut:DB$ PutCounter | Defined$ TriggeredSourceLKICopy | CounterType$ P1P1 | CounterNum$ X\n"
               "SVar:X:TriggerCount$DamageAmount\n"},
    {"smiter", "Name:Test Smiter\nManaCost:3 B\nTypes:Creature Human\nPT:3/3\n"
               "T:Mode$ DamageDone | ValidSource$ Creature.YouCtrl | ValidTarget$ Player | CombatDamage$ True | "
               "TriggerZones$ Battlefield | Execute$ TrigKill\n"
               "SVar:TrigKill:DB$ Destroy | Defined$ TriggeredSourceLKICopy\n"},
    {"warden", "Name:Test Warden\nManaCost:2 W\nTypes:Creature Human\nPT:2/4\n"
               "T:Mode$ DamageDone | ValidSource$ Creature | ValidTarget$ Card.Self | CombatDamage$ True | "
               "TriggerZones$ Battlefield | Execute$ TrigHit\n"
               "SVar:TrigHit:DB$ LoseLife | Defined$ TriggeredSourceController | LifeAmount$ 3\n"},
    {"seer", "Name:Test Seer\nManaCost:2 U\nTypes:Creature Human\nPT:1/1\n"
             "T:Mode$ DamageDone | ValidSource$ Creature.YouCtrl | ValidTarget$ Creature | CombatDamage$ True | "
             "TriggerZones$ Battlefield | Execute$ TrigMark\n"
             "SVar:TrigMark:DB$ PutCounter | Defined$ TriggeredTarget | CounterType$ P1P1 | CounterNum$ 1\n"},
    {"hex", "Name:Test Hex\nManaCost:1 R\nTypes:Creature Human\nPT:2/2\n"
            "T:Mode$ BecomesTarget | ValidTarget$ Card.Self | ValidSource$ Spell | "
            "TriggerZones$ Battlefield | Execute$ TrigHex\n"
            "SVar:TrigHex:DB$ LoseLife | Defined$ TriggeredSourceController | LifeAmount$ 2\n"},
    {"marker", "Name:Test Marker\nManaCost:1 U\nTypes:Creature Human\nPT:1/1\n"
               "T:Mode$ BecomesTarget | ValidTarget$ Creature.YouCtrl | ValidSource$ Spell | "
               "TriggerZones$ Battlefield | Execute$ TrigMark\n"
               "SVar:TrigMark:DB$ PutCounter | Defined$ TriggeredTarget | CounterType$ P1P1 | CounterNum$ 1\n"},
    {"pinger", "Name:Test Pinger\nManaCost:R\nTypes:Creature Goblin\nPT:1/1\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Mentor", "Test Smiter", "Test Warden", "Test Seer", "Test Hex", "Test Marker",
                             "Test Pinger", "Test Bear"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class TriggeredSourceCounterTest : public ::testing::Test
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
                if (cards[index]->getName() != name || qstrcmp(from, to) == 0) {
                    continue;
                }
                const QList<Server_Card *> before = zone(player, to)->getCards();
                CardToMove move;
                move.set_card_id(index); // hidden zones address a card by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0), Response::RespOk);
                for (Server_Card *card : zone(player, to)->getCards()) {
                    if (!before.contains(card)) {
                        // The server only knows P/T from the client's card database; tests set it.
                        static const QMap<QString, QString> pts = {{"Test Mentor", "3/3"}, {"Test Smiter", "3/3"},
                                                                   {"Test Warden", "2/4"}, {"Test Seer", "1/1"},
                                                                   {"Test Hex", "2/2"},    {"Test Marker", "1/1"},
                                                                   {"Test Pinger", "1/1"}, {"Test Bear", "2/2"}};
                        card->setPT(pts.value(name));
                        return card;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    /// A client's Command_MoveCard of @p card from @p from to the same player's @p to.
    Response::ResponseCode
    moveCmd(Server_Player *player, Server_Card *card, const char *from, const char *to, int faceDown = -1)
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
    static constexpr int kDeclareBlockers = 6;

    /// Puts @p name on player 0's battlefield and declares it against player @p defender.
    Server_Card *attack(const QString &name, int defender = 1)
    {
        Server_Card *card = place(players[0], name, ZoneNames::TABLE);
        Command_DeclareAttacker cmd;
        cmd.set_card_id(card->getId());
        cmd.set_defender_player_id(players[defender]->getPlayerId());
        cmd.set_defender_card_id(-1);
        GameEventStorage ges;
        EXPECT_EQ(players[0]->cmdDeclareAttacker(cmd, rc, ges), Response::RespOk);
        return card;
    }

    /// Confirms the attackers, optionally blocks @p attacker with @p blocker, confirms the blockers.
    void toDamage(Server_Card *attacker = nullptr, Server_Card *blocker = nullptr, int defender = 1)
    {
        Command_ConfirmCombat confirm;
        confirm.set_step(Command_ConfirmCombat::ATTACKERS);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdConfirmCombat(confirm, rc, ges), Response::RespOk);
        game->setActivePhase(kDeclareBlockers);
        if (blocker) {
            Command_DeclareBlocker block;
            block.set_card_id(blocker->getId());
            block.set_attacker_player_id(0);
            block.set_attacker_card_id(attacker->getId());
            GameEventStorage g2;
            ASSERT_EQ(players[1]->cmdDeclareBlocker(block, rc, g2), Response::RespOk);
        }
        Command_ConfirmCombat blocks;
        blocks.set_step(Command_ConfirmCombat::BLOCKERS);
        GameEventStorage g3;
        ASSERT_EQ(players[defender]->cmdConfirmCombat(blocks, rc, g3), Response::RespOk);
    }

    Response::ResponseCode deal()
    {
        Command_DealCombatDamage cmd;
        GameEventStorage ges;
        const Response::ResponseCode response = players[0]->cmdDealCombatDamage(cmd, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode undo()
    {
        Command_UndoResolve cmd;
        GameEventStorage ges;
        const Response::ResponseCode response = players[0]->cmdUndoResolve(cmd, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode resolve(Server_Card *offer, int who = 0)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(offer->getId());
        GameEventStorage ges;
        return players[who]->cmdResolveCard(cmd, rc, ges);
    }

    /// Player @p from's spell (any card put on their stack) targets @p target on @p to's battlefield.
    Response::ResponseCode targetWith(int from, int to, Server_Card *target)
    {
        Server_Card *spell = place(players[from], "Test Bear", ZoneNames::STACK);
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_CreateArrow::ext);
        cmd->set_start_player_id(players[from]->getPlayerId());
        cmd->set_start_zone(ZoneNames::STACK);
        cmd->set_start_card_id(spell->getId());
        cmd->set_target_player_id(players[to]->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        cmd->set_target_card_id(target->getId());
        GameEventStorage ges;
        const Response::ResponseCode code = players[from]->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return code;
    }
};

static int plusCounters(const Server_Card *card)
{
    int total = 0;
    for (auto it = card->getCounters().cbegin(); it != card->getCounters().cend(); ++it) {
        total += card->getCounterType(it.key()) == QLatin1String("+1/+1") ? it.value() : 0;
    }
    return total;
}

TEST_F(TriggeredSourceCounterTest, CountersGoOnTheDamageSource)
{
    startGame();
    game->setActivePhase(kDeclareAttackers);
    Server_Card *mentor = place(players[0], "Test Mentor", ZoneNames::TABLE);
    Server_Card *bear = attack("Test Bear");
    toDamage();
    ASSERT_EQ(deal(), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    ASSERT_EQ(resolve(offers(players[0]).first()), Response::RespOk);
    EXPECT_EQ(plusCounters(bear), 2) << "that many counters";
    EXPECT_EQ(plusCounters(mentor), 0);

    ASSERT_EQ(undo(), Response::RespOk);
    EXPECT_EQ(plusCounters(bear), 0);
}

TEST_F(TriggeredSourceCounterTest, ASourceThatLeftGetsNothing)
{
    startGame();
    game->setActivePhase(kDeclareAttackers);
    Server_Card *mentor = place(players[0], "Test Mentor", ZoneNames::TABLE);
    Server_Card *pinger = attack("Test Pinger");
    toDamage();
    ASSERT_EQ(deal(), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    ASSERT_EQ(moveCmd(players[0], pinger, ZoneNames::TABLE, ZoneNames::GRAVE), Response::RespOk);
    resolve(offers(players[0]).first());
    EXPECT_EQ(plusCounters(mentor), 0);
}

// H10b: Destroy names the damage source through the same recorded offer field.
TEST_F(TriggeredSourceCounterTest, DestroyHitsTheDamageSourceAndUndoes)
{
    startGame();
    game->setActivePhase(kDeclareAttackers);
    Server_Card *smiter = place(players[0], "Test Smiter", ZoneNames::TABLE);
    Server_Card *bear = attack("Test Bear");
    toDamage();
    ASSERT_EQ(deal(), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    ASSERT_EQ(resolve(offers(players[0]).first()), Response::RespOk);
    EXPECT_EQ(bear->getZone()->getName(), QString(ZoneNames::GRAVE)) << "the damage source is destroyed";
    EXPECT_EQ(smiter->getZone()->getName(), QString(ZoneNames::TABLE));

    ASSERT_EQ(undo(), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 0);
}

TEST_F(TriggeredSourceCounterTest, DestroyDoesNothingToASourceThatLeft)
{
    startGame();
    game->setActivePhase(kDeclareAttackers);
    place(players[0], "Test Smiter", ZoneNames::TABLE);
    Server_Card *pinger = attack("Test Pinger");
    toDamage();
    ASSERT_EQ(deal(), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    ASSERT_EQ(moveCmd(players[0], pinger, ZoneNames::TABLE, ZoneNames::EXILE), Response::RespOk);
    resolve(offers(players[0]).first());
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 0);
}

// DR2b: Defined$ TriggeredSourceController names the controller recorded when the damage was dealt.
TEST_F(TriggeredSourceCounterTest, DamageSourceControllerIsRecordedEvenAfterTheSourceLeaves)
{
    startGame();
    game->setActivePhase(kDeclareAttackers);
    Server_Card *warden = place(players[1], "Test Warden", ZoneNames::TABLE);
    Server_Card *pinger = attack("Test Smiter"); // 3/3 survives the 2 damage
    toDamage(pinger, warden);
    ASSERT_EQ(deal(), Response::RespOk);
    ASSERT_EQ(offers(players[1]).size(), 1);
    ASSERT_EQ(moveCmd(players[0], pinger, ZoneNames::TABLE, ZoneNames::EXILE), Response::RespOk);
    ASSERT_EQ(resolve(offers(players[1]).first(), 1), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 37) << "the source's recorded controller loses the life";
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
}

TEST_F(TriggeredSourceCounterTest, BecomesTargetNamesTheSpellControllerAndUndoes)
{
    startGame();
    Server_Card *hex = place(players[0], "Test Hex", ZoneNames::TABLE);
    ASSERT_EQ(targetWith(1, 0, hex), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    ASSERT_EQ(resolve(offers(players[0]).first()), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 38);
    EXPECT_EQ(players[0]->getLifeTotal(), 40);

    ASSERT_EQ(undo(), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
}

TEST_F(TriggeredSourceCounterTest, TriggeredTargetPutsCountersOnTheDamagedCreature)
{
    startGame();
    game->setActivePhase(kDeclareAttackers);
    place(players[0], "Test Seer", ZoneNames::TABLE);
    Server_Card *blocker = place(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *pinger = attack("Test Pinger");
    toDamage(pinger, blocker);
    ASSERT_EQ(deal(), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    ASSERT_EQ(resolve(offers(players[0]).first()), Response::RespOk);
    EXPECT_EQ(plusCounters(blocker), 1);

    ASSERT_EQ(undo(), Response::RespOk);
    EXPECT_EQ(plusCounters(blocker), 0);
}

TEST_F(TriggeredSourceCounterTest, TriggeredTargetOnBecomesTargetIsTheTargetedPermanent)
{
    startGame();
    place(players[0], "Test Marker", ZoneNames::TABLE);
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_EQ(targetWith(1, 0, bear), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    ASSERT_EQ(resolve(offers(players[0]).first()), Response::RespOk);
    EXPECT_EQ(plusCounters(bear), 1);

    ASSERT_EQ(undo(), Response::RespOk);
    EXPECT_EQ(plusCounters(bear), 0);
}

} // namespace
