/** @file attacks_triggers_test.cpp
 *  @brief Attacks triggers offered when the attackers are confirmed (TRIG-S5b).
 *         Has its own scripts and deck; scripts are made-up cards in Forge syntax.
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
#include <libcockatrice/protocol/pb/command_declare_blocker.pb.h>
#include <libcockatrice/protocol/pb/command_draw_cards.pb.h>
#include <libcockatrice/protocol/pb/command_flip_card.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_set_designation.pb.h>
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
#include <libcockatrice/rules/defined_spec.h>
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

std::string swarmScript()
{
    std::string text = "Name:Test Swarm Leader\nManaCost:G\nTypes:Creature Elf\nPT:1/1\n";
    for (int i = 0; i < 30; ++i) {
        text += "T:Mode$ Attacks | ValidCard$ Card.Self | Execute$ TrigLife\n";
    }
    return text + "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n";
}

const std::string kSwarm = swarmScript();

const char *kScripts[][2] = {
    {"scout", "Name:Test Scout\nManaCost:G\nTypes:Creature Elf\nPT:1/1\n"
              "T:Mode$ Attacks | ValidCard$ Card.Self | Execute$ TrigLife | TriggerDescription$ Whenever CARDNAME "
              "attacks, gain 1 life.\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"herald", "Name:Test Herald\nManaCost:2\nTypes:Artifact\n"
               "T:Mode$ Attacks | ValidCard$ Creature.YouCtrl | TriggerZones$ Battlefield | Execute$ TrigLife\n"
               "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"lone", "Name:Test Lone Wolf\nManaCost:G\nTypes:Creature Wolf\nPT:2/2\n"
             "T:Mode$ Attacks | ValidCard$ Card.Self | Alone$ True | Execute$ TrigLife\n"
             "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"hunter", "Name:Test Walker Hunter\nManaCost:2\nTypes:Artifact\n"
               "T:Mode$ Attacks | ValidCard$ Creature | Attacked$ Planeswalker | TriggerZones$ Battlefield | "
               "Execute$ TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"guard", "Name:Test Guard Post\nManaCost:2\nTypes:Artifact\n"
              "T:Mode$ Attacks | ValidCard$ Creature.OppCtrl | Attacked$ You | TriggerZones$ Battlefield | "
              "Execute$ TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    // P5f: Attacked$ property forms, judged from what the server knows about the attacked player.
    {"crown_guard", "Name:Test Crown Guard\nManaCost:2\nTypes:Artifact\n"
                    "T:Mode$ Attacks | ValidCard$ Creature | Attacked$ Player.isMonarch | TriggerZones$ Battlefield | "
                    "Execute$ TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"most_guard", "Name:Test Most Guard\nManaCost:2\nTypes:Artifact\n"
                   "T:Mode$ Attacks | ValidCard$ Creature | Attacked$ Player.withMostLife | TriggerZones$ Battlefield "
                   "| Execute$ TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"rich_guard", "Name:Test Rich Guard\nManaCost:2\nTypes:Artifact\n"
                   "T:Mode$ Attacks | ValidCard$ Creature | Attacked$ Player.hasMoreLifeThanYou | TriggerZones$ "
                   "Battlefield | Execute$ TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"batch", "Name:Test Banner\nManaCost:2\nTypes:Artifact\n"
              "T:Mode$ AttackersDeclared | AttackingPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigLife\n"
              "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"odd", "Name:Test Odd Scout\nManaCost:G\nTypes:Creature Elf\nPT:1/1\n"
            "T:Mode$ Attacks | ValidCard$ Card.Self | Bogus$ True | Execute$ TrigLife\n"
            "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"pinger", "Name:Test Pinger\nManaCost:2\nTypes:Artifact\n"
               "T:Mode$ Attacks | ValidCard$ Creature.YouCtrl | TriggerZones$ Battlefield | Execute$ TrigDmg\n"
               "SVar:TrigDmg:DB$ DealDamage | Defined$ TriggeredDefendingPlayer | NumDmg$ 3\n"},
    // PLAYER-SUBJECTS S2 / MINIGAMES-2: Clash's Defined$ picks the attacked player, not any opponent.
    {"clasher", "Name:Test Clasher\nManaCost:2\nTypes:Artifact\n"
                "T:Mode$ Attacks | ValidCard$ Creature.YouCtrl | TriggerZones$ Battlefield | Execute$ TrigClash\n"
                "SVar:TrigClash:DB$ Clash | Defined$ TriggeredDefendingPlayer\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    // LKI-TRIGGERED: Defined$ TriggeredAttackerLKICopy pumps the attacking creature.
    {"samurai",
     "Name:Test Samurai\nManaCost:1 W\nTypes:Creature Human Samurai\nPT:2/1\n"
     "T:Mode$ Attacks | ValidCard$ Samurai.YouCtrl | Alone$ True | TriggerZones$ Battlefield | Execute$ TrigPump\n"
     "SVar:TrigPump:DB$ Pump | Defined$ TriggeredAttackerLKICopy | NumAtt$ +1 | NumDef$ +1\n"},
    {"rider", "Name:Test Rider\nManaCost:2 R\nTypes:Artifact\n"
              "T:Mode$ Attacks | ValidCard$ Creature.YouCtrl | TriggerZones$ Battlefield | Execute$ TrigDealDamage\n"
              "SVar:TrigDealDamage:DB$ DealDamage | Defined$ TriggeredDefender.Opponent & Valid "
              "Planeswalker.TriggeredDefender | NumDmg$ 1\n"},
    {"roustabout", "Name:Test Roustabout\nManaCost:1 R\nTypes:Creature Devil\nPT:2/2\n"
                   "T:Mode$ AttackerBlocked | ValidCard$ Card.Self | Execute$ TrigDealDamage\n"
                   "SVar:TrigDealDamage:DB$ DealDamage | Defined$ TriggeredDefender.Opponent & Valid "
                   "Planeswalker.TriggeredDefender | NumDmg$ 1\n"},
    {"walker", "Name:Test Walker\nManaCost:2 U\nTypes:Planeswalker Jace\nLoyalty:3\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

QString realEiganjo()
{
    const QString folder = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    QFile f(folder + "/e/eiganjo_exemplar.txt");
    return !folder.isEmpty() && f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
}

std::string makeDeck()
{
    DeckList deck;
    if (!realEiganjo().isEmpty()) {
        deck.addCard("Eiganjo Exemplar", "main");
    }
    for (const char *name :
         {"Test Scout", "Test Herald", "Test Lone Wolf", "Test Walker Hunter", "Test Guard Post", "Test Banner",
          "Test Odd Scout", "Test Swarm Leader", "Test Bear", "Test Walker", "Test Pinger", "Test Samurai",
          "Test Clasher", "Test Crown Guard", "Test Most Guard", "Test Rich Guard", "Test Rider", "Test Roustabout"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 3; ++i) {
        deck.addCard("Test Bear", "main");
        deck.addCard("Test Scout", "main");
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class TriggeredDefenderDamageTest : public ::testing::Test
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
        server.library.addScript("swarm", QString::fromStdString(kSwarm));
        if (const QString text = realEiganjo(); !text.isEmpty()) {
            server.library.addScript("e/eiganjo_exemplar.txt", text);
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

    static int offeredNamed(const QList<Server_Card *> &list, const char *name)
    {
        int n = 0;
        for (const Server_Card *card : list) {
            n += card->getName() == name ? 1 : 0;
        }
        return n;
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

    static constexpr int kDeclareBlockers = 6;

    Response::ResponseCode block(Server_Player *player, const Server_Card *blocker, const Server_Card *attacked)
    {
        Command_DeclareBlocker cmd;
        cmd.set_card_id(blocker->getId());
        cmd.set_attacker_player_id(players[0]->getPlayerId());
        cmd.set_attacker_card_id(attacked->getId());
        GameEventStorage ges;
        const Response::ResponseCode response = player->cmdDeclareBlocker(cmd, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode confirmBlockers(Server_Player *player)
    {
        Command_ConfirmCombat cmd;
        cmd.set_step(Command_ConfirmCombat::BLOCKERS);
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
};

int loyalty(const Server_Card *card)
{
    int sum = 0;
    for (int n : card->getCounters()) {
        sum += n;
    }
    return sum;
}
const char *kRiderForm = "TriggeredDefender.Opponent & Valid Planeswalker.TriggeredDefender";

TEST_F(TriggeredDefenderDamageTest, TheFormIsRecognised)
{
    EXPECT_TRUE(rules::DefinedSpec::isAttackedDefenderForm(QString(kRiderForm)));
    EXPECT_FALSE(rules::DefinedSpec::isAttackedDefenderForm("TriggeredDefender.Opponent"));
}

TEST_F(TriggeredDefenderDamageTest, AttackedPlayerTakesTheDamage)
{
    startGame();
    place(players[0], "Test Rider", ZoneNames::TABLE);
    game->setActivePhase(kDeclareAttackers);
    attacker("Test Bear", 2);
    ASSERT_EQ(confirm(players[0]), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1) << "the trigger is automated";
    const int attacked = players[2]->getLifeTotal();
    const int other = players[1]->getLifeTotal();
    Command_ResolveCard cmd;
    cmd.set_card_id(offers(players[0]).first()->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdResolveCard(cmd, rc, ges), Response::RespOk);
    EXPECT_EQ(players[2]->getLifeTotal(), attacked - 1);
    EXPECT_EQ(players[1]->getLifeTotal(), other);
}

TEST_F(TriggeredDefenderDamageTest, AttackedPlaneswalkerTakesTheDamageNotItsController)
{
    startGame();
    Server_Card *walker = place(players[1], "Test Walker", ZoneNames::TABLE);
    ASSERT_TRUE(walker->setCounter(0, 3)); // the loyalty counter a cast walker enters with
    place(players[0], "Test Rider", ZoneNames::TABLE);
    game->setActivePhase(kDeclareAttackers);
    attacker("Test Bear", 1, walker->getId());
    ASSERT_EQ(confirm(players[0]), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    const int life = players[1]->getLifeTotal();
    const int before = loyalty(walker);
    Command_ResolveCard cmd;
    cmd.set_card_id(offers(players[0]).first()->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdResolveCard(cmd, rc, ges), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), life) << "a planeswalker's controller is not hurt";
    const int after = loyalty(walker);
    EXPECT_EQ(after, before - 1) << "one loyalty is lost";
}

TEST_F(TriggeredDefenderDamageTest, BlockedAttackerOfAPlaneswalkerDamagesTheWalkerNotItsController)
{
    startGame();
    Server_Card *walker = place(players[1], "Test Walker", ZoneNames::TABLE);
    ASSERT_TRUE(walker->setCounter(0, 3));
    game->setActivePhase(kDeclareAttackers);
    Server_Card *roustabout = attacker("Test Roustabout", 1, walker->getId());
    ASSERT_EQ(confirm(players[0]), Response::RespOk);
    game->setActivePhase(kDeclareBlockers);
    Server_Card *blocker = place(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_EQ(block(players[1], blocker, roustabout), Response::RespOk);
    ASSERT_EQ(confirmBlockers(players[1]), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1) << "the trigger is automated";
    const int life = players[1]->getLifeTotal();
    const int before = loyalty(walker);
    Command_ResolveCard cmd;
    cmd.set_card_id(offers(players[0]).first()->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdResolveCard(cmd, rc, ges), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), life) << "a planeswalker's controller is not hurt";
    EXPECT_EQ(loyalty(walker), before - 1);
}

TEST_F(TriggeredDefenderDamageTest, BlockedAttackerOfAPlayerDamagesThePlayer)
{
    startGame();
    game->setActivePhase(kDeclareAttackers);
    Server_Card *roustabout = attacker("Test Roustabout", 1);
    ASSERT_EQ(confirm(players[0]), Response::RespOk);
    game->setActivePhase(kDeclareBlockers);
    Server_Card *blocker = place(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_EQ(block(players[1], blocker, roustabout), Response::RespOk);
    ASSERT_EQ(confirmBlockers(players[1]), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    const int life = players[1]->getLifeTotal();
    Command_ResolveCard cmd;
    cmd.set_card_id(offers(players[0]).first()->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdResolveCard(cmd, rc, ges), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), life - 1);
}

} // namespace
