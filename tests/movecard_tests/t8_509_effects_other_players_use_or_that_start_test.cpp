/** @file t8_509_effects_other_players_use_or_that_start_test.cpp
 *  @brief T8-509: "during that player's next turn" effects (RepeatEach NextTurnForEachPlayer)
 *         Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_cast_restrictions.h"
#include "game/server_effect_statics.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QSet>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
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

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"decree", "Name:Test Decree\nManaCost:1 W\nTypes:Sorcery\n"
               "A:SP$ RepeatEach | RepeatPlayers$ Player.Opponent | NextTurnForEachPlayer$ True | RepeatSubAbility$ "
               "DBEffect | SpellDescription$ Each opponent can't cast instants or sorceries during their next turn.\n"
               "SVar:DBEffect:DB$ Effect | StaticAbilities$ STCantBeCast | EffectOwner$ Remembered\n"
               "SVar:STCantBeCast:Mode$ CantBeCast | ValidCard$ Instant,Sorcery | Caster$ You | Description$ You can't "
               "cast instant or sorcery spells.\n"},
    {"zap", "Name:Test Zap\nManaCost:R\nTypes:Instant\nA:SP$ GainLife | LifeAmount$ 1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Decree", "Test Zap", "Test Zap", "Test Zap"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 25; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class NextTurnEffectTest : public ::testing::Test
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

    void startGame(bool commander = false, bool automate = true)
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
                          .commanderRules = commander,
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

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, const Server_Card *card)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(card->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(card->getZone()->getName().toStdString());
        cmd.set_target_card_id(card->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    static QString refusalOf(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext) &&
                event.GetExtension(Event_GameLogNotice::ext).notice_type() == Event_GameLogNotice::RESOLVE_REFUSED) {
                return QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
            }
        }
        return {};
    }

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        return player->cmdUndoResolve(cmd, rc, ges);
    }
};

} // namespace

TEST(NextTurnEffectSupport, RepeatEachNextTurnForEachPlayerIsSupported)
{
    const rules::CardScript script = rules::CardScript::parse(QString::fromLatin1(kScripts[1][1]));
    const rules::FaceSupport support = rules::checkSupport(script.faces.first());
    ASSERT_FALSE(support.abilities.isEmpty());
    for (const auto &ability : support.abilities) {
        EXPECT_TRUE(ability.supported) << ability.reasons.join(",").toStdString();
    }
}

TEST_F(NextTurnEffectTest, OpponentsMayCastNowAreBarredInTheirNextTurnOnlyAndFreeAfter)
{
    startGame();
    const int me = game->getActivePlayer();
    Server_Player *caster = players[me];
    Server_Player *left = players[(me + 1) % 3];
    Server_Player *right = players[(me + 2) % 3];
    Server_Card *spell = put(caster, "Test Decree", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(caster, spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_EQ(game->getEffectStatics().size(), 2);
    Server_Card *zapL = put(left, "Test Zap", ZoneNames::HAND);
    Server_Card *zapR = put(right, "Test Zap", ZoneNames::HAND);
    Server_Card *zapMe = put(caster, "Test Zap", ZoneNames::HAND);
    const auto refusal = [&](Server_Player *p, Server_Card *c) {
        return serverrules::castRestriction(game, server.library, p->getPlayerId(), c, ZoneNames::HAND, false);
    };
    // The same turn: nobody is barred yet.
    EXPECT_TRUE(refusal(left, zapL).isEmpty());
    EXPECT_TRUE(refusal(right, zapR).isEmpty());
    // The next player's turn: only that player is barred.
    game->nextTurn();
    ASSERT_EQ(game->getActivePlayer(), left->getPlayerId());
    EXPECT_FALSE(refusal(left, zapL).isEmpty());
    EXPECT_TRUE(refusal(right, zapR).isEmpty());
    EXPECT_TRUE(refusal(caster, zapMe).isEmpty());
    game->nextTurn();
    ASSERT_EQ(game->getActivePlayer(), right->getPlayerId());
    EXPECT_TRUE(refusal(left, zapL).isEmpty()) << "the first opponent's turn is over";
    EXPECT_FALSE(refusal(right, zapR).isEmpty());
    game->nextTurn();
    EXPECT_TRUE(refusal(right, zapR).isEmpty());
    EXPECT_TRUE(game->getEffectStatics().isEmpty()) << "both effects ended with their turns";
}

TEST_F(NextTurnEffectTest, UndoRemovesBothEffects)
{
    startGame();
    Server_Card *spell = put(players[game->getActivePlayer()], "Test Decree", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[game->getActivePlayer()], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_EQ(game->getEffectStatics().size(), 2);
    GameEventStorage ges2;
    ASSERT_EQ(undoResolve(players[game->getActivePlayer()], ges2), Response::RespOk);
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
}
