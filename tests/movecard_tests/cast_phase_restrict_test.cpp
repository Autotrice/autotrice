/** @file cast_phase_restrict_test.cpp
 *  @brief CAST-RESTRICT: CantBeCast, CantBeActivated and CastWithFlash statics.
 *         Made-up cards in Forge syntax.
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
    {"silence", "Name:Combat Silence\nManaCost:2\nTypes:Enchantment\n"
                "S:Mode$ CantBeCast | ValidCard$ Card | Caster$ Opponent | Phases$ BeginCombat->EndCombat | "
                "Description$ Your opponents can't cast spells during combat.\n"},
    {"arbiter", "Name:Attack Arbiter\nManaCost:2\nTypes:Enchantment\n"
                "S:Mode$ CantBeCast | ValidCard$ Card | Caster$ Opponent.attackedWithCreaturesThisTurn | Description$ "
                "Each opponent who attacked with a creature this turn can't cast spells.\n"},
    {"teferi", "Name:Sorcery Lock\nManaCost:2\nTypes:Enchantment\n"
               "S:Mode$ CantBeCast | ValidCard$ Card | OnlySorcerySpeed$ True | Caster$ Opponent | Description$ Each "
               "opponent can cast spells only any time they could cast a sorcery.\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Bear", "Test Bear", "Combat Silence", "Sorcery Lock", "Attack Arbiter"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 8; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class CastPhaseTest : public ::testing::Test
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

    void startGame(bool automate = true)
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
                          .automateCardEffects = automate};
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

    /// Moves the first card called @p name between zones outside any command (not a play); returns the moved card.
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

    /// A manual Command_MoveCard through the command path, as a client sends it.
    Response::ResponseCode play(Server_Player *player, const char *fromZone, Server_Card *card, const char *toZone = "table")
    {
        GameCommand command;
        auto *move = command.MutableExtension(Command_MoveCard::ext);
        move->set_start_player_id(player->getPlayerId());
        move->set_start_zone(fromZone);
        move->set_target_player_id(player->getPlayerId());
        move->set_target_zone(toZone);
        move->set_x(0);
        move->set_y(0);
        move->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        GameEventStorage ges;
        const auto response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode nextTurn(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_NextTurn::ext);
        GameEventStorage ges;
        const auto response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    int landsPlayed(int playerId)
    {
        return game->getTurnHistory()->landPlays.value(playerId, 0);
    }

    QList<serverrules::PlayPermission> permissions(int playerId)
    {
        return serverrules::playPermissionsOf(game, server.library, playerId);
    }

    Server_Player *activePlayer()
    {
        return players[game->getActivePlayer()];
    }
};

int castNotices(const QuietUserInterface *ui)
{
    return int(ui->notices.count(Event_GameLogNotice::CAST_RESTRICTED));
}

QStringList reasonsOf(const char *line)
{
    rules::CardFace face;
    return rules::checkStaticLine(face, rules::ScriptAbility::parse(QString::fromLatin1(line).mid(2)));
}

} // namespace

TEST(CastPhaseParser, ReadsCombatWindowAndSorcerySpeedOnly)
{
    EXPECT_TRUE(reasonsOf("S:Mode$ CantBeCast | ValidCard$ Card | Phases$ BeginCombat->EndCombat").isEmpty());
    EXPECT_TRUE(reasonsOf("S:Mode$ CantBeCast | ValidCard$ Card | Caster$ Opponent | Phases$ BeginCombat->EndCombat").isEmpty());
    EXPECT_TRUE(reasonsOf("S:Mode$ CantBeCast | ValidCard$ Card | OnlySorcerySpeed$ True | Caster$ Opponent").isEmpty());
    EXPECT_FALSE(reasonsOf("S:Mode$ CantBeCast | ValidCard$ Card | Phases$ Upkeep->Draw").isEmpty());
    EXPECT_FALSE(reasonsOf("S:Mode$ CantBeCast | ValidCard$ Card | OnlySorcerySpeed$ False").isEmpty());
    // W23-1: the combat window is read for activations too (CR 602.5); a combined mode line stays with the combat reader.
    EXPECT_TRUE(reasonsOf("S:Mode$ CantBeActivated | ValidCard$ Card | Phases$ BeginCombat->EndCombat").isEmpty());
    EXPECT_FALSE(reasonsOf("S:Mode$ CantBeActivated | ValidCard$ Card | Phases$ Upkeep->Draw").isEmpty());
    EXPECT_FALSE(reasonsOf("S:Mode$ CantAttack,CantBeActivated | ValidCard$ Card | Phases$ BeginCombat->EndCombat").isEmpty());
}

namespace
{
void setPhaseOf(Server_Player *player, ResponseContainer &rc, int phase)
{
    GameCommand command;
    command.MutableExtension(Command_SetActivePhase::ext)->set_phase(phase);
    GameEventStorage ges;
    ASSERT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
}
} // namespace

TEST_F(CastPhaseTest, CombatWindowRefusesTheOpponentsCastOnlyDuringCombat)
{
    startGame();
    Server_Player *p = activePlayer();
    Server_Player *opp = players[1 - p->getPlayerId()];
    ASSERT_NE(place(p, "Combat Silence", ZoneNames::DECK, ZoneNames::TABLE), nullptr);
    Server_Card *spell = place(opp, "Test Bear", ZoneNames::DECK, ZoneNames::HAND);
    ASSERT_NE(spell, nullptr);
    setPhaseOf(p, rc, 3);
    EXPECT_EQ(play(opp, ZoneNames::HAND, spell, ZoneNames::STACK), Response::RespOk);
    EXPECT_EQ(castNotices(uis[opp->getPlayerId()]), 0);
    ASSERT_EQ(play(opp, ZoneNames::STACK, spell, ZoneNames::HAND), Response::RespOk);
    setPhaseOf(p, rc, 5);
    EXPECT_EQ(play(opp, ZoneNames::HAND, spell, ZoneNames::STACK), Response::RespOk); // manual play never refused
    EXPECT_EQ(castNotices(uis[opp->getPlayerId()]), 1);
}

TEST_F(CastPhaseTest, SorcerySpeedOnlyAdvisesOutsideTheCastersMainPhase)
{
    startGame();
    Server_Player *p = activePlayer();
    Server_Player *opp = players[1 - p->getPlayerId()];
    ASSERT_NE(place(p, "Sorcery Lock", ZoneNames::DECK, ZoneNames::TABLE), nullptr);
    Server_Card *mine = place(p, "Test Bear", ZoneNames::DECK, ZoneNames::HAND);
    Server_Card *theirs = place(opp, "Test Bear", ZoneNames::DECK, ZoneNames::HAND);
    ASSERT_NE(mine, nullptr);
    ASSERT_NE(theirs, nullptr);
    setPhaseOf(p, rc, 3);
    // The controller is unaffected (Caster$ Opponent); the opponent may not cast on the controller's turn even in main.
    EXPECT_EQ(play(p, ZoneNames::HAND, mine, ZoneNames::STACK), Response::RespOk);
    EXPECT_EQ(castNotices(uis[p->getPlayerId()]), 0);
    EXPECT_EQ(play(opp, ZoneNames::HAND, theirs, ZoneNames::STACK), Response::RespOk);
    EXPECT_EQ(castNotices(uis[opp->getPlayerId()]), 1);
}

TEST_F(CastPhaseTest, AttackedWithCreaturesRefusesOnlyACasterWhoAttackedThisTurn)
{
    startGame();
    Server_Player *p = activePlayer();
    Server_Player *opp = players[1 - p->getPlayerId()];
    ASSERT_NE(place(p, "Attack Arbiter", ZoneNames::DECK, ZoneNames::TABLE), nullptr);
    Server_Card *spell = place(opp, "Test Bear", ZoneNames::DECK, ZoneNames::HAND);
    ASSERT_NE(spell, nullptr);
    setPhaseOf(p, rc, 3);
    // No attack on record: the cast is fine.
    EXPECT_EQ(play(opp, ZoneNames::HAND, spell, ZoneNames::STACK), Response::RespOk);
    EXPECT_EQ(castNotices(uis[opp->getPlayerId()]), 0);
    ASSERT_EQ(play(opp, ZoneNames::STACK, spell, ZoneNames::HAND), Response::RespOk);
    // The opponent declared an attack on the controller this turn.
    game->noteAttackedPlayer({spell->getSerial(), 0}, p->getPlayerId(), true, opp->getPlayerId());
    EXPECT_EQ(play(opp, ZoneNames::HAND, spell, ZoneNames::STACK), Response::RespOk);
    EXPECT_EQ(castNotices(uis[opp->getPlayerId()]), 1);
    // The controller (Caster$ Opponent) is never restricted, even after attacking.
    ASSERT_EQ(play(opp, ZoneNames::STACK, spell, ZoneNames::HAND), Response::RespOk);
    Server_Card *mine = place(p, "Test Bear", ZoneNames::DECK, ZoneNames::HAND);
    ASSERT_NE(mine, nullptr);
    const int before = castNotices(uis[p->getPlayerId()]); // the opponent's refusal is broadcast to every player
    game->noteAttackedPlayer({mine->getSerial(), 0}, opp->getPlayerId(), true, p->getPlayerId());
    EXPECT_EQ(play(p, ZoneNames::HAND, mine, ZoneNames::STACK), Response::RespOk);
    EXPECT_EQ(castNotices(uis[p->getPlayerId()]), before);
}
