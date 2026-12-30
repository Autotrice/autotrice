/** @file turn_face_down_test.cpp
 *  @brief Tests for SetState `Mode$ TurnFaceDown`: on its source or a target, what the opponent is told, the P/T and
 *         combat state afterwards, and an undo that shows the face again without a turned-face-up trigger.
 *  @ingroup Tests
 */

// RNG_Abstract *rng is provided by movecard_rng.cpp (this test is in grouped-tests.cmake).

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deal_combat_damage.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_flip_card.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_flip_card.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_resolve_history_changed.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>
#include <string>
#include <vector>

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

/// Keeps everything the player is sent, as text.
class RecordingUserInterface : public Server_AbstractUserInterface
{
public:
    std::string sent;
    std::vector<GameEvent> events;

    void clear()
    {
        sent.clear();
        events.clear();
    }

    /// Whether @p name was sent in anything but a record of an ability of that card resolving: the log line, and
    /// (since #2012) the resolve history entry. Both name the ability on the stack, which everyone saw being activated
    /// while its source was face up; neither has a card id, so neither points at the face-down permanent.
    [[nodiscard]] bool wasTold(const std::string &name) const
    {
        for (const GameEvent &event : events) {
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                const Event_GameLogNotice &notice = event.GetExtension(Event_GameLogNotice::ext);
                if (notice.notice_type() == Event_GameLogNotice::CARD_RESOLVED && !notice.has_card_id() &&
                    notice.card_name() == name && notice.reason().find(name) == std::string::npos) {
                    continue;
                }
            }
            if (event.HasExtension(Event_ResolveHistoryChanged::ext)) {
                // Entries carry a record id and a label, no card id. Only the history is excused, not anything else.
                bool otherMention = false;
                for (const ServerInfo_ResolveHistoryEntry &entry :
                     event.GetExtension(Event_ResolveHistoryChanged::ext).entries()) {
                    const bool resolvedAbility =
                        entry.kind() == ServerInfo_ResolveHistoryEntry::SPELL && entry.label() == name;
                    otherMention = otherMention || (!resolvedAbility && entry.label().find(name) != std::string::npos);
                }
                if (!otherMention) {
                    continue;
                }
            }
            if (event.SerializeAsString().find(name) != std::string::npos) {
                return true;
            }
        }
        return false;
    }

    RecordingUserInterface(Server *_server, const ServerInfo_User &_userInfo) : Server_AbstractUserInterface(_server)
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
        sent += item.SerializeAsString();
        for (const GameEvent &event : item.event_list()) {
            events.push_back(event);
        }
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
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    // Shaped like Wall of Deceit, with a turned-face-up trigger.
    {"wall",
     "Name:Test Wall\nManaCost:1 U\nTypes:Creature Wall\nPT:0/5\n"
     "A:AB$ SetState | Cost$ 0 | Defined$ Self | Mode$ TurnFaceDown\nK:Morph:U\n"
     "T:Mode$ TurnFaceUp | ValidCard$ Card.Self | Execute$ TrigDraw | TriggerDescription$ When turned up, draw.\n"
     "SVar:TrigDraw:DB$ Draw | NumCards$ 1\n"},
    // Shaped like Obscuring Aether: not a creature and no morph.
    {"aether", "Name:Test Aether\nManaCost:G\nTypes:Enchantment\n"
               "A:AB$ SetState | Cost$ 0 | Defined$ Self | Mode$ TurnFaceDown\n"},
    {"slide", "Name:Test Slide\nManaCost:1 U\nTypes:Instant\n"
              "A:SP$ SetState | ValidTgts$ Creature.withMorph,Creature.withMegamorph | Mode$ TurnFaceDown\n"},
    {"hide", "Name:Test Hide\nManaCost:1 U\nTypes:Instant\n"
             "A:SP$ SetState | ValidTgts$ Creature | Mode$ TurnFaceDown\n"},
    {"custom", "Name:Test Custom\nManaCost:1 U\nTypes:Instant\n"
               "A:SP$ SetState | ValidTgts$ Creature | Mode$ TurnFaceDown | FaceDownPower$ 4 | FaceDownToughness$ 4\n"},
    {"brute", "Name:Test Brute\nManaCost:4 G\nTypes:Creature Beast\nPT:5/5\nK:Morph:G\n"},
    {"villager", "Name:Test Villager\nManaCost:1 G\nTypes:Creature Human\nPT:1/1\n"
                 "AlternateMode:DoubleFaced\n\nALTERNATE\n\nName:Test Wolf\nTypes:Creature Werewolf\nPT:3/3\n"},
    {"setter", "Name:Test Setter\nManaCost:1 W\nTypes:Enchantment\n"
               "S:Mode$ Continuous | Affected$ Creature.YouCtrl | SetPower$ 4 | SetToughness$ 4\n"},
    {"anthem", "Name:Test Anthem\nManaCost:1 W\nTypes:Enchantment\n"
               "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddPower$ 1 | AddToughness$ 1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Wall", "Test Aether", "Test Slide", "Test Hide", "Test Custom", "Test Brute",
                             "Test Villager", "Test Setter", "Test Anthem"}) {
        for (int i = 0; i < 3; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class TurnFaceDownTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    RecordingUserInterface *uis[2] = {};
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
            uis[i] = new RecordingUserInterface(&server, users[i]);
        }
        startGame();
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
        game->setActivePhase(3); // FLASH-TIMING: first main phase, so sorcery-speed casts are allowed
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from hand or library to @p to and returns it.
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

    template <typename Command> Response::ResponseCode send(Server_Player *player, const Command &cmd)
    {
        GameCommand command;
        command.MutableExtension(Command::ext)->CopyFrom(cmd);
        ResponseContainer rc(0);
        GameEventStorage ges;
        const Response::ResponseCode code = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return code;
    }

    Response::ResponseCode resolve(Server_Player *player, const Server_Card *card)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        return send(player, cmd);
    }

    Response::ResponseCode undo(Server_Player *player)
    {
        return send(player, Command_UndoResolve());
    }

    Response::ResponseCode flip(Server_Player *player, const Server_Card *card, bool faceDown, bool payCost = false)
    {
        Command_FlipCard cmd;
        cmd.set_zone(ZoneNames::TABLE);
        cmd.set_card_id(card->getId());
        cmd.set_face_down(faceDown);
        cmd.set_pay_cost(payCost);
        return send(player, cmd);
    }

    Response::ResponseCode castAt(Server_Player *caster, const QString &spellName, const Server_Card *target)
    {
        Server_Card *spell = put(caster, spellName, ZoneNames::STACK);
        Command_CreateArrow cmd;
        cmd.set_start_player_id(caster->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(ZoneNames::TABLE);
        cmd.set_target_card_id(target->getId());
        EXPECT_EQ(send(caster, cmd), Response::RespOk);
        for (auto *ui : uis) {
            ui->clear();
        }
        return resolve(caster, spell);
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

    /// Puts the turn-face-down ability of @p card on the stack.
    Server_Card *activate(Server_Player *player, const Server_Card *card)
    {
        const QList<Server_Card *> before = offers(player);
        Command_ActivateAbility cmd;
        cmd.set_card_id(card->getId());
        cmd.set_ability_index(0);
        EXPECT_EQ(send(player, cmd), Response::RespOk);
        for (Server_Card *offer : offers(player)) {
            if (!before.contains(offer)) {
                return offer;
            }
        }
        return nullptr;
    }

    static void setPool(Server_Player *player, const QString &name, int value)
    {
        for (Server_Counter *c : player->getCounters()) {
            if (c->getName() == name) {
                (void)c->setCount(value);
            }
        }
    }

    int lifeOf(Server_Player *player)
    {
        return player->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
    }
};

} // namespace

TEST_F(TurnFaceDownTest, AnAbilityTurnsItsOwnSourceDownAndItsMorphCostTurnsItUp)
{
    Server_Player *p = players[0];
    Server_Card *wall = put(p, "Test Wall");
    (void)wall->setCounter(1, 2);
    Server_Card *ability = activate(p, wall);
    ASSERT_NE(ability, nullptr);
    uis[1]->clear();
    ASSERT_EQ(resolve(p, ability), Response::RespOk);
    EXPECT_TRUE(wall->getFaceDown());
    EXPECT_EQ(wall->getPT(), "2/2");
    ASSERT_FALSE(uis[1]->events.empty());
    EXPECT_FALSE(uis[1]->wasTold("Test Wall"));
    EXPECT_EQ(wall->getCounter(1), 2);

    setPool(p, "u", 1);
    ASSERT_EQ(flip(p, wall, false, true), Response::RespOk);
    EXPECT_FALSE(wall->getFaceDown());
    EXPECT_EQ(wall->getPT(), "0/5");
    EXPECT_EQ(offers(p).size(), 1); // really turned up: the trigger is offered
}

TEST_F(TurnFaceDownTest, ATargetIsHiddenFromTheOpponentAndUndoShowsItWithoutATrigger)
{
    Server_Player *p = players[0];
    Server_Card *wall = put(p, "Test Wall");
    ASSERT_EQ(castAt(p, "Test Slide", wall), Response::RespOk);
    EXPECT_TRUE(wall->getFaceDown());
    EXPECT_EQ(wall->getPT(), "2/2");
    ASSERT_FALSE(uis[1]->sent.empty());
    EXPECT_EQ(uis[1]->sent.find("Test Wall"), std::string::npos);
    ServerInfo_Card info;
    wall->getInfo(&info);
    EXPECT_EQ(info.name(), "");

    uis[1]->clear();
    ASSERT_EQ(undo(p), Response::RespOk);
    EXPECT_FALSE(wall->getFaceDown());
    EXPECT_EQ(wall->getPT(), "0/5");
    EXPECT_NE(uis[1]->sent.find("Test Wall"), std::string::npos);
    EXPECT_TRUE(offers(p).isEmpty());
}

TEST_F(TurnFaceDownTest, AnOpponentsCreatureTurnsDownUnderItsController)
{
    Server_Card *theirs = put(players[1], "Test Brute");
    ASSERT_EQ(castAt(players[0], "Test Slide", theirs), Response::RespOk);
    EXPECT_TRUE(theirs->getFaceDown());
    EXPECT_EQ(uis[0]->sent.find("Test Brute"), std::string::npos);
    ASSERT_EQ(undo(players[0]), Response::RespOk);
    EXPECT_FALSE(theirs->getFaceDown());
}

TEST_F(TurnFaceDownTest, ANoncreatureBecomesATwoTwo)
{
    Server_Card *aether = put(players[0], "Test Aether");
    ASSERT_EQ(resolve(players[0], activate(players[0], aether)), Response::RespOk);
    EXPECT_TRUE(aether->getFaceDown());
    EXPECT_EQ(aether->getPT(), "2/2");
    ASSERT_EQ(undo(players[0]), Response::RespOk);
    EXPECT_FALSE(aether->getFaceDown());
}

TEST_F(TurnFaceDownTest, AlreadyFaceDownIsLeftAlone)
{
    Server_Player *p = players[0];
    Server_Card *wall = put(p, "Test Wall");
    Server_Card *first = activate(p, wall);
    Server_Card *second = activate(p, wall);
    ASSERT_NE(first, nullptr);
    ASSERT_NE(second, nullptr);
    ASSERT_EQ(resolve(p, second), Response::RespOk);
    ASSERT_TRUE(wall->getFaceDown());
    uis[1]->clear();
    ASSERT_EQ(resolve(p, first), Response::RespOk);
    EXPECT_TRUE(wall->getFaceDown());
    EXPECT_FALSE(uis[1]->wasTold("Test Wall"));
    // Undoing the one that did nothing changes nothing; undoing the other shows the face.
    ASSERT_EQ(undo(p), Response::RespOk);
    EXPECT_TRUE(wall->getFaceDown());
    ASSERT_EQ(undo(p), Response::RespOk);
    EXPECT_FALSE(wall->getFaceDown());
}

// Since #2131 every command is its own undo entry, so the turn-up is taken back before the Slide can be: the first
// undo turns the Brute face down again and the second undoes the Slide. Undo never skips past the turn-up.
TEST_F(TurnFaceDownTest, UndoTakesBackTheTurnUpBeforeTheSlide)
{
    Server_Player *p = players[0];
    Server_Card *brute = put(p, "Test Brute");
    ASSERT_EQ(castAt(p, "Test Slide", brute), Response::RespOk);
    ASSERT_EQ(flip(p, brute, false), Response::RespOk);
    ASSERT_FALSE(brute->getFaceDown());
    ASSERT_EQ(undo(p), Response::RespOk);
    EXPECT_TRUE(brute->getFaceDown());
    ASSERT_EQ(undo(p), Response::RespOk);
    EXPECT_FALSE(brute->getFaceDown());
    EXPECT_EQ(brute->getPT(), "5/5");
}

TEST_F(TurnFaceDownTest, RefusalsChangeNothing)
{
    Server_Player *p = players[0];
    Server_Card *villager = put(p, "Test Villager");
    EXPECT_NE(castAt(p, "Test Hide", villager), Response::RespOk); // double-faced
    EXPECT_FALSE(villager->getFaceDown());
    Server_Card *brute = put(p, "Test Brute");
    EXPECT_NE(castAt(p, "Test Custom", brute), Response::RespOk); // FaceDownPower$ 4: only the 2/2 default is read
    EXPECT_FALSE(brute->getFaceDown());
    Server_Card *copy = put(p, "Test Brute");
    copy->setCopyOf("Test Wall");
    EXPECT_NE(castAt(p, "Test Hide", copy), Response::RespOk);
    EXPECT_FALSE(copy->getFaceDown());
}

TEST_F(TurnFaceDownTest, StaticsStillApplyToTheFaceDownCreature)
{
    Server_Player *p = players[0];
    Server_Card *brute = put(p, "Test Brute");
    put(p, "Test Setter");
    put(p, "Test Anthem");
    ASSERT_EQ(castAt(p, "Test Slide", brute), Response::RespOk);
    EXPECT_TRUE(brute->getFaceDown());
    EXPECT_EQ(brute->getPT(), "5/5"); // set to 4/4 by one static, +1/+1 from the other
}

TEST_F(TurnFaceDownTest, APTSetByHandGivesWayToTheTwoTwoAndComesBackOnUndo)
{
    Server_Player *p = players[0];
    Server_Card *brute = put(p, "Test Brute");
    Command_SetCardAttr cmd;
    cmd.set_zone(ZoneNames::TABLE);
    cmd.set_card_id(brute->getId());
    cmd.set_attribute(AttrPT);
    cmd.set_attr_value("9/9");
    ASSERT_EQ(send(p, cmd), Response::RespOk);
    ASSERT_TRUE(brute->getPtOverride());
    ASSERT_EQ(castAt(p, "Test Slide", brute), Response::RespOk);
    EXPECT_EQ(brute->getPT(), "2/2");
    ASSERT_EQ(undo(p), Response::RespOk);
    EXPECT_EQ(brute->getPT(), "9/9");
    EXPECT_TRUE(brute->getPtOverride());
}

// #1212: a hand adjustment belongs to the face that showed it: turning down drops it, undo brings it back.
TEST_F(TurnFaceDownTest, AHandAdjustmentGivesWayToTheTwoTwoAndComesBackOnUndo)
{
    Server_Player *p = players[0];
    Server_Card *brute = put(p, "Test Brute");
    Command_SetCardAttr cmd;
    cmd.set_zone(ZoneNames::TABLE);
    cmd.set_card_id(brute->getId());
    cmd.set_attribute(AttrPT);
    cmd.set_attr_value("5/5"); // its printed P/T: nothing by hand yet
    ASSERT_EQ(send(p, cmd), Response::RespOk);
    cmd.set_attr_value("9/9");
    ASSERT_EQ(send(p, cmd), Response::RespOk);
    ASSERT_FALSE(brute->getPtOverride());
    ASSERT_EQ(brute->getManualPowerDelta(), 4);
    ASSERT_EQ(castAt(p, "Test Slide", brute), Response::RespOk);
    EXPECT_EQ(brute->getPT(), "2/2");
    EXPECT_FALSE(brute->hasManualPtDelta());
    ASSERT_EQ(undo(p), Response::RespOk);
    EXPECT_EQ(brute->getManualPowerDelta(), 4);
    EXPECT_EQ(brute->getManualToughnessDelta(), 4);
}

TEST_F(TurnFaceDownTest, AnAttackerStaysInCombatAndDealsTwo)
{
    Server_Player *p = players[0];
    Server_Card *brute = put(p, "Test Brute");
    brute->setAttribute(AttrSummoningSick, "0", nullptr);
    game->setActivePhase(5); // declare attackers
    Command_DeclareAttacker declare;
    declare.set_card_id(brute->getId());
    declare.set_defender_player_id(players[1]->getPlayerId());
    ASSERT_EQ(send(p, declare), Response::RespOk);
    Command_ConfirmCombat confirm;
    confirm.set_step(Command_ConfirmCombat::ATTACKERS);
    ASSERT_EQ(send(p, confirm), Response::RespOk);

    ASSERT_EQ(castAt(p, "Test Slide", brute), Response::RespOk);
    EXPECT_TRUE(brute->getFaceDown());
    EXPECT_TRUE(brute->getAttacking());
    ASSERT_EQ(game->getCombat().getAttacks().size(), 1);
    EXPECT_EQ(game->getCombat().getAttacks().first().attackerCardId, brute->getId());

    game->setActivePhase(6);
    confirm.set_step(Command_ConfirmCombat::BLOCKERS);
    ASSERT_EQ(send(players[1], confirm), Response::RespOk);
    game->setActivePhase(7);
    const int life = lifeOf(players[1]);
    uis[1]->clear();
    ASSERT_EQ(send(p, Command_DealCombatDamage()), Response::RespOk);
    EXPECT_EQ(lifeOf(players[1]), life - 2);
    EXPECT_EQ(uis[1]->sent.find("Test Brute"), std::string::npos);
}
