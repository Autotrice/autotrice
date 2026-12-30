/** @file t8_831_damagedone_odd_bodies_test.cpp
 *  @brief t8-831: "if damage would be dealt to this, sacrifice that many permanents instead" (Dralnu, Lich Lord)
 *         runs as a damage replacement body; the damaged creature takes no damage. Made-up scripts only.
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
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deal_combat_damage.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effects/effect_static.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/rules/script_support.h>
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

const char *kLich =
    "Name:Test Lich\nManaCost:1\nTypes:Creature Zombie\nPT:3/3\n"
    "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ Card.Self | ReplaceWith$ Sac | Description$ x\n"
    "SVar:Sac:DB$ Sacrifice | Defined$ You | SacValid$ Permanent | Amount$ X\n"
    "SVar:X:ReplaceCount$DamageAmount\n";

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"bolt", "Name:Test Bolt\nManaCost:R\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Any | NumDmg$ 3\n"},
    {"lich", kLich},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Test Bear", "main");
        deck.addCard("Test Bolt", "main");
        deck.addCard("Test Lich", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T8831SacTest : public ::testing::Test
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

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    static int life(Server_Player *player)
    {
        return player->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
    }

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, Server_ArrowTarget *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        if (const auto *card = dynamic_cast<Server_Card *>(target)) {
            cmd.set_target_player_id(card->getZone()->getPlayer()->getPlayerId());
            cmd.set_target_zone(card->getZone()->getName().toStdString());
            cmd.set_target_card_id(card->getId());
        } else {
            cmd.set_target_player_id(dynamic_cast<Server_Player *>(target)->getPlayerId());
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    /// Casts a Test Bolt from @p caster at @p target and resolves it.
    Response::ResponseCode bolt(Server_Player *caster, Server_ArrowTarget *target, GameEventStorage &ges)
    {
        Server_Card *spell = put(caster, "Test Bolt", ZoneNames::STACK);
        EXPECT_EQ(arrow(caster, spell, target), Response::RespOk);
        return resolve(caster, spell, ges);
    }

    static QString noticeText(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                return QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
            }
        }
        return {};
    }
};

} // namespace

TEST_F(T8831SacTest, DamageToTheHolderSacrificesThatManyPermanentsInstead)
{
    startGame();
    Server_Card *lich = put(players[0], "Test Lich");
    Server_Card *bear = put(players[0], "Test Bear");
    ASSERT_NE(lich, nullptr);
    ASSERT_NE(bear, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(bolt(players[1], lich, ges), Response::RespOk) << noticeText(ges).toStdString();
    // Three damage, two permanents: both are sacrificed (nothing to choose), and no damage was dealt to the Lich.
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 0);
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 2);
}

TEST_F(T8831SacTest, UndoPutsTheSacrificedPermanentsBack)
{
    startGame();
    Server_Card *lich = put(players[0], "Test Lich");
    put(players[0], "Test Bear");
    GameEventStorage ges;
    ASSERT_EQ(bolt(players[1], lich, ges), Response::RespOk) << noticeText(ges).toStdString();
    ASSERT_EQ(undoResolve(players[1], ges), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 2);
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 0);
}

TEST_F(T8831SacTest, MorePermanentsThanDamageNeverPreventsTheDamageWhileSacrificingNothing)
{
    startGame();
    Server_Card *lich = put(players[0], "Test Lich");
    put(players[0], "Test Bear");
    put(players[0], "Test Bear");
    put(players[0], "Test Bear");
    GameEventStorage ges;
    bolt(players[1], lich, ges);
    const int sacrificed = zone(players[0], ZoneNames::GRAVE)->getCards().size();
    const bool lichSurvives = zone(players[0], ZoneNames::TABLE)->getCards().contains(lich);
    // Either the controller is asked to pick three (nothing moved yet, the Lich still there) or the resolve is left
    // to the players with the damage dealt; never "no damage and nothing sacrificed" with the spell resolved.
    EXPECT_TRUE(sacrificed == 3 || !lichSurvives || zone(players[1], ZoneNames::STACK)->getCards().size() > 0)
        << noticeText(ges).toStdString();
}
