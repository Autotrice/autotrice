/** @file effect_static_flash_test.cpp
 *  @brief CAST-FLASH-EFFECT: an Effect hosting `Mode$ CastWithFlash` lets its controller cast at instant speed.
 *  @ingroup Tests
 */

#include "game/server_effect_statics.h"
#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_play_permissions.h"
#include <libcockatrice/protocol/pb/serverinfo_playerproperties.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_play_state.pb.h>
#include "game/server_player.h"
#include "game/server_combat_restrictions.h"
#include "game/server_keyword_statics.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include "game/server_cast_restrictions.h"
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <QDir>
#include <QFile>
#include <QProcessEnvironment>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/effects/effect_static.h>
#include <libcockatrice/rules/land_play_static.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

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
    {"quick", "Name:Test Quick\nManaCost:1 U\nTypes:Instant\nA:SP$ Effect | StaticAbilities$ Flash | Duration$ EOT\n"
              "SVar:Flash:Mode$ CastWithFlash | ValidCard$ Creature | ValidSA$ Spell | Caster$ You\n"},
    {"zone", "Name:Test Zone\nManaCost:1 U\nTypes:Instant\nA:SP$ Effect | StaticAbilities$ Flash | Duration$ EOT\n"
             "SVar:Flash:Mode$ CastWithFlash | ValidCard$ Creature | ValidSA$ Spell | Caster$ You | EffectZone$ All\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"rock", "Name:Test Rock\nManaCost:1\nTypes:Artifact\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 6; ++i) {
        deck.addCard("Test Quick", "main");
        deck.addCard("Test Zone", "main");
        deck.addCard("Test Bear", "main");
        deck.addCard("Test Rock", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class EffectStaticFlashTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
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
    }

    /// Moves the first card called @p name from the library to @p zone.
    static Server_Card *put(Server_Player *player, const QString &name, const char *zone)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *to = player->getZones().value(zone);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                const QList<Server_Card *> before = to->getCards();
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, to, 0, 0), Response::RespOk);
                for (Server_Card *card : to->getCards()) {
                    if (!before.contains(card)) {
                        return card;
                    }
                }
                return to->getCards().last();
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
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


    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    void setPhase(Server_Player *player, int phase)
    {
        GameCommand command;
        command.MutableExtension(Command_SetActivePhase::ext)->set_phase(phase);
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
    }

    Server_Player *activePlayer()
    {
        return players[game->getActivePlayer()];
    }
};

TEST_F(EffectStaticFlashTest, SupportCheck)
{
    using rules::EffectStaticSpec;
    using rules::ScriptAbility;
    const ScriptAbility link = ScriptAbility::parse("SP$ Effect | StaticAbilities$ Flash | Duration$ EOT");
    auto supported = [&](const QString &line) {
        return EffectStaticSpec::parse(link, {{"Flash", line}}).supported();
    };
    EXPECT_TRUE(supported("Mode$ CastWithFlash | ValidCard$ Card | ValidSA$ Spell | Caster$ You"));
    EXPECT_TRUE(supported("Mode$ CastWithFlash | ValidCard$ Creature | Caster$ You"));
    EXPECT_FALSE(supported("Mode$ CastWithFlash | ValidCard$ Creature | ValidSA$ Activated | Caster$ You"));
    EXPECT_FALSE(supported("Mode$ CastWithFlash | ValidCard$ Creature | ValidSA$ Spell | Caster$ You | EffectZone$ All"));
}

TEST_F(EffectStaticFlashTest, ResolvedEffectLetsItsControllerCastAtInstantSpeedUntilUndone)
{
    startGame();
    Server_Player *p = activePlayer();
    Server_Player *other = players[1 - p->getPlayerId()];
    Server_Card *quick = put(p, "Test Quick", ZoneNames::STACK);
    Server_Card *bear = put(p, "Test Bear", ZoneNames::HAND);
    Server_Card *rock = put(p, "Test Rock", ZoneNames::HAND);
    Server_Card *theirs = put(other, "Test Bear", ZoneNames::HAND);
    ASSERT_NE(quick, nullptr);
    setPhase(p, 4); // combat: sorcery-speed spells are refused
    const int id = p->getPlayerId();
    EXPECT_FALSE(serverrules::castTimingRefusal(game, server.library, id, bear).isEmpty());
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, quick, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    EXPECT_TRUE(serverrules::castTimingRefusal(game, server.library, id, bear).isEmpty());
    EXPECT_FALSE(serverrules::castTimingRefusal(game, server.library, id, rock).isEmpty()); // not a creature
    EXPECT_FALSE(serverrules::castTimingRefusal(game, server.library, other->getPlayerId(), theirs).isEmpty());
    ASSERT_EQ(undoResolve(p), Response::RespOk);
    EXPECT_FALSE(serverrules::castTimingRefusal(game, server.library, id, bear).isEmpty());
}

} // namespace
