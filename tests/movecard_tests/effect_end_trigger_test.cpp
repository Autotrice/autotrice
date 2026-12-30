/** @file effect_end_trigger_test.cpp
 *  @brief CE6: an effect ends when its remembered or imprinted card leaves the battlefield.
 *         Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_effect_statics.h"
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
#include <libcockatrice/rules/card_script_library.h>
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
    // Imprints its target; the effect lapses when that card leaves the battlefield.
    {"chant", "Name:Test Chant\nManaCost:1\nTypes:Instant\n"
              "A:SP$ Effect | ValidTgts$ Creature | ImprintCards$ ThisTargetedCard | ReplacementEffects$ Guard | "
              "Triggers$ Gone | Duration$ Permanent\n"
              "SVar:Guard:Event$ DamageDone | Prevent$ True | ValidTarget$ Card.IsImprinted\n"
              "SVar:Gone:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Any | ValidCard$ Card.IsImprinted | "
              "Execute$ ExileSelf | Static$ True\n"
              "SVar:ExileSelf:DB$ ChangeZone | Defined$ Self | Origin$ Command | Destination$ Exile\n"},
    {"gaze", "Name:Test Gaze\nManaCost:1\nTypes:Instant\n"
             "A:SP$ Effect | ValidTgts$ Creature | RememberObjects$ Targeted | ReplacementEffects$ Guard | "
             "Triggers$ Gone | Duration$ Permanent\n"
             "SVar:Guard:Event$ DamageDone | Prevent$ True | ValidTarget$ Card.IsRemembered\n"
             "SVar:Gone:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Any | ValidCard$ Card.IsRemembered | "
             "Execute$ ExileSelf | Static$ True\n"
             "SVar:ExileSelf:DB$ ChangeZone | Defined$ Self | Origin$ Command | Destination$ Exile\n"},
    {"both", "Name:Test Both\nManaCost:1\nTypes:Instant\n"
             "A:SP$ Effect | ValidTgts$ Creature | RememberObjects$ Targeted | ImprintCards$ ThisTargetedCard | "
             "ReplacementEffects$ Guard | Triggers$ Gone | Duration$ Permanent\n"
             "SVar:Guard:Event$ DamageDone | Prevent$ True | ValidTarget$ Creature.IsImprinted+IsRemembered\n"
             "SVar:Gone:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Any | "
             "ValidCard$ Card.IsImprinted,Card.IsRemembered | Execute$ ExileSelf | Static$ True\n"
             "SVar:ExileSelf:DB$ ChangeZone | Defined$ Self | Origin$ Command | Destination$ Exile\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 18; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (const char *name : {"Test Chant", "Test Chant", "Test Gaze", "Test Gaze", "Test Both", "Test Both"}) {
        deck.addCard(name, "main");
    }
    return deck.writeToString_Native().toStdString();
}

class EffectEndTriggerTest : public ::testing::Test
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

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    static QString noticeText(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                const auto &notice = event.GetExtension(Event_GameLogNotice::ext);
                return QString::fromStdString(notice.reason());
            }
        }
        return {};
    }

    static Server_Card *move(Server_Player *player, Server_Card *card, const char *to)
    {
        const Server_CardZone *from = card->getZone();
        const QList<Server_Card *> before = zone(player, to)->getCards();
        CardToMove move;
        move.set_card_id(card->getId());
        GameEventStorage ges;
        EXPECT_EQ(player->moveCard(ges, const_cast<Server_CardZone *>(from), {&move}, zone(player, to), 0, 0),
                  Response::RespOk);
        for (Server_Card *moved : zone(player, to)->getCards()) {
            if (!before.contains(moved)) {
                return moved;
            }
        }
        return nullptr;
    }

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *from, const Server_Card *to)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(from->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(from->getZone()->getName().toStdString());
        cmd.set_start_card_id(from->getId());
        cmd.set_target_player_id(to->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(to->getZone()->getName().toStdString());
        cmd.set_target_card_id(to->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    Server_Card *stackTop() const
    {
        const QList<Server_Card *> cards = zone(players[0], ZoneNames::STACK)->getCards();
        return cards.isEmpty() ? nullptr : cards.last();
    }

    Response::ResponseCode activateFromHand(Server_Card *card)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(card->getId());
        cmd.set_zone(ZoneNames::HAND);
        cmd.set_ability_index(0);
        ResponseContainer rc(0);
        GameEventStorage ges;
        return players[0]->cmdActivateAbility(cmd, rc, ges);
    }

    const EffectStatic *onlyEffect() const
    {
        return game->getEffectStatics().size() == 1 ? &game->getEffectStatics().first() : nullptr;
    }

    void recompute()
    {
        GameEventStorage ges;
        game->recomputeStatics(ges);
    }
};

TEST_F(EffectEndTriggerTest, ImprintedCardLeavingEndsTheEffect)
{
    startGame();
    Server_Card *mine = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Chant", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, mine), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << noticeText(ges).toStdString();
    ASSERT_NE(onlyEffect(), nullptr) << noticeText(ges).toStdString();
    EXPECT_TRUE(onlyEffect()->exileOnImprintedMoved);
    game->markCommandStart();
    ASSERT_NE(move(players[0], mine, ZoneNames::GRAVE), nullptr);
    game->pruneEffectStatics(ges);
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
}

TEST_F(EffectEndTriggerTest, EffectStaysWhileTheImprintedCardStays)
{
    startGame();
    Server_Card *mine = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *other = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Chant", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, mine), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_NE(move(players[0], other, ZoneNames::GRAVE), nullptr);
    game->pruneEffectStatics(ges);
    EXPECT_NE(onlyEffect(), nullptr);
}

TEST_F(EffectEndTriggerTest, ReturnedCardIsANewObjectAndDoesNotRevive)
{
    startGame();
    Server_Card *mine = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Chant", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, mine), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    Server_Card *gone = move(players[0], mine, ZoneNames::GRAVE);
    ASSERT_NE(gone, nullptr);
    ASSERT_NE(move(players[0], gone, ZoneNames::TABLE), nullptr);
    game->pruneEffectStatics(ges);
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
}

TEST_F(EffectEndTriggerTest, RememberedCardLeavingEndsTheEffect)
{
    startGame();
    Server_Card *mine = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Gaze", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, mine), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << noticeText(ges).toStdString();
    ASSERT_NE(onlyEffect(), nullptr) << noticeText(ges).toStdString();
    EXPECT_TRUE(onlyEffect()->exileOnMoved);
    ASSERT_NE(move(players[0], mine, ZoneNames::EXILE), nullptr);
    game->pruneEffectStatics(ges);
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
}

TEST_F(EffectEndTriggerTest, EitherSetLeavingEndsTheEffect)
{
    startGame();
    Server_Card *mine = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Both", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, mine), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << noticeText(ges).toStdString();
    ASSERT_NE(onlyEffect(), nullptr) << noticeText(ges).toStdString();
    ASSERT_NE(move(players[0], mine, ZoneNames::HAND), nullptr);
    game->pruneEffectStatics(ges);
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
}

TEST_F(EffectEndTriggerTest, UndoOfTheResolveRemovesTheEffect)
{
    startGame();
    Server_Card *mine = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Chant", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, mine), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_NE(onlyEffect(), nullptr);
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
}

TEST_F(EffectEndTriggerTest, AutomationOffLeavesNoEffect)
{
    startGame(false, false);
    Server_Card *mine = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Chant", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, mine), Response::RespOk);
    GameEventStorage ges;
    resolve(players[0], spell, ges);
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
}

} // namespace
