/** @file undo_removed_attacker_test.cpp
 *  @brief Undoing a spell that took an attacker or a blocker off the battlefield gives it its place in the combat back
 *         (#3617), played with the commands a client sends (processGameCommand). Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_card_effects.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QCoreApplication>
#include <QEvent>
#include <QList>
#include <QString>
#include <gtest/gtest.h>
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
#include <libcockatrice/protocol/pb/command_kick_from_game.pb.h>
#include <libcockatrice/protocol/pb/command_leave_game.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_combat.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/turn_history.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

class QuietRng : public RNG_Abstract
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
    {"banded", "Name:Test Banded\nManaCost:1 W\nTypes:Creature Soldier\nPT:2/2\nK:Banding\n"},
    {"banded2", "Name:Test Banded Two\nManaCost:1 W\nTypes:Creature Soldier\nPT:2/2\nK:Banding\n"},
    {"banded_menace", "Name:Test Banded Menace\nManaCost:1 W\nTypes:Creature Soldier\nPT:2/2\nK:Banding\nK:Menace\n"},
    {"squirrel", "Name:Test Squirrel\nManaCost:G\nTypes:Creature Squirrel\nPT:1/1\n"},
    {"giant", "Name:Test Giant\nManaCost:3 R\nTypes:Creature Giant\nPT:4/4\n"},
    {"ogre", "Name:Test Ogre\nManaCost:4 R\nTypes:Creature Ogre\nPT:5/5\n"},
    {"lancer", "Name:Test Lancer\nManaCost:1 W\nTypes:Creature Human\nPT:2/2\nK:First Strike\n"},
    {"walker", "Name:Test Walker\nManaCost:3\nTypes:Planeswalker\nLoyalty:3\n"},
    {"condemn", "Name:Test Condemn\nManaCost:W\nTypes:Instant\n"
                "A:SP$ ChangeZone | ValidTgts$ Creature.attacking | Origin$ Battlefield | Destination$ Library | "
                "LibraryPosition$ -1\n"},
    {"doom", "Name:Test Doom\nManaCost:1 B\nTypes:Instant\nA:SP$ Destroy | ValidTgts$ Creature\n"},
    {"ruin", "Name:Test Ruin\nManaCost:2 B\nTypes:Instant\nA:SP$ Destroy | ValidTgts$ Permanent\n"},
    {"tuck", "Name:Test Tuck\nManaCost:2 U\nTypes:Instant\n"
             "A:SP$ ChangeZone | ValidTgts$ Permanent | Origin$ Battlefield | Destination$ Library | "
             "LibraryPosition$ -1\n"},
    {"altar", "Name:Test Altar\nManaCost:3\nTypes:Artifact\n"
              "A:AB$ Mana | Cost$ Sac<1/Creature> | Produced$ C | Amount$ 2\n"},
    {"wrath", "Name:Test Wrath\nManaCost:2 W W\nTypes:Sorcery\nA:SP$ DestroyAll | ValidCards$ Creature\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const auto &script : kScripts) {
        const QString text = QString::fromLatin1(script[1]);
        for (int i = 0; i < 4; ++i) {
            deck.addCard(text.section(QLatin1Char('\n'), 0, 0).mid(5), "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

class UndoRemovedAttackerTest : public ::testing::Test
{
protected:
    QuietRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};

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
        keepAllOpeningHands(game);
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from the hand or library to @p to.
    static Server_Card *put(Server_Player *player, const QString &name, const char *to = ZoneNames::TABLE)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() != name) {
                    continue;
                }
                const QList<Server_Card *> before = zone(player, to)->getCards();
                CardToMove move;
                move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0), Response::RespOk);
                for (Server_Card *moved : zone(player, to)->getCards()) {
                    if (!before.contains(moved)) {
                        return moved;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static constexpr int kDeclareAttackers = 5;
    static constexpr int kDeclareBlockers = 6;
    static constexpr int kMainTwo = 9;

    /// Sends @p command the way a client does, with everything the server does after a command.
    Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        ResponseContainer rc(0);
        GameEventStorage ges;
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    /// Moves the game to @p phase, unless the server's own step advance already did.
    void goTo(int phase)
    {
        if (game->getActivePhase() != phase) {
            GameCommand command;
            command.MutableExtension(Command_SetActivePhase::ext)->set_phase(phase);
            ASSERT_EQ(send(players[0], command), Response::RespOk);
        }
        ASSERT_EQ(game->getActivePhase(), phase);
    }

    Response::ResponseCode attack(const Server_Card *card, int defender = 1, int defenderCard = -1)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_DeclareAttacker::ext);
        cmd->set_card_id(card->getId());
        cmd->set_defender_player_id(players[defender]->getPlayerId());
        cmd->set_defender_card_id(defenderCard);
        return send(players[0], command);
    }

    Response::ResponseCode
    block(const Server_Card *blocker, const Server_Card *attacker, int defender = 1, bool remove = false)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_DeclareBlocker::ext);
        cmd->set_card_id(blocker->getId());
        cmd->set_attacker_player_id(players[0]->getPlayerId());
        cmd->set_attacker_card_id(attacker->getId());
        cmd->set_remove(remove);
        return send(players[defender], command);
    }

    Response::ResponseCode confirm(Server_Player *player, bool blockers)
    {
        GameCommand command;
        command.MutableExtension(Command_ConfirmCombat::ext)
            ->set_step(blockers ? Command_ConfirmCombat::BLOCKERS : Command_ConfirmCombat::ATTACKERS);
        return send(player, command);
    }

    Response::ResponseCode dealDamage()
    {
        GameCommand command;
        command.MutableExtension(Command_DealCombatDamage::ext)->set_preview(false);
        return send(players[0], command);
    }

    Response::ResponseCode resolve(Server_Player *player, const Server_Card *card)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card->getId());
        return send(player, command);
    }

    Response::ResponseCode undo(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_UndoResolve::ext);
        return send(player, command);
    }

    /// @p seat makes a 2/2 Test Bear token.
    Server_Card *bearToken(int seat = 0)
    {
        const QList<Server_Card *> before = zone(players[seat], ZoneNames::TABLE)->getCards();
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_CreateToken::ext);
        cmd->set_zone(ZoneNames::TABLE);
        cmd->set_card_name("Test Bear");
        cmd->set_pt("2/2");
        cmd->set_destroy_on_zone_change(true);
        cmd->set_x(0);
        cmd->set_y(0);
        EXPECT_EQ(send(players[seat], command), Response::RespOk);
        for (Server_Card *card : zone(players[seat], ZoneNames::TABLE)->getCards()) {
            if (!before.contains(card)) {
                return card;
            }
        }
        ADD_FAILURE() << "no token";
        return nullptr;
    }

    static Server_Card *onTableCalled(Server_Player *player, const QString &name)
    {
        for (Server_Card *card : zone(player, ZoneNames::TABLE)->getCards()) {
            if (card->getName() == name) {
                return card;
            }
        }
        return nullptr;
    }

    /// @p player casts @p name on @p target, on the battlefield of @p owner: the spell on the stack, aimed.
    Server_Card *cast(Server_Player *player, const char *name, const Server_Card *target, const Server_Player *owner)
    {
        Server_Card *spell = put(player, name, ZoneNames::STACK);
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_CreateArrow::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(ZoneNames::STACK);
        cmd->set_start_card_id(spell->getId());
        cmd->set_target_player_id(owner->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        cmd->set_target_card_id(target->getId());
        EXPECT_EQ(send(player, command), Response::RespOk);
        return spell;
    }

    /// @p attacker attacks player 1, who blocks it with @p first and @p second and confirms.
    void blockedByBoth(const Server_Card *attacker, const Server_Card *first, const Server_Card *second)
    {
        goTo(kDeclareAttackers);
        ASSERT_EQ(attack(attacker), Response::RespOk);
        ASSERT_EQ(confirm(players[0], false), Response::RespOk);
        goTo(kDeclareBlockers);
        ASSERT_EQ(block(first, attacker), Response::RespOk);
        ASSERT_EQ(block(second, attacker), Response::RespOk);
        ASSERT_EQ(confirm(players[1], true), Response::RespOk);
    }

    /// Player 0 sacrifices @p card to @p altar for mana.
    Response::ResponseCode sacrificeForMana(const Server_Card *altar, const Server_Card *card)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_TapForMana::ext);
        cmd->set_card_id(altar->getId());
        cmd->set_ability_index(0);
        cmd->set_sacrifice_card_id(card->getId());
        return send(players[0], command);
    }

    Response::ResponseCode undoMana()
    {
        GameCommand command;
        command.MutableExtension(Command_UndoMana::ext);
        return send(players[0], command);
    }

    /// An attacker and its blocker, one of them a token, die to one Wrath. The undo makes the token again as a new
    /// object.
    void wrathWithTokens(bool tokenAttacks)
    {
        const Server_Card *attacker = tokenAttacks ? bearToken() : put(players[0], "Test Bear");
        const Server_Card *blocker = tokenAttacks ? put(players[1], "Test Ogre") : bearToken(1);
        ASSERT_NE(attacker, nullptr);
        ASSERT_NE(blocker, nullptr);
        goTo(kDeclareAttackers);
        ASSERT_EQ(attack(attacker), Response::RespOk);
        ASSERT_EQ(confirm(players[0], false), Response::RespOk);
        goTo(kDeclareBlockers);
        ASSERT_EQ(block(blocker, attacker), Response::RespOk);
        const Server_Card *wrath = put(players[0], "Test Wrath", ZoneNames::STACK);
        const std::string before = combatNow();
        for (int round = 0; round < 2; ++round) {
            ASSERT_EQ(resolve(players[0], wrath), Response::RespOk);
            ASSERT_TRUE(game->getCombat().getAttacks().isEmpty());
            ASSERT_EQ(undo(players[0]), Response::RespOk);
            EXPECT_EQ(combatNow(), before);
            ASSERT_EQ(game->getCombat().getAttacks().size(), 1);
            EXPECT_EQ(game->getCombat().getAttacks().first().blockers.size(), 1);
        }
    }

    /// The combat as the clients are told it.
    std::string combatNow() const
    {
        ServerInfo_Combat info;
        game->getCombat().fillInfo(&info);
        return info.SerializeAsString();
    }

    const CombatAttack *attackOf(const Server_Card *card) const
    {
        return game->getCombat().findAttack(players[0]->getPlayerId(), card->getId());
    }

    static QPair<int, int> key(const Server_Player *player, const Server_Card *card)
    {
        return {player->getPlayerId(), card->getId()};
    }

    /// Whether the turn's history has @p card, as the object it is now, attacking player 1.
    bool attackedThisTurn(const Server_Card *card) const
    {
        return game->getTurnHistory()
            ->attackedPlayersBySource.value({card->getSerial(), card->getZoneChanges()})
            .contains(players[1]->getPlayerId());
    }

    static int life(Server_Player *player)
    {
        return player->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
    }
};

// Condemn puts the bear on the bottom of the library; the squirrel, already blocked, is not touched by it.
TEST_F(UndoRemovedAttackerTest, CondemnedAttackerAttacksAgainAndTheOtherAttackerStaysBlocked)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *squirrel = put(players[0], "Test Squirrel");
    Server_Card *ogre = put(players[1], "Test Ogre");
    goTo(kDeclareAttackers);
    ASSERT_EQ(attack(bear), Response::RespOk);
    ASSERT_EQ(attack(squirrel), Response::RespOk);
    ASSERT_EQ(confirm(players[0], false), Response::RespOk);
    goTo(kDeclareBlockers);
    ASSERT_EQ(block(ogre, squirrel), Response::RespOk);
    ASSERT_TRUE(attackedThisTurn(bear));
    const Server_Card *condemn = cast(players[1], "Test Condemn", bear, players[0]);
    for (int round = 0; round < 2; ++round) {
        ASSERT_EQ(resolve(players[1], condemn), Response::RespOk);
        ASSERT_EQ(onTableCalled(players[0], "Test Bear"), nullptr);
        ASSERT_EQ(game->getCombat().getAttacks().size(), 1);
        ASSERT_EQ(undo(players[1]), Response::RespOk);
        bear = onTableCalled(players[0], "Test Bear"); // back from the library under a new id
        ASSERT_NE(bear, nullptr);
        EXPECT_TRUE(bear->getAttacking());
        EXPECT_TRUE(bear->getTapped());
        EXPECT_TRUE(attackedThisTurn(bear));
        ASSERT_EQ(game->getCombat().getAttacks().size(), 2);
        EXPECT_EQ(game->getCombat().getAttacks().first().attackerCardId, bear->getId()) << "in the order declared";
        const CombatAttack *again = attackOf(bear);
        ASSERT_NE(again, nullptr);
        EXPECT_EQ(again->defenderPlayerId, players[1]->getPlayerId());
        EXPECT_EQ(again->defenderCardId, -1);
        EXPECT_FALSE(again->blocked);
        EXPECT_TRUE(game->getCombat().getTappedByDeclare().contains(key(players[0], bear)));
        const CombatAttack *other = attackOf(squirrel);
        ASSERT_NE(other, nullptr);
        EXPECT_TRUE(other->blocked);
        EXPECT_TRUE(other->blockers == (QList<QPair<int, int>>{key(players[1], ogre)}));
        EXPECT_FALSE(game->getCombat().getBlockersConfirmed());
        ASSERT_EQ(zone(players[1], ZoneNames::STACK)->getCards().size(), 1);
        condemn = zone(players[1], ZoneNames::STACK)->getCards().first();
    }
    ASSERT_EQ(confirm(players[1], true), Response::RespOk);
    ASSERT_EQ(dealDamage(), Response::RespOk);
    EXPECT_EQ(life(players[1]), 38) << "the bear is not blocked, the squirrel is";
    EXPECT_EQ(onTableCalled(players[0], "Test Squirrel"), nullptr);
}

TEST_F(UndoRemovedAttackerTest, DestroyedAttackerIsBlockedByTheSameCreaturesAgain)
{
    startGame();
    Server_Card *giant = put(players[0], "Test Giant");
    Server_Card *ogre = put(players[1], "Test Ogre");
    Server_Card *bear = put(players[1], "Test Bear");
    blockedByBoth(giant, ogre, bear);
    const Server_Card *doom = cast(players[1], "Test Doom", giant, players[0]);
    const std::string before = combatNow();
    for (int round = 0; round < 2; ++round) {
        ASSERT_EQ(resolve(players[1], doom), Response::RespOk);
        ASSERT_TRUE(game->getCombat().getAttacks().isEmpty());
        ASSERT_EQ(undo(players[1]), Response::RespOk);
        EXPECT_EQ(combatNow(), before);
        ASSERT_NE(attackOf(giant), nullptr);
        EXPECT_TRUE(attackOf(giant)->blockers ==
                    (QList<QPair<int, int>>{key(players[1], ogre), key(players[1], bear)}));
    }
}

TEST_F(UndoRemovedAttackerTest, DestroyedBandMemberComesBackIntoTheWholeBand)
{
    startGame();
    Server_Card *a = put(players[0], "Test Banded");
    Server_Card *b = put(players[0], "Test Banded Two");
    Server_Card *ogre = put(players[1], "Test Ogre");
    goTo(kDeclareAttackers);
    ASSERT_EQ(attack(a), Response::RespOk);
    ASSERT_EQ(attack(b), Response::RespOk);
    ASSERT_EQ(confirm(players[0], false), Response::RespOk);
    goTo(kDeclareBlockers);
    ASSERT_EQ(block(ogre, a), Response::RespOk);
    ASSERT_NE(attackOf(a), nullptr);
    ASSERT_NE(attackOf(b), nullptr);
    ASSERT_NE(attackOf(a)->bandId, 0);
    ASSERT_EQ(attackOf(a)->bandId, attackOf(b)->bandId);
    const QPair<int, int> blocker = key(players[1], ogre);
    ASSERT_TRUE(attackOf(a)->blockers.contains(blocker));
    ASSERT_TRUE(attackOf(b)->blockers.contains(blocker));

    const Server_Card *doom = cast(players[1], "Test Doom", a, players[0]);
    ASSERT_EQ(resolve(players[1], doom), Response::RespOk);
    ASSERT_EQ(attackOf(a), nullptr);
    ASSERT_NE(attackOf(b), nullptr);
    EXPECT_EQ(attackOf(b)->bandId, 0) << "a survivor left alone in its band is no longer banded";

    ASSERT_EQ(undo(players[1]), Response::RespOk);
    ASSERT_NE(attackOf(a), nullptr);
    EXPECT_NE(attackOf(a)->bandId, 0);
    EXPECT_EQ(attackOf(a)->bandId, attackOf(b)->bandId) << "the undo restores the whole band, not half of it";
    EXPECT_TRUE(attackOf(a)->blocked);
    EXPECT_TRUE(attackOf(b)->blocked);
    EXPECT_TRUE(attackOf(a)->blockers.contains(blocker));
    EXPECT_TRUE(attackOf(b)->blockers.contains(blocker));
    EXPECT_TRUE(attackOf(a)->declaredBlockers.contains(blocker))
        << "the blocker was still declared against the restored member";
}

TEST_F(UndoRemovedAttackerTest, MovingABlockBetweenBandMembersIsUndoed)
{
    startGame();
    Server_Card *plain = put(players[0], "Test Banded");
    Server_Card *menace = put(players[0], "Test Banded Menace");
    Server_Card *ogre = put(players[1], "Test Ogre");
    goTo(kDeclareAttackers);
    ASSERT_EQ(attack(plain), Response::RespOk);
    ASSERT_EQ(attack(menace), Response::RespOk);
    ASSERT_EQ(confirm(players[0], false), Response::RespOk);
    goTo(kDeclareBlockers);
    const QPair<int, int> blocker = key(players[1], ogre);

    ASSERT_EQ(block(ogre, plain), Response::RespOk);
    ASSERT_EQ(attackOf(plain)->bandId, attackOf(menace)->bandId);
    ASSERT_NE(attackOf(plain)->bandId, 0);
    ASSERT_TRUE(attackOf(plain)->blockers.contains(blocker));
    ASSERT_TRUE(attackOf(menace)->blockers.contains(blocker));
    ASSERT_TRUE(attackOf(plain)->declaredBlockers.contains(blocker));
    ASSERT_FALSE(attackOf(menace)->declaredBlockers.contains(blocker));

    ASSERT_EQ(block(ogre, plain, 1, true), Response::RespOk);
    ASSERT_FALSE(attackOf(plain)->blocked);
    ASSERT_FALSE(attackOf(menace)->blocked);

    // Moving the block from the plain member to the menace member leaves the blockers and band ids the same; only
    // the member the blocker was declared on changes.
    ASSERT_EQ(block(ogre, menace), Response::RespOk);
    ASSERT_TRUE(attackOf(plain)->blockers.contains(blocker));
    ASSERT_TRUE(attackOf(menace)->blockers.contains(blocker));
    ASSERT_EQ(attackOf(plain)->bandId, attackOf(menace)->bandId);
    ASSERT_FALSE(attackOf(plain)->declaredBlockers.contains(blocker));
    ASSERT_TRUE(attackOf(menace)->declaredBlockers.contains(blocker));

    ASSERT_EQ(undo(players[1]), Response::RespOk);
    ASSERT_NE(attackOf(plain), nullptr);
    ASSERT_NE(attackOf(menace), nullptr);
    EXPECT_FALSE(attackOf(plain)->blocked);
    EXPECT_FALSE(attackOf(menace)->blocked);
    EXPECT_TRUE(attackOf(plain)->blockers.isEmpty());
    EXPECT_TRUE(attackOf(menace)->blockers.isEmpty());
    EXPECT_TRUE(attackOf(plain)->declaredBlockers.isEmpty());
    EXPECT_TRUE(attackOf(menace)->declaredBlockers.isEmpty());
}

TEST_F(UndoRemovedAttackerTest, DestroyedBlockerBlocksAgain)
{
    startGame();
    Server_Card *giant = put(players[0], "Test Giant");
    Server_Card *ogre = put(players[1], "Test Ogre");
    Server_Card *bear = put(players[1], "Test Bear");
    blockedByBoth(giant, ogre, bear);
    const Server_Card *doom = cast(players[0], "Test Doom", ogre, players[1]);
    const std::string before = combatNow();
    for (int round = 0; round < 2; ++round) {
        ASSERT_EQ(resolve(players[0], doom), Response::RespOk);
        ASSERT_NE(attackOf(giant), nullptr);
        ASSERT_EQ(attackOf(giant)->blockers.size(), 1);
        ASSERT_EQ(undo(players[0]), Response::RespOk);
        EXPECT_EQ(combatNow(), before) << "in the order they were declared";
    }
}

TEST_F(UndoRemovedAttackerTest, AttackerAndBlockerThatDiedTogetherAreInTheCombatAgain)
{
    startGame();
    Server_Card *giant = put(players[0], "Test Giant");
    Server_Card *squirrel = put(players[0], "Test Squirrel");
    Server_Card *ogre = put(players[1], "Test Ogre");
    goTo(kDeclareAttackers);
    ASSERT_EQ(attack(giant), Response::RespOk);
    ASSERT_EQ(attack(squirrel, 2), Response::RespOk);
    ASSERT_EQ(confirm(players[0], false), Response::RespOk);
    goTo(kDeclareBlockers);
    ASSERT_EQ(block(ogre, giant), Response::RespOk);
    const Server_Card *wrath = put(players[0], "Test Wrath", ZoneNames::STACK);
    const std::string before = combatNow();
    for (int round = 0; round < 2; ++round) {
        ASSERT_EQ(resolve(players[0], wrath), Response::RespOk);
        ASSERT_TRUE(game->getCombat().getAttacks().isEmpty());
        ASSERT_EQ(undo(players[0]), Response::RespOk);
        EXPECT_EQ(combatNow(), before);
    }
}

TEST_F(UndoRemovedAttackerTest, AttackOnAPlaneswalkerIsOnThatPlaneswalkerAgain)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *walker = put(players[1], "Test Walker");
    goTo(kDeclareAttackers);
    ASSERT_EQ(attack(bear, 1, walker->getId()), Response::RespOk);
    ASSERT_EQ(confirm(players[0], false), Response::RespOk);
    const Server_Card *doom = cast(players[1], "Test Doom", bear, players[0]);
    const std::string before = combatNow();
    ASSERT_EQ(resolve(players[1], doom), Response::RespOk);
    ASSERT_EQ(attackOf(bear), nullptr);
    ASSERT_EQ(undo(players[1]), Response::RespOk);
    EXPECT_EQ(combatNow(), before);
    ASSERT_NE(attackOf(bear), nullptr);
    EXPECT_EQ(attackOf(bear)->defenderCardId, walker->getId());
}

// The attack stays when the planeswalker leaves (CR 506.4c), and is on that planeswalker when it is back.
TEST_F(UndoRemovedAttackerTest, AttackedPlaneswalkerIsAttackedAgain)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *walker = put(players[1], "Test Walker");
    goTo(kDeclareAttackers);
    ASSERT_EQ(attack(bear, 1, walker->getId()), Response::RespOk);
    ASSERT_EQ(confirm(players[0], false), Response::RespOk);
    for (const char *removal : {"Test Ruin", "Test Tuck"}) { // from the library it comes back under a new id
        const Server_Card *spell = cast(players[1], removal, walker, players[1]);
        ASSERT_EQ(resolve(players[1], spell), Response::RespOk);
        ASSERT_EQ(onTableCalled(players[1], "Test Walker"), nullptr) << removal;
        ASSERT_NE(attackOf(bear), nullptr) << removal;
        EXPECT_TRUE(bear->getAttacking()) << removal;
        ASSERT_EQ(undo(players[1]), Response::RespOk);
        walker = onTableCalled(players[1], "Test Walker");
        ASSERT_NE(walker, nullptr) << removal;
        ASSERT_NE(attackOf(bear), nullptr) << removal;
        EXPECT_EQ(attackOf(bear)->defenderPlayerId, players[1]->getPlayerId()) << removal;
        EXPECT_EQ(attackOf(bear)->defenderCardId, walker->getId()) << removal;
        EXPECT_TRUE(bear->getAttacking()) << removal;
    }
}

TEST_F(UndoRemovedAttackerTest, DestroyedAttackingTokenAttacksAgain)
{
    startGame();
    const Server_Card *token = bearToken();
    ASSERT_NE(token, nullptr);
    goTo(kDeclareAttackers);
    ASSERT_EQ(attack(token, 2), Response::RespOk);
    ASSERT_EQ(confirm(players[0], false), Response::RespOk);
    const Server_Card *doom = cast(players[1], "Test Doom", token, players[0]);
    const std::string before = combatNow();
    for (int round = 0; round < 2; ++round) {
        ASSERT_EQ(resolve(players[1], doom), Response::RespOk);
        ASSERT_TRUE(game->getCombat().getAttacks().isEmpty());
        ASSERT_EQ(undo(players[1]), Response::RespOk);
        EXPECT_EQ(combatNow(), before);
    }
}

TEST_F(UndoRemovedAttackerTest, TokenBlockerThatDiedWithItsAttackerBlocksAgain)
{
    startGame();
    wrathWithTokens(false);
}

TEST_F(UndoRemovedAttackerTest, TokenAttackerThatDiedWithItsBlockerIsBlockedAgain)
{
    startGame();
    wrathWithTokens(true);
}

// The undo of mana leaves the later block alone, so the ogre must not end up blocking both.
TEST_F(UndoRemovedAttackerTest, BlockDeclaredSinceTheSacrificeForManaStays)
{
    startGame();
    Server_Card *altar = put(players[0], "Test Altar");
    Server_Card *giant = put(players[0], "Test Giant");
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *ogre = put(players[1], "Test Ogre");
    goTo(kDeclareAttackers);
    ASSERT_EQ(attack(giant), Response::RespOk);
    ASSERT_EQ(attack(bear), Response::RespOk);
    ASSERT_EQ(confirm(players[0], false), Response::RespOk);
    goTo(kDeclareBlockers);
    ASSERT_EQ(block(ogre, giant), Response::RespOk);
    ASSERT_EQ(sacrificeForMana(altar, giant), Response::RespOk);
    ASSERT_EQ(attackOf(giant), nullptr);
    ASSERT_EQ(block(ogre, bear), Response::RespOk);
    ASSERT_EQ(undoMana(), Response::RespOk);
    ASSERT_NE(attackOf(giant), nullptr);
    EXPECT_TRUE(attackOf(giant)->blockers.isEmpty());
    EXPECT_FALSE(attackOf(giant)->blocked);
    ASSERT_NE(attackOf(bear), nullptr);
    EXPECT_TRUE(attackOf(bear)->blockers == (QList<QPair<int, int>>{key(players[1], ogre)}));
}

// Player 1 confirms after the attacker of player 2 was sacrificed for mana, which locks the blocks.
TEST_F(UndoRemovedAttackerTest, BlocksLockedSinceTheSacrificeForManaAreOpenAgain)
{
    startGame();
    Server_Card *altar = put(players[0], "Test Altar");
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *squirrel = put(players[0], "Test Squirrel");
    goTo(kDeclareAttackers);
    ASSERT_EQ(attack(bear, 1), Response::RespOk);
    ASSERT_EQ(attack(squirrel, 2), Response::RespOk);
    ASSERT_EQ(confirm(players[0], false), Response::RespOk);
    goTo(kDeclareBlockers);
    ASSERT_EQ(sacrificeForMana(altar, squirrel), Response::RespOk);
    ASSERT_EQ(confirm(players[1], true), Response::RespOk);
    ASSERT_TRUE(game->getCombat().getBlockersConfirmed());
    // The mana is gone when the step ended; its undo is then the first one.
    for (int i = 0; i < 2 && !attackOf(squirrel); ++i) {
        ASSERT_EQ(undoMana(), Response::RespOk);
    }
    ASSERT_NE(attackOf(squirrel), nullptr);
    EXPECT_FALSE(game->getCombat().getBlockersConfirmed()) << "player 2 has not confirmed";
    EXPECT_TRUE(game->getCombat().getBlockConfirmedBy().contains(players[1]->getPlayerId()));
}

// The sacrifice for mana itself locks the blocks, and the first strike damage is dealt before the mana is undone.
TEST_F(UndoRemovedAttackerTest, BlocksStayLockedOnceDamageWasDealt)
{
    startGame();
    Server_Card *altar = put(players[0], "Test Altar");
    Server_Card *lancer = put(players[0], "Test Lancer");
    Server_Card *giant = put(players[0], "Test Giant");
    Server_Card *squirrel = put(players[0], "Test Squirrel");
    Server_Card *ogre = put(players[2], "Test Ogre");
    goTo(kDeclareAttackers);
    ASSERT_EQ(attack(lancer, 1), Response::RespOk);
    ASSERT_EQ(attack(giant, 1), Response::RespOk);
    ASSERT_EQ(attack(squirrel, 2), Response::RespOk);
    ASSERT_EQ(confirm(players[0], false), Response::RespOk);
    goTo(kDeclareBlockers);
    ASSERT_EQ(confirm(players[1], true), Response::RespOk);
    ASSERT_FALSE(game->getCombat().getBlockersConfirmed());
    ASSERT_EQ(sacrificeForMana(altar, squirrel), Response::RespOk);
    ASSERT_TRUE(game->getCombat().getBlockersConfirmed());
    ASSERT_EQ(dealDamage(), Response::RespOk);
    ASSERT_EQ(game->getCombat().getDamageStep(), 1);
    ASSERT_EQ(life(players[1]), 38);
    // The mana is gone when the step ended; its undo is then the first one.
    for (int i = 0; i < 2 && !attackOf(squirrel); ++i) {
        ASSERT_EQ(undoMana(), Response::RespOk);
    }
    ASSERT_NE(attackOf(squirrel), nullptr);
    EXPECT_TRUE(squirrel->getAttacking());
    EXPECT_TRUE(game->getCombat().getBlockersConfirmed());
    EXPECT_NE(block(ogre, squirrel, 2), Response::RespOk);
    EXPECT_EQ(game->getCombat().getDamageStep(), 1);
    EXPECT_EQ(life(players[1]), 38);
    ASSERT_EQ(dealDamage(), Response::RespOk);
    EXPECT_EQ(life(players[1]), 34) << "the giant only: the lancer dealt its damage already";
    EXPECT_EQ(life(players[2]), 39);
}

// Player 1 has confirmed their blocks, player 2 has not. Without the attack on player 2 the blocks are locked.
TEST_F(UndoRemovedAttackerTest, BlocksLockedByTheRemovalAreOpenAgain)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *squirrel = put(players[0], "Test Squirrel");
    Server_Card *ogre = put(players[2], "Test Ogre");
    goTo(kDeclareAttackers);
    ASSERT_EQ(attack(bear, 1), Response::RespOk);
    ASSERT_EQ(attack(squirrel, 2), Response::RespOk);
    ASSERT_EQ(confirm(players[0], false), Response::RespOk);
    goTo(kDeclareBlockers);
    ASSERT_EQ(confirm(players[1], true), Response::RespOk);
    ASSERT_FALSE(game->getCombat().getBlockersConfirmed());
    const Server_Card *doom = cast(players[1], "Test Doom", squirrel, players[0]);
    const std::string before = combatNow();
    ASSERT_EQ(resolve(players[1], doom), Response::RespOk);
    ASSERT_TRUE(game->getCombat().getBlockersConfirmed());
    ASSERT_EQ(undo(players[1]), Response::RespOk);
    EXPECT_EQ(combatNow(), before);
    EXPECT_FALSE(game->getCombat().getBlockersConfirmed());
    EXPECT_EQ(block(ogre, squirrel, 2), Response::RespOk) << "player 2 can still block";
}

// The combat ends without an undo entry of its own: the creature comes back, but not into a combat that is over.
TEST_F(UndoRemovedAttackerTest, AttackerIsNotAttackingOnceThatCombatIsOver)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *squirrel = put(players[0], "Test Squirrel"); // keeps the combat going without the bear
    goTo(kDeclareAttackers);
    ASSERT_EQ(attack(bear), Response::RespOk);
    ASSERT_EQ(attack(squirrel), Response::RespOk);
    ASSERT_EQ(confirm(players[0], false), Response::RespOk);
    ASSERT_EQ(resolve(players[1], cast(players[1], "Test Doom", bear, players[0])), Response::RespOk);
    game->setActivePhase(kMainTwo);
    ASSERT_EQ(undo(players[1]), Response::RespOk);
    ASSERT_EQ(onTableCalled(players[0], "Test Bear"), bear);
    EXPECT_FALSE(bear->getAttacking());
    EXPECT_FALSE(game->getCombat().isActive());
}

// Two attackers of the first combat are sacrificed for mana, and that is undone in a second combat of the same turn.
// Undoing the later sacrifice puts this turn's records back to the first combat; the other one still isn't in this one.
TEST_F(UndoRemovedAttackerTest, AttackersOfTheFirstCombatDoNotJoinTheSecond)
{
    startGame();
    Server_Card *altar = put(players[0], "Test Altar");
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *giant = put(players[0], "Test Giant");
    Server_Card *squirrel = put(players[0], "Test Squirrel");
    goTo(kDeclareAttackers);
    ASSERT_EQ(attack(bear), Response::RespOk);
    ASSERT_EQ(attack(giant), Response::RespOk);
    ASSERT_EQ(confirm(players[0], false), Response::RespOk);
    ASSERT_EQ(sacrificeForMana(altar, bear), Response::RespOk);
    ASSERT_EQ(sacrificeForMana(altar, giant), Response::RespOk);
    game->setActivePhase(kMainTwo);
    game->setActivePhase(kDeclareAttackers - 1);
    game->setActivePhase(kDeclareAttackers);
    ASSERT_EQ(attack(squirrel), Response::RespOk);
    // The mana is gone with the step; its undo is then the first one.
    for (int i = 0; i < 4 && onTableCalled(players[0], "Test Bear") != bear; ++i) {
        ASSERT_EQ(undoMana(), Response::RespOk);
    }
    ASSERT_EQ(onTableCalled(players[0], "Test Bear"), bear);
    ASSERT_EQ(onTableCalled(players[0], "Test Giant"), giant);
    EXPECT_FALSE(giant->getAttacking());
    EXPECT_FALSE(bear->getAttacking());
    ASSERT_EQ(game->getCombat().getAttacks().size(), 1);
    EXPECT_NE(attackOf(squirrel), nullptr);
}

// A creature sacrificed for mana keeps the number of its combat, also when an undo goes back to before that combat. The
// combat begun after that is another one.
TEST_F(UndoRemovedAttackerTest, CombatBegunAgainAfterAnUndoHasANewNumber)
{
    startGame();
    goTo(kDeclareAttackers - 2);
    const int before = game->getCombatSerial();
    goTo(kDeclareAttackers - 1);
    const int first = game->getCombatSerial();
    EXPECT_NE(first, before);
    ASSERT_EQ(undo(players[0]), Response::RespOk);
    ASSERT_EQ(game->getActivePhase(), kDeclareAttackers - 2);
    EXPECT_EQ(game->getCombatSerial(), before);
    goTo(kDeclareAttackers - 1);
    EXPECT_NE(game->getCombatSerial(), before);
    EXPECT_NE(game->getCombatSerial(), first);
}

/// #3686: the tap's entry names the creature and what was attached to it, and restores no zone.
TEST_F(UndoRemovedAttackerTest, UndoOfATapIsRefusedWhileTheEquippedCreatureIsSacrificedForMana)
{
    startGame();
    Server_Card *altar = put(players[0], "Test Altar");
    Server_Card *sword = put(players[0], "Test Altar");
    Server_Card *bear = put(players[0], "Test Bear");
    GameCommand attach;
    auto *link = attach.MutableExtension(Command_AttachCard::ext);
    link->set_start_zone(ZoneNames::TABLE);
    link->set_card_id(sword->getId());
    link->set_target_player_id(players[0]->getPlayerId());
    link->set_target_zone(ZoneNames::TABLE);
    link->set_target_card_id(bear->getId());
    ASSERT_EQ(send(players[0], attach), Response::RespOk);
    GameCommand tap;
    auto *attr = tap.MutableExtension(Command_SetCardAttr::ext);
    attr->set_zone(ZoneNames::TABLE);
    attr->set_card_id(bear->getId());
    attr->set_attribute(AttrTapped);
    attr->set_attr_value("1");
    ASSERT_EQ(send(players[0], tap), Response::RespOk);
    ASSERT_EQ(sacrificeForMana(altar, bear), Response::RespOk);
    ASSERT_EQ(sword->getParentCard(), nullptr);

    EXPECT_NE(undo(players[0]), Response::RespOk);
    EXPECT_EQ(bear->getZone(), zone(players[0], ZoneNames::GRAVE));
    EXPECT_TRUE(bear->getAttachedCards().isEmpty());
    EXPECT_EQ(undoMana(), Response::RespOk);
    EXPECT_EQ(bear->getZone(), zone(players[0], ZoneNames::TABLE));
    undo(players[0]);
    for (const Server_Card *attached : bear->getAttachedCards()) {
        EXPECT_EQ(attached->getParentCard(), bear);
    }
    EXPECT_EQ(sword->getParentCard() == bear, bear->getAttachedCards().contains(sword));
}

/// #3688: the land's entry was made while the creature was in the graveyard.
TEST_F(UndoRemovedAttackerTest, CreatureBackFromAManaSacrificeStaysWhenAnOlderActionIsUndone)
{
    startGame();
    goTo(3);
    Server_Card *altar = put(players[0], "Test Altar");
    Server_Card *bear = put(players[0], "Test Bear");
    ASSERT_EQ(sacrificeForMana(altar, bear), Response::RespOk);
    GameCommand move;
    auto *cmd = move.MutableExtension(Command_MoveCard::ext);
    cmd->set_start_player_id(players[0]->getPlayerId());
    cmd->set_start_zone(ZoneNames::HAND);
    cmd->set_target_player_id(players[0]->getPlayerId());
    cmd->set_target_zone(ZoneNames::TABLE);
    cmd->set_x(0);
    cmd->set_y(0);
    cmd->mutable_cards_to_move()->add_card()->set_card_id(put(players[0], "Test Ogre", ZoneNames::HAND)->getId());
    ASSERT_EQ(send(players[0], move), Response::RespOk);
    ASSERT_EQ(undoMana(), Response::RespOk);
    ASSERT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().contains(bear));
    EXPECT_EQ(undo(players[0]), Response::RespOk) << "the land's entry keeps the creature that came back";
    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().contains(bear));
}

/// A player who is out of the game takes their cards along at once. Entries, arrows and attachments still name them.
class UndoAfterAPlayerIsOutTest : public UndoRemovedAttackerTest
{
protected:
    int argc = 0;
    QCoreApplication app{argc, nullptr}; // deleteLater does nothing without one

    /// @p start on the battlefield of @p player points at @p target of @p owner, or at that player.
    void point(Server_Player *player, const Server_Card *start, const Server_Player *owner, const Server_Card *target)
    {
        GameCommand command;
        auto *arrow = command.MutableExtension(Command_CreateArrow::ext);
        arrow->set_start_player_id(player->getPlayerId());
        arrow->set_start_zone(ZoneNames::TABLE);
        arrow->set_start_card_id(start->getId());
        arrow->set_target_player_id(owner->getPlayerId());
        if (target) {
            arrow->set_target_zone(ZoneNames::TABLE);
            arrow->set_target_card_id(target->getId());
        }
        ASSERT_EQ(send(player, command), Response::RespOk);
    }

    void attach(Server_Player *player, const Server_Card *card, const Server_Player *owner, const Server_Card *target)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_AttachCard::ext);
        cmd->set_start_zone(ZoneNames::TABLE);
        cmd->set_card_id(card->getId());
        cmd->set_target_player_id(owner->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        cmd->set_target_card_id(target->getId());
        ASSERT_EQ(send(player, command), Response::RespOk);
    }

    /// Arrows, attachments and a token that an undo made again, between the first two players in both directions.
    void setUpBoard()
    {
        startGame();
        Server_Player *a = players[0];
        Server_Player *b = players[1];
        Server_Card *ogreA = put(a, "Test Ogre");
        Server_Card *ogreB = put(b, "Test Ogre");
        attach(a, put(a, "Test Altar"), b, ogreB);
        attach(b, put(b, "Test Altar"), a, ogreA);
        Server_Card *tokenA = bearToken(0);
        Server_Card *tokenB = bearToken(1);
        ASSERT_NE(tokenA, nullptr);
        ASSERT_NE(tokenB, nullptr);
        point(a, ogreA, b, tokenB);
        point(b, ogreB, a, tokenA);
        ASSERT_EQ(resolve(a, put(a, "Test Wrath", ZoneNames::STACK)), Response::RespOk);
        ASSERT_EQ(undo(a), Response::RespOk);
        tokenA = onTableCalled(a, "Test Bear");
        tokenB = onTableCalled(b, "Test Bear");
        ASSERT_NE(tokenA, nullptr);
        ASSERT_NE(tokenB, nullptr);
        point(a, ogreA, b, ogreB);
        point(a, tokenA, b, tokenB);
        point(a, ogreA, b, nullptr);
        point(b, ogreB, a, ogreA);
        point(b, tokenB, a, tokenA);
        point(b, ogreB, a, nullptr);
    }

    /// The one who stays, and the third player, take back whatever they can. Then the game ends.
    void undoAllAndEnd(int stays)
    {
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        ASSERT_TRUE(game->getGameStarted());
        for (int i = 0; i < 20; ++i) {
            undo(players[stays]);
            undo(players[2]);
            QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        }
        for (const Server_Arrow *arrow : players[stays]->getArrows()) {
            EXPECT_TRUE(zone(players[stays], ZoneNames::TABLE)->getCards().contains(arrow->getStartCard()));
        }
        GameCommand concede;
        concede.MutableExtension(Command_Concede::ext);
        EXPECT_EQ(send(players[2], concede), Response::RespOk);
        EXPECT_FALSE(game->getGameStarted());
    }
};

TEST_F(UndoAfterAPlayerIsOutTest, Conceded)
{
    for (const int out : {0, 1}) {
        SCOPED_TRACE(out);
        setUpBoard();
        GameCommand concede;
        concede.MutableExtension(Command_Concede::ext);
        ASSERT_EQ(send(players[out], concede), Response::RespOk);
        undoAllAndEnd(1 - out);
        delete game;
        game = nullptr;
    }
}

TEST_F(UndoAfterAPlayerIsOutTest, Left)
{
    setUpBoard();
    GameCommand leave;
    leave.MutableExtension(Command_LeaveGame::ext);
    ASSERT_EQ(send(players[1], leave), Response::RespOk);
    undoAllAndEnd(0);
}

TEST_F(UndoAfterAPlayerIsOutTest, Kicked)
{
    setUpBoard();
    GameCommand kick;
    kick.MutableExtension(Command_KickFromGame::ext)->set_player_id(players[1]->getPlayerId());
    ASSERT_EQ(send(players[0], kick), Response::RespOk);
    undoAllAndEnd(0);
}

/// #3687: the zones a withdrawn concession makes anew hold a full deck, which an undo must not delete.
TEST_F(UndoAfterAPlayerIsOutTest, ConcessionTakenBack)
{
    setUpBoard();
    GameCommand concede;
    concede.MutableExtension(Command_Concede::ext);
    ASSERT_EQ(send(players[1], concede), Response::RespOk);
    GameCommand unconcede;
    unconcede.MutableExtension(Command_Unconcede::ext);
    ASSERT_EQ(send(players[1], unconcede), Response::RespOk);
    const auto deckSize = zone(players[1], ZoneNames::DECK)->getCards().size();
    ASSERT_GT(deckSize, 0);
    EXPECT_NE(undo(players[1]), Response::RespOk);
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    EXPECT_EQ(zone(players[1], ZoneNames::DECK)->getCards().size(), deckSize);
    put(players[1], "Test Bear"); // walks the library
    for (const int out : {2, 1}) {
        concede.Clear();
        concede.MutableExtension(Command_Concede::ext);
        EXPECT_EQ(send(players[out], concede), Response::RespOk);
    }
    EXPECT_FALSE(game->getGameStarted());
}

/// #3689: a spell of the player who left stays out of the stack order.
TEST_F(UndoAfterAPlayerIsOutTest, SpellOfAPlayerWhoLeftStaysOffTheStack)
{
    startGame();
    ASSERT_NE(cast(players[1], "Test Doom", put(players[0], "Test Bear"), players[0]), nullptr);
    GameCommand move;
    auto *cmd = move.MutableExtension(Command_MoveCard::ext);
    cmd->set_start_player_id(players[0]->getPlayerId());
    cmd->set_start_zone(ZoneNames::HAND);
    cmd->set_target_player_id(players[0]->getPlayerId());
    cmd->set_target_zone(ZoneNames::STACK);
    cmd->set_x(0);
    cmd->set_y(0);
    cmd->mutable_cards_to_move()->add_card()->set_card_id(put(players[0], "Test Doom", ZoneNames::HAND)->getId());
    ASSERT_EQ(send(players[0], move), Response::RespOk);
    ASSERT_EQ(game->getStackOrder().size(), 2);
    GameCommand leave;
    leave.MutableExtension(Command_LeaveGame::ext);
    const int left = players[1]->getPlayerId();
    ASSERT_EQ(send(players[1], leave), Response::RespOk);
    undo(players[0]);
    for (const StackRef &ref : game->getStackOrder()) {
        EXPECT_NE(ref.playerId, left);
    }
}

/// With two players left the concession ends the game within the same command.
TEST_F(UndoAfterAPlayerIsOutTest, ConcededAsTheLastOpponent)
{
    setUpBoard();
    for (const int out : {2, 1}) {
        GameCommand concede;
        concede.MutableExtension(Command_Concede::ext);
        ASSERT_EQ(send(players[out], concede), Response::RespOk);
    }
    EXPECT_FALSE(game->getGameStarted());
}

} // namespace
