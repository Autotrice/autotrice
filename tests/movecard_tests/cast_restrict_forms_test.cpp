/** @file cast_restrict_forms_test.cpp
 *  @brief W23-1: CantBeCast / CantBeActivated forms read since this slice, with three players (the controller, an
 *         opponent it applies to and one it does not). Made-up cards in Forge syntax.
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
#include <iostream>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_draw_cards.pb.h>
#include <libcockatrice/protocol/pb/command_flip_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_inc_counter.pb.h>
#include <libcockatrice/protocol/pb/command_undo_draw.pb.h>
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/response_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_set_phase_stops.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include "game/server_cast_restrictions.h"
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <QFile>
#include <libcockatrice/rules/effect_registry.h>
#include <QProcessEnvironment>
#include <libcockatrice/protocol/pb/serverinfo_playerproperties.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_play_state.pb.h>
#include <libcockatrice/rules/play_permission_static.h>
#include <libcockatrice/rules/count_expr.h>
#include <libcockatrice/rules/script_support.h>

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
    {"bear", "Name:Test Bear\nManaCost:1\nTypes:Creature Bear\nPT:2/2\n"},
    {"bolt", "Name:Test Bolt\nManaCost:R\nTypes:Instant\nA:SP$ DealDamage | Cost$ R | ValidTgts$ Any | NumDmg$ 1\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"envy", "Name:Envy Totem\nManaCost:2\nTypes:Enchantment\n"
             "S:Mode$ CantBeCast | ValidCard$ Creature | Caster$ Opponent.withMoreCreaturesThanYou | Description$ Each opponent "
             "who controls more creatures than you can't cast creature spells.\n"},
    {"silence", "Name:Test Silence\nManaCost:2\nTypes:Enchantment\n"
                "S:Mode$ CantBeCast | ValidCard$ Card.nonCreature | Caster$ Player | NumLimitEachTurn$ 1 | Description$ Each "
                "player can't cast more than one noncreature spell each turn.\n"},
    {"dome", "Name:Quiet Dome\nManaCost:2\nTypes:Artifact\n"
             "S:Mode$ CantBeActivated | ValidCard$ Card | Activator$ Player.!Active | ValidSA$ Activated.!ManaAbility | "
             "Description$ Only the active player can activate abilities that aren't mana abilities.\n"},
    {"combatlock", "Name:Combat Lock\nManaCost:2\nTypes:Artifact\n"
                   "S:Mode$ CantBeActivated | ValidCard$ Card | Phases$ BeginCombat->EndCombat | ValidSA$ Activated.!ManaAbility | "
                   "Description$ During combat, players can't activate abilities that aren't mana abilities.\n"},
    {"rock", "Name:Test Rock\nManaCost:1\nTypes:Artifact\nA:AB$ Draw | Cost$ T | NumCards$ 1 | SpellDescription$ Draw a card.\n"
             "A:AB$ Mana | Cost$ T | Produced$ G | SpellDescription$ Add {G}.\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 4; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 3; ++i) {
        deck.addCard("Test Bolt", "main");
    }
    for (const char *name : {"Envy Totem", "Test Silence", "Quiet Dome", "Combat Lock", "Test Rock"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 6; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

/// Three players: P0 controls the static; P1 and P2 are opponents.
class CastFormsTest : public ::testing::Test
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
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    Server_Card *place(Server_Player *player, const QString &name, const char *fromZone, const char *toZone)
    {
        const QList<Server_Card *> cards = zone(player, fromZone)->getCards();
        for (int index = 0; index < cards.size(); ++index) {
            Server_Card *card = cards[index];
            if (card->getName() == name) {
                const QList<Server_Card *> before = zone(player, toZone)->getCards();
                CardToMove cm;
                cm.set_card_id(QString(fromZone) == ZoneNames::DECK ? index : card->getId());
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, zone(player, fromZone), {&cm}, zone(player, toZone), 0, 0),
                          Response::RespOk);
                for (Server_Card *c : zone(player, toZone)->getCards()) {
                    if (!before.contains(c)) {
                        return c;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString() << " in " << fromZone;
        return nullptr;
    }

    /// A manual move to the stack, as a client sends it (never refused; it records the cast).
    void castByHand(Server_Player *player, Server_Card *card)
    {
        GameCommand command;
        auto *move = command.MutableExtension(Command_MoveCard::ext);
        move->set_start_player_id(player->getPlayerId());
        move->set_start_zone(ZoneNames::HAND);
        move->set_target_player_id(player->getPlayerId());
        move->set_target_zone(ZoneNames::STACK);
        move->set_x(0);
        move->set_y(0);
        move->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        GameEventStorage ges;
        EXPECT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
        ges.sendToGame(game);
    }

    QString castRefusal(Server_Player *caster, Server_Card *spell, bool alreadyCounted = false)
    {
        return serverrules::castRestriction(game, server.library, caster->getPlayerId(), spell, ZoneNames::HAND,
                                            alreadyCounted);
    }

    QString activationRefusal(int activatorId, Server_Card *source, bool mana = false)
    {
        const rules::ScriptAbility draw =
            rules::ScriptAbility::parse(QStringLiteral("AB$ Draw | Cost$ T | NumCards$ 1"));
        return serverrules::activationRefusal(game, server.library, activatorId, source, mana ? nullptr : &draw, mana);
    }

    void setPhase(int phase)
    {
        GameCommand command;
        command.MutableExtension(Command_SetActivePhase::ext)->set_phase(phase);
        GameEventStorage ges;
        Server_Player *active = players[game->getActivePlayer()];
        ASSERT_EQ(active->processGameCommand(command, rc, ges), Response::RespOk);
    }
};

TEST_F(CastFormsTest, OpponentWithMoreCreaturesCannotCastCreaturesButOthersCan)
{
    startGame();
    ASSERT_NE(place(players[0], "Envy Totem", ZoneNames::DECK, ZoneNames::TABLE), nullptr);
    ASSERT_NE(place(players[0], "Test Bear", ZoneNames::DECK, ZoneNames::TABLE), nullptr);
    ASSERT_NE(place(players[1], "Test Bear", ZoneNames::DECK, ZoneNames::TABLE), nullptr);
    ASSERT_NE(place(players[1], "Test Bear", ZoneNames::DECK, ZoneNames::TABLE), nullptr);
    ASSERT_NE(place(players[2], "Test Bear", ZoneNames::DECK, ZoneNames::TABLE), nullptr);
    Server_Card *bear0 = place(players[0], "Test Bear", ZoneNames::DECK, ZoneNames::HAND);
    Server_Card *bear1 = place(players[1], "Test Bear", ZoneNames::DECK, ZoneNames::HAND);
    Server_Card *bear2 = place(players[2], "Test Bear", ZoneNames::DECK, ZoneNames::HAND);
    Server_Card *bolt1 = place(players[1], "Test Bolt", ZoneNames::DECK, ZoneNames::HAND);
    ASSERT_TRUE(bear0 && bear1 && bear2 && bolt1);
    // On the table: P0 has 1 creature, P1 has 2, P2 has 1.
    EXPECT_FALSE(castRefusal(players[1], bear1).isEmpty()) << "an opponent with more creatures than the controller";
    EXPECT_TRUE(castRefusal(players[2], bear2).isEmpty()) << "an opponent with as many creatures is not refused";
    EXPECT_TRUE(castRefusal(players[0], bear0).isEmpty()) << "the controller is not an opponent";
    EXPECT_TRUE(castRefusal(players[1], bolt1).isEmpty()) << "only creature spells are covered";
    // P2 draws ahead: refused only once it has strictly more.
    ASSERT_NE(place(players[2], "Test Bear", ZoneNames::DECK, ZoneNames::TABLE), nullptr);
    EXPECT_FALSE(castRefusal(players[2], bear2).isEmpty()) << "2 against 1 is more";
}

TEST_F(CastFormsTest, AutomationOffRefusesNothing)
{
    startGame(false);
    ASSERT_NE(place(players[0], "Envy Totem", ZoneNames::DECK, ZoneNames::TABLE), nullptr);
    ASSERT_NE(place(players[1], "Test Bear", ZoneNames::DECK, ZoneNames::TABLE), nullptr);
    Server_Card *bear1 = place(players[1], "Test Bear", ZoneNames::DECK, ZoneNames::HAND);
    ASSERT_NE(bear1, nullptr);
    EXPECT_TRUE(castRefusal(players[1], bear1).isEmpty());
}

TEST_F(CastFormsTest, NoncreatureCastLimitCountsOnlyMatchingSpellsOfThatPlayer)
{
    startGame();
    ASSERT_NE(place(players[0], "Test Silence", ZoneNames::DECK, ZoneNames::TABLE), nullptr);
    Server_Card *boltA = place(players[1], "Test Bolt", ZoneNames::DECK, ZoneNames::HAND);
    Server_Card *boltB = place(players[1], "Test Bolt", ZoneNames::DECK, ZoneNames::HAND);
    Server_Card *bear = place(players[1], "Test Bear", ZoneNames::DECK, ZoneNames::HAND);
    Server_Card *boltC = place(players[2], "Test Bolt", ZoneNames::DECK, ZoneNames::HAND);
    ASSERT_TRUE(boltA && boltB && bear && boltC);
    EXPECT_TRUE(castRefusal(players[1], boltA).isEmpty()) << "the first noncreature spell is fine";
    castByHand(players[1], boltA);
    EXPECT_TRUE(castRefusal(players[1], boltA, true).isEmpty()) << "the spell already counted is not its own second";
    EXPECT_FALSE(castRefusal(players[1], boltB).isEmpty()) << "a second noncreature spell";
    EXPECT_TRUE(castRefusal(players[1], bear).isEmpty()) << "a creature spell is not limited and did not use the limit";
    EXPECT_TRUE(castRefusal(players[2], boltC).isEmpty()) << "another player has cast nothing yet";
    // A creature spell does not count toward the limit.
    castByHand(players[2], place(players[2], "Test Bear", ZoneNames::DECK, ZoneNames::HAND));
    EXPECT_TRUE(castRefusal(players[2], boltC).isEmpty());
}

TEST_F(CastFormsTest, CastLimitPaymentIgnoresLaterCastsByOthers)
{
    startGame();
    ASSERT_NE(place(players[0], "Test Silence", ZoneNames::DECK, ZoneNames::TABLE), nullptr);
    Server_Card *boltA = place(players[1], "Test Bolt", ZoneNames::DECK, ZoneNames::HAND);
    Server_Card *boltB = place(players[1], "Test Bolt", ZoneNames::DECK, ZoneNames::HAND);
    Server_Card *response = place(players[2], "Test Bolt", ZoneNames::DECK, ZoneNames::HAND);
    ASSERT_TRUE(boltA && boltB && response);
    castByHand(players[1], boltA);
    castByHand(players[2], response); // a response before P1 pays
    EXPECT_TRUE(castRefusal(players[1], boltA, true).isEmpty()) << "P1's payment after P2's response";
    EXPECT_FALSE(castRefusal(players[1], boltB).isEmpty()) << "a second matching spell is still refused";
}

TEST_F(CastFormsTest, CastLimitPaymentIgnoresLaterNonMatchingCast)
{
    startGame();
    ASSERT_NE(place(players[0], "Test Silence", ZoneNames::DECK, ZoneNames::TABLE), nullptr);
    Server_Card *boltA = place(players[1], "Test Bolt", ZoneNames::DECK, ZoneNames::HAND);
    Server_Card *bear = place(players[1], "Test Bear", ZoneNames::DECK, ZoneNames::HAND);
    ASSERT_TRUE(boltA && bear);
    castByHand(players[1], boltA);
    castByHand(players[1], bear); // does not match ValidCard$, and is now the newest cast
    EXPECT_TRUE(castRefusal(players[1], boltA, true).isEmpty());
}

TEST_F(CastFormsTest, CastLimitPaymentWithNoRecordedCastsIsAccepted)
{
    startGame();
    ASSERT_NE(place(players[0], "Test Silence", ZoneNames::DECK, ZoneNames::TABLE), nullptr);
    Server_Card *boltA = place(players[1], "Test Bolt", ZoneNames::DECK, ZoneNames::HAND);
    ASSERT_NE(boltA, nullptr);
    EXPECT_TRUE(castRefusal(players[1], boltA, true).isEmpty()) << "nothing recorded this turn: no crash, no refusal";
}

TEST_F(CastFormsTest, OnlyTheActivePlayerMayActivateNonManaAbilities)
{
    startGame();
    ASSERT_NE(place(players[0], "Quiet Dome", ZoneNames::DECK, ZoneNames::TABLE), nullptr);
    Server_Card *rock = place(players[1], "Test Rock", ZoneNames::DECK, ZoneNames::TABLE);
    ASSERT_NE(rock, nullptr);
    const int active = game->getActivePlayer();
    for (int id = 0; id < 3; ++id) {
        if (id == active) {
            EXPECT_TRUE(activationRefusal(id, rock).isEmpty()) << "the active player";
        } else {
            EXPECT_FALSE(activationRefusal(id, rock).isEmpty()) << "player " << id << " is not the active player";
        }
        EXPECT_TRUE(activationRefusal(id, rock, true).isEmpty()) << "mana abilities are never covered (CR 605)";
    }
}

TEST_F(CastFormsTest, ActivationsAreRefusedOnlyDuringCombat)
{
    startGame();
    ASSERT_NE(place(players[0], "Combat Lock", ZoneNames::DECK, ZoneNames::TABLE), nullptr);
    Server_Card *rock = place(players[1], "Test Rock", ZoneNames::DECK, ZoneNames::TABLE);
    ASSERT_NE(rock, nullptr);
    for (int phase : {3, 9}) {
        setPhase(phase);
        for (int id = 0; id < 3; ++id) {
            EXPECT_TRUE(activationRefusal(id, rock).isEmpty()) << "main phase " << phase;
        }
    }
    setPhase(5);
    for (int id = 0; id < 3; ++id) {
        EXPECT_FALSE(activationRefusal(id, rock).isEmpty()) << "combat, player " << id;
        EXPECT_TRUE(activationRefusal(id, rock, true).isEmpty()) << "a mana ability in combat";
    }
}

} // namespace
