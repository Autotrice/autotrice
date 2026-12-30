/** @file cast_caster_qualifier_test.cpp
 *  @brief CAST-RESTRICT: Caster$ player-word qualifiers on CantBeCast.
 *         Made-up cards in Forge syntax.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_cast_restrictions.h"
#include "game/server_combat.h"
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
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_draw_cards.pb.h>
#include <libcockatrice/protocol/pb/command_flip_card.pb.h>
#include <libcockatrice/protocol/pb/command_inc_counter.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_set_phase_stops.pb.h>
#include <libcockatrice/protocol/pb/command_undo_draw.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_play_state.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_playerproperties.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/cast_restriction.h>
#include <libcockatrice/rules/count_expr.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/play_permission_static.h>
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
    {"bear", "Name:Test Bear\nManaCost:1\nTypes:Creature Bear\nPT:2/2\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"hush",
     "Name:Active Hush\nManaCost:2\nTypes:Enchantment\n"
     "S:Mode$ CantBeCast | ValidCard$ Card | Caster$ Player.!Active | Description$ Only the active player casts.\n"},
    {"flashwalker",
     "Name:Off-Turn Walker\nManaCost:3\nTypes:Planeswalker Test\nLoyalty:3\n"
     "S:Mode$ CastWithFlash | ValidCard$ Card.Self | ValidSA$ Activated.Loyalty | Caster$ Player.!Active | "
     "Description$ Flash loyalty off-turn.\n"},
    {"omen", "Name:Test Omen\nManaCost:1 R\nTypes:Enchantment Aura\nK:Enchant:Creature\n"
             "S:Mode$ CantBeCast | ValidCard$ Creature | Caster$ Player.EnchantedController | Description$ x\n"},
    {"curse", "Name:Test Curse\nManaCost:1 W\nTypes:Enchantment Aura\nK:Enchant:Player\n"
              "S:Mode$ CantBeCast | ValidCard$ Card | Caster$ Player.EnchantedBy | Description$ x\n"},
    {"dragon", "Name:Test Dragon\nManaCost:2 R\nTypes:Creature Dragon\nPT:2/2\n"
               "S:Mode$ CantBeCast | ValidCard$ Card | Caster$ Player.attackedBySourceThisCombat | Description$ x\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 8; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (const char *name : {"Active Hush", "Off-Turn Walker", "Test Omen", "Test Curse", "Test Dragon"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 8; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

QStringList reasonsOf(const char *line)
{
    rules::CardFace face;
    return rules::checkStaticLine(face, rules::ScriptAbility::parse(QString::fromLatin1(line).mid(2)));
}

TEST(CasterQualifierParser, ReadsPlayerWordQualifiersAndRefusesComplexOnes)
{
    using rules::CastRestrictionStatic;
    using F = CastRestrictionStatic::ActiveFilter;
    EXPECT_TRUE(reasonsOf("S:Mode$ CantBeCast | ValidCard$ Card | Caster$ Player.Active").isEmpty());
    EXPECT_TRUE(reasonsOf("S:Mode$ CantBeCast | ValidCard$ Card | Caster$ Player.!Active").isEmpty());
    EXPECT_TRUE(reasonsOf("S:Mode$ CantBeCast | ValidCard$ Card | Caster$ You.!Active").isEmpty());
    EXPECT_TRUE(reasonsOf("S:Mode$ CantBeCast | ValidCard$ Card | Caster$ Player.Opponent").isEmpty());
    EXPECT_TRUE(reasonsOf("S:Mode$ CantBeCast | ValidCard$ Card | Caster$ Player.Other").isEmpty());
    EXPECT_TRUE(reasonsOf("S:Mode$ CantBeCast | ValidCard$ Card | Caster$ Player.EnchantedBy").isEmpty());
    EXPECT_FALSE(reasonsOf("S:Mode$ CantBeCast | ValidCard$ Card | Caster$ Player.IsRemembered").isEmpty());
    // I1: read now (the server checks the caster's declared attacks this turn); not for activations or Player.
    EXPECT_TRUE(
        reasonsOf("S:Mode$ CantBeCast | ValidCard$ Card | Caster$ You.attackedWithCreaturesThisTurn").isEmpty());
    // W23-1: read now (the server compares the caster's creatures with the controller's).
    EXPECT_TRUE(reasonsOf("S:Mode$ CantBeCast | ValidCard$ Card | Caster$ Opponent.withMoreCreaturesThanYou").isEmpty());
    EXPECT_FALSE(reasonsOf("S:Mode$ CantBeCast | ValidCard$ Card | Caster$ You.withMoreCreaturesThanYou").isEmpty());
    EXPECT_FALSE(reasonsOf("S:Mode$ CantBeCast | ValidCard$ Card | Caster$ Player.Active.Active").isEmpty());
    // W23-1: the active filter is read for activations too, and since #3031 the enchanted player; other qualifiers stay
    // manual.
    EXPECT_TRUE(reasonsOf("S:Mode$ CantBeActivated | AffectedZone$ Battlefield | Activator$ Player.Active").isEmpty());
    EXPECT_TRUE(
        reasonsOf("S:Mode$ CantBeActivated | AffectedZone$ Battlefield | Activator$ Player.EnchantedBy").isEmpty());
    EXPECT_FALSE(
        reasonsOf("S:Mode$ CantBeActivated | AffectedZone$ Battlefield | Activator$ Player.EnchantedController")
            .isEmpty());

    auto parse = [](const char *line) {
        return CastRestrictionStatic::parse(rules::ScriptAbility::parse(QString::fromLatin1(line).mid(2)));
    };
    const auto youNotActive = parse("S:Mode$ CantBeCast | ValidCard$ Card | Caster$ You.!Active");
    EXPECT_EQ(youNotActive.activeFilter, F::NotActive);
    EXPECT_TRUE(youNotActive.affectsCaster(true, false));
    EXPECT_FALSE(youNotActive.affectsCaster(true, true));
    EXPECT_FALSE(youNotActive.affectsCaster(false, false));
    const auto playerActive = parse("S:Mode$ CantBeCast | ValidCard$ Card | Caster$ Player.Active");
    EXPECT_TRUE(playerActive.affectsCaster(false, true));
    EXPECT_FALSE(playerActive.affectsCaster(true, false));
    const auto playerOpponent = parse("S:Mode$ CantBeCast | ValidCard$ Card | Caster$ Player.Opponent");
    EXPECT_TRUE(playerOpponent.affectsCaster(false, true));
    EXPECT_FALSE(playerOpponent.affectsCaster(true, true));
}

class CasterQualifierTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};
    ResponseContainer rc{0};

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

    /// Attaches @p card to @p host with a client's Command_AttachCard.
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

    QString refusal(Server_Player *caster, Server_Card *spell)
    {
        return serverrules::castRestriction(game, server.library, caster->getPlayerId(), spell, ZoneNames::HAND, false);
    }
};

TEST_F(CasterQualifierTest, NotActiveQualifierRefusesOnlyTheNonActivePlayer)
{
    startGame();
    const int activeId = game->getActivePlayer();
    Server_Player *active = players[activeId];
    Server_Player *other = players[1 - activeId];
    // The hush is controlled by the active player: it still binds the non-active caster, and never the active one.
    ASSERT_NE(place(active, "Active Hush", ZoneNames::DECK, ZoneNames::TABLE), nullptr);
    Server_Card *activeBear = place(active, "Test Bear", ZoneNames::DECK, ZoneNames::HAND);
    Server_Card *otherBear = place(other, "Test Bear", ZoneNames::DECK, ZoneNames::HAND);
    ASSERT_NE(activeBear, nullptr);
    ASSERT_NE(otherBear, nullptr);
    EXPECT_TRUE(refusal(active, activeBear).isEmpty());
    EXPECT_FALSE(refusal(other, otherBear).isEmpty());
}

TEST_F(CasterQualifierTest, ActivationFlashRespectsNotActiveCaster)
{
    startGame();
    const int activeId = game->getActivePlayer();
    Server_Player *active = players[activeId];
    Server_Player *other = players[1 - activeId];
    Server_Card *walker = place(active, "Off-Turn Walker", ZoneNames::DECK, ZoneNames::TABLE);
    ASSERT_NE(walker, nullptr);
    EXPECT_TRUE(serverrules::activationHasFlash(game, server.library, other->getPlayerId(), walker));
    EXPECT_FALSE(serverrules::activationHasFlash(game, server.library, active->getPlayerId(), walker));
}

TEST_F(CasterQualifierTest, EnchantedControllerSuffixBindsTheHostsController)
{
    startGame();
    Server_Player *hostController = players[0];
    Server_Player *other = players[1];
    Server_Card *omen = place(hostController, "Test Omen", ZoneNames::DECK, ZoneNames::TABLE);
    Server_Card *host = place(hostController, "Test Bear", ZoneNames::DECK, ZoneNames::TABLE);
    ASSERT_NE(omen, nullptr);
    ASSERT_NE(host, nullptr);
    ASSERT_EQ(attach(hostController, omen, host), Response::RespOk);
    Server_Card *ownSpell = place(hostController, "Test Bear", ZoneNames::DECK, ZoneNames::HAND);
    Server_Card *otherSpell = place(other, "Test Bear", ZoneNames::DECK, ZoneNames::HAND);
    ASSERT_NE(ownSpell, nullptr);
    ASSERT_NE(otherSpell, nullptr);
    EXPECT_FALSE(refusal(hostController, ownSpell).isEmpty()); // controls the enchanted creature
    EXPECT_TRUE(refusal(other, otherSpell).isEmpty());
}

TEST_F(CasterQualifierTest, EnchantedBySuffixBindsTheEnchantedPlayer)
{
    startGame();
    Server_Player *auraController = players[0];
    Server_Player *enchanted = players[1];
    Server_Card *curse = place(auraController, "Test Curse", ZoneNames::DECK, ZoneNames::TABLE);
    ASSERT_NE(curse, nullptr);
    curse->setEnchantedPlayerId(enchanted->getPlayerId());
    Server_Card *auraSpell = place(auraController, "Test Bear", ZoneNames::DECK, ZoneNames::HAND);
    Server_Card *enchantedSpell = place(enchanted, "Test Bear", ZoneNames::DECK, ZoneNames::HAND);
    ASSERT_NE(auraSpell, nullptr);
    ASSERT_NE(enchantedSpell, nullptr);
    EXPECT_TRUE(refusal(auraController, auraSpell).isEmpty());
    EXPECT_FALSE(refusal(enchanted, enchantedSpell).isEmpty());
}

TEST_F(CasterQualifierTest, AttackedBySourceSuffixBindsTheDefender)
{
    startGame();
    Server_Player *attacker = players[0];
    Server_Player *defender = players[1];
    Server_Card *dragon = place(attacker, "Test Dragon", ZoneNames::DECK, ZoneNames::TABLE);
    ASSERT_NE(dragon, nullptr);
    Server_Card *attackerSpell = place(attacker, "Test Bear", ZoneNames::DECK, ZoneNames::HAND);
    Server_Card *defenderSpell = place(defender, "Test Bear", ZoneNames::DECK, ZoneNames::HAND);
    ASSERT_NE(attackerSpell, nullptr);
    ASSERT_NE(defenderSpell, nullptr);
    CombatAttack attack;
    attack.attackerPlayerId = attacker->getPlayerId();
    attack.attackerCardId = dragon->getId();
    attack.defenderPlayerId = defender->getPlayerId();
    game->getCombat().setAttack(attack);
    EXPECT_TRUE(refusal(attacker, attackerSpell).isEmpty());
    EXPECT_FALSE(refusal(defender, defenderSpell).isEmpty());
}

} // namespace
