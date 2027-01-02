/** @file card_effects_event_test.cpp
 *  @brief Event_CardEffectsChanged: the until-end-of-turn summary and the granted keywords every client shows for a
 *         permanent follow the game, and match what a rejoining client gets. A face-down card's face stays hidden from
 *         everybody. Made-up cards.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_turn_service.h"
#include "movecard_test_fixture.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QMap>
#include <QPair>
#include <QString>
#include <QStringList>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_flip_card.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_card_effects_changed.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_zone.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

namespace
{

using movecard_test::LowestRng;

/// What a client shows for one card: the until-end-of-turn text and the granted keywords.
using Shown = QPair<QString, QStringList>;

/// Follows Event_CardEffectsChanged as a client does.
class FollowingUserInterface : public Server_AbstractUserInterface
{
public:
    FollowingUserInterface(Server *_server, const ServerInfo_User &_userInfo) : Server_AbstractUserInterface(_server)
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
            if (!event.HasExtension(Event_CardEffectsChanged::ext)) {
                continue;
            }
            ++events;
            for (const auto &card : event.GetExtension(Event_CardEffectsChanged::ext).cards()) {
                ++entries;
                raw += card.SerializeAsString();
                QStringList keywords;
                for (const std::string &keyword : card.granted_keywords()) {
                    keywords.append(QString::fromStdString(keyword));
                }
                shown[{card.player_id(), card.card_id()}] = {QString::fromStdString(card.eot_buffs()), keywords};
            }
        }
    }
    void sendProtocolItem(const RoomEvent &) override
    {
    }
    int events = 0;
    int entries = 0;
    std::string raw; ///< every entry as it was sent
    QMap<QPair<int, int>, Shown> shown;
};

using movecard_test::ScriptedServer;

const char *kScripts[][2] = {
    {"giant",
     "Name:Test Giant\nManaCost:G\nTypes:Instant\nA:SP$ Pump | ValidTgts$ Creature | NumAtt$ +3 | NumDef$ +3\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"wings", "Name:Test Wings\nManaCost:2 W\nTypes:Enchantment\n"
              "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddKeyword$ Flying\n"},
    // Grants itself a keyword only while its face is up.
    {"secret", "Name:Test Secret\nManaCost:3 U\nTypes:Creature Spirit\nPT:3/3\nK:Morph:U\n"
               "S:Mode$ Continuous | Affected$ Card.Self | AddKeyword$ Shroud\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

class CardEffectsEventTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    FollowingUserInterface *uis[3] = {}; ///< the permanents' controller, an opponent, a spectator
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};
    ResponseContainer rc{0};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
        }
        for (int i = 0; i < 3; ++i) {
            users[i].set_name(std::string(1, char('A' + i)));
            users[i].set_user_level(ServerInfo_User::IsRegistered);
            uis[i] = new FollowingUserInterface(&server, users[i]);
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
                          .spectatorsAllowed = true,
                          .spectatorsNeedPassword = false,
                          .spectatorsCanTalk = false,
                          .spectatorsSeeEverything = false,
                          .startingLifeTotal = 40,
                          .shareDecklistsOnLoad = false,
                          .shufflePlayers = false,
                          .commanderRules = false,
                          .automateCardEffects = true};
        game = new Server_Game(config, &room);
        game->addPlayer(uis[0], rc, GameRoleInfo{}, false);
        game->addPlayer(uis[1], rc, GameRoleInfo{}, false);
        game->addPlayer(uis[2], rc, GameRoleInfo{.isJudge = false, .isSpectator = true}, false);
        const auto all = game->getPlayers();
        for (int i = 0; i < 2; ++i) {
            players[i] = qobject_cast<Server_Player *>(all.value(i));
            ASSERT_NE(players[i], nullptr);
            DeckList deck;
            for (const char *name : {"Test Giant", "Test Bear", "Test Bear", "Test Wings", "Test Secret"}) {
                deck.addCard(name, "main");
            }
            for (int n = 0; n < 20; ++n) {
                deck.addCard("Forest", "main");
            }
            Command_DeckSelect cmd;
            cmd.set_deck(deck.writeToString_Native().toStdString());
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

    /// Runs a client's command and delivers its events to every client.
    void send(Server_Player *player, const GameCommand &command)
    {
        GameEventStorage ges;
        ASSERT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
        ges.sendToGame(game);
    }

    void moveByCommand(Server_Player *player, Server_Card *card, const char *to)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(card->getZone()->getName().toStdString());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(to);
        cmd->set_x(0);
        cmd->set_y(0);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        send(player, command);
    }

    /// Takes the card called @p name from the hand or library to @p to; the last step is a client's move.
    Server_Card *put(Server_Player *player, const char *name, const char *to)
    {
        Server_CardZone *hand = zone(player, ZoneNames::HAND);
        Server_Card *found = nullptr;
        for (Server_Card *card : hand->getCards()) {
            found = card->getName() == QLatin1String(name) ? card : found;
        }
        const QList<Server_Card *> library = zone(player, ZoneNames::DECK)->getCards();
        for (int i = 0; i < library.size() && !found; ++i) {
            if (library[i]->getName() == QLatin1String(name)) {
                CardToMove move;
                move.set_card_id(i);
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, zone(player, ZoneNames::DECK), {&move}, hand, 0, 0), Response::RespOk);
                found = library[i];
            }
        }
        if (!found) {
            ADD_FAILURE() << "no " << name;
            return nullptr;
        }
        moveByCommand(player, found, to);
        EXPECT_EQ(found->getZone(), zone(player, to));
        return found;
    }

    void pump(Server_Player *caster, Server_Card *target)
    {
        Server_Card *spell = put(caster, "Test Giant", ZoneNames::STACK);
        ASSERT_NE(spell, nullptr);
        GameCommand aim;
        auto *arrow = aim.MutableExtension(Command_CreateArrow::ext);
        arrow->set_start_player_id(caster->getPlayerId());
        arrow->set_start_zone(ZoneNames::STACK);
        arrow->set_start_card_id(spell->getId());
        arrow->set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        arrow->set_target_zone(ZoneNames::TABLE);
        arrow->set_target_card_id(target->getId());
        send(caster, aim);
        GameCommand resolve;
        resolve.MutableExtension(Command_ResolveCard::ext)->set_card_id(spell->getId());
        send(caster, resolve);
    }

    void turnFace(Server_Card *card, bool down)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_FlipCard::ext);
        cmd->set_zone(ZoneNames::TABLE);
        cmd->set_card_id(card->getId());
        cmd->set_face_down(down);
        send(players[0], command);
    }

    void forgetCounts()
    {
        for (auto *ui : uis) {
            ui->events = 0;
            ui->entries = 0;
            ui->raw.clear();
        }
    }

    /// What client @p viewer shows for @p card after the events so far.
    Shown shownBy(int viewer, const Server_Card *card) const
    {
        return uis[viewer]->shown.value({card->getZone()->getPlayer()->getPlayerId(), card->getId()});
    }

    void expectAllShow(const Server_Card *card, const QString &eotBuffs, const QStringList &keywords)
    {
        for (int viewer = 0; viewer < 3; ++viewer) {
            EXPECT_EQ(shownBy(viewer, card), Shown(eotBuffs, keywords)) << "viewer " << viewer;
        }
    }

    /// Every client that followed the events shows for each permanent what it would get if it rejoined now.
    void expectSameAsRejoining()
    {
        for (int viewer = 0; viewer < 3; ++viewer) {
            for (Server_Player *owner : players) {
                ServerInfo_Zone info;
                zone(owner, ZoneNames::TABLE)->getInfo(&info, viewer < 2 ? players[viewer] : nullptr, false);
                for (const ServerInfo_Card &card : info.card_list()) {
                    QStringList keywords;
                    for (const std::string &keyword : card.granted_keywords()) {
                        keywords.append(QString::fromStdString(keyword));
                    }
                    EXPECT_EQ(uis[viewer]->shown.value({owner->getPlayerId(), card.id()}),
                              Shown(QString::fromStdString(card.eot_buffs()), keywords))
                        << "viewer " << viewer << ", card " << card.id() << " of player " << owner->getPlayerId();
                }
            }
        }
    }
};

TEST_F(CardEffectsEventTest, APumpIsShownToEverybodyUntilTheTurnEnds)
{
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    forgetCounts();
    pump(players[1], bear);
    expectAllShow(bear, "+3/+3", {});
    expectSameAsRejoining();
    for (auto *ui : uis) {
        EXPECT_EQ(ui->entries, 1);
    }

    game->turn().setActivePlayer(1);
    expectAllShow(bear, QString(), {});
    expectSameAsRejoining();
}

TEST_F(CardEffectsEventTest, AGrantedKeywordComesAndGoesWithItsSource)
{
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *theirs = put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(theirs, nullptr);
    Server_Card *wings = put(players[0], "Test Wings", ZoneNames::TABLE);
    ASSERT_NE(wings, nullptr);
    expectAllShow(bear, QString(), {"Flying"});
    expectAllShow(theirs, QString(), {});
    expectSameAsRejoining();

    moveByCommand(players[0], wings, ZoneNames::GRAVE);
    expectAllShow(bear, QString(), {});
    expectSameAsRejoining();
}

TEST_F(CardEffectsEventTest, ACardThatComesBackStartsWithoutEffects)
{
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *wings = put(players[0], "Test Wings", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(wings, nullptr);
    moveByCommand(players[0], bear, ZoneNames::GRAVE);
    moveByCommand(players[0], wings, ZoneNames::GRAVE);
    for (auto *ui : uis) {
        ui->shown.clear(); // what a client does as the cards leave the battlefield
    }
    forgetCounts();
    moveByCommand(players[0], bear, ZoneNames::TABLE);
    // Its one entry is its mana summary; it has no effects.
    for (auto *ui : uis) {
        EXPECT_EQ(ui->entries, 1);
    }
    expectAllShow(bear, QString(), {});
    expectSameAsRejoining();
    // With the source back it is told again, although it was told the same before it left.
    moveByCommand(players[0], wings, ZoneNames::TABLE);
    expectAllShow(bear, QString(), {"Flying"});
    expectSameAsRejoining();
}

TEST_F(CardEffectsEventTest, NothingIsSentWhileNothingChanges)
{
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    put(players[0], "Test Wings", ZoneNames::TABLE);
    pump(players[0], bear);
    forgetCounts();
    GameCommand command;
    auto *cmd = command.MutableExtension(Command_SetCardAttr::ext);
    cmd->set_zone(ZoneNames::TABLE);
    cmd->set_card_id(bear->getId());
    cmd->set_attribute(AttrTapped);
    cmd->set_attr_value("1");
    send(players[0], command);
    ASSERT_TRUE(bear->getTapped());
    for (auto *ui : uis) {
        EXPECT_EQ(ui->events, 0);
    }
    // A permanent without effects is told only its own mana summary, and nothing else is told again.
    put(players[1], "Test Bear", ZoneNames::TABLE);
    for (auto *ui : uis) {
        EXPECT_EQ(ui->entries, 1);
    }
    expectAllShow(bear, "+3/+3", {"Flying"});
}

TEST_F(CardEffectsEventTest, UndoShowsWhatWasThereBefore)
{
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    put(players[0], "Test Wings", ZoneNames::TABLE);
    pump(players[0], bear);
    expectAllShow(bear, "+3/+3", {"Flying"});
    GameCommand undo;
    undo.MutableExtension(Command_UndoResolve::ext);
    send(players[0], undo);
    expectAllShow(bear, QString(), {"Flying"});
    expectSameAsRejoining();
}

TEST_F(CardEffectsEventTest, AFaceDownCardNeverShowsItsHiddenFace)
{
    Server_Card *secret = put(players[0], "Test Secret", ZoneNames::TABLE);
    ASSERT_NE(secret, nullptr);
    expectAllShow(secret, QString(), {"Shroud"});
    turnFace(secret, true);
    ASSERT_TRUE(secret->getFaceDown());
    // Its controller, who may look at it, is told no more than the others.
    expectAllShow(secret, QString(), {});
    expectSameAsRejoining();

    forgetCounts();
    pump(players[1], secret);
    expectAllShow(secret, "+3/+3", {});
    expectSameAsRejoining();
    EXPECT_FALSE(uis[0]->raw.empty());
    for (auto *ui : uis) {
        EXPECT_EQ(ui->raw, uis[0]->raw);
        EXPECT_EQ(ui->raw.find("Shroud"), std::string::npos);
        EXPECT_EQ(ui->raw.find("Secret"), std::string::npos);
    }

    turnFace(secret, false);
    expectAllShow(secret, "+3/+3", {"Shroud"});
    expectSameAsRejoining();
}

} // namespace
