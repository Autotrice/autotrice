/** @file train_t5b_effect_static_prohibit_a_test.cpp
 *  @brief T5b Effect-hosted "can't" statics at runtime: CantRegenerate stops a shield, CantBeActivated refuses an
 *         activation and NumLoyaltyAct raises the loyalty limit. Made-up cards.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_cast_restrictions.h"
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
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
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
    {"shield", "Name:Test Shield\nManaCost:G\nTypes:Instant\nA:SP$ Regenerate | ValidTgts$ Creature\n"},
    {"doom", "Name:Test Doom\nManaCost:1 B\nTypes:Instant\nA:SP$ Destroy | ValidTgts$ Creature\n"},
    {"noregen", "Name:Test No Regen\nManaCost:1 R\nTypes:Instant\nA:SP$ Effect | ValidTgts$ Creature | "
                "RememberObjects$ Targeted | ForgetOnMoved$ Battlefield | IsCurse$ True | StaticAbilities$ NoRegen\n"
                "SVar:NoRegen:Mode$ CantRegenerate | ValidCard$ Card.IsRemembered\n"},
    {"rock", "Name:Test Rock\nManaCost:2\nTypes:Artifact\nA:AB$ Draw | Cost$ 0 | NumCards$ 1\n"},
    {"lock", "Name:Test Lock\nManaCost:1 U\nTypes:Instant\nA:SP$ Effect | ValidTgts$ Artifact | "
             "RememberObjects$ Targeted | ForgetOnMoved$ Battlefield | IsCurse$ True | StaticAbilities$ NoAct\n"
             "SVar:NoAct:Mode$ CantBeActivated | ValidCard$ Card.IsRemembered\n"},
    {"walker", "Name:Test Walker\nManaCost:2 U\nTypes:Planeswalker Test\nLoyalty:4\n"
               "A:AB$ GainLife | Cost$ AddCounter<1/LOYALTY> | Planeswalker$ True | LifeAmount$ 1\n"},
    {"double", "Name:Test Double\nManaCost:1 U\nTypes:Instant\nA:SP$ Effect | StaticAbilities$ Twice\n"
               "SVar:Twice:Mode$ NumLoyaltyAct | ValidCard$ Planeswalker.YouCtrl | Twice$ True\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 4; ++i) {
        for (const char *name : {"Test Bear", "Test Shield", "Test Doom", "Test No Regen", "Test Rock", "Test Lock",
                                 "Test Walker", "Test Double"}) {
            deck.addCard(name, "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

class EffectStaticProhibitATest : public ::testing::Test
{
protected:
    QuietRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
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
        keepAllOpeningHands(game);
    }

    /// Moves the first card called @p name from hand or library to @p zone.
    static Server_Card *put(Server_Player *player, const QString &name, const char *zone = ZoneNames::TABLE)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            Server_CardZone *source = player->getZones().value(from);
            Server_CardZone *to = player->getZones().value(zone);
            const QList<Server_Card *> cards = source->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() != name) {
                    continue;
                }
                const QList<Server_Card *> before = to->getCards();
                CardToMove move;
                move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, source, {&move}, to, 0, 0), Response::RespOk);
                for (Server_Card *moved : to->getCards()) {
                    if (!before.contains(moved)) {
                        return moved;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static Response::ResponseCode arrow(Server_Player *player, Server_Card *spell, Server_Card *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(player->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(target->getZone()->getName().toStdString());
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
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

    /// Casts @p name for @p target (when given) from hand and resolves it.
    void castAndResolve(Server_Player *player, const QString &name, Server_Card *target = nullptr)
    {
        Server_Card *spell = put(player, name, ZoneNames::STACK);
        ASSERT_NE(spell, nullptr);
        if (target) {
            ASSERT_EQ(arrow(player, spell, target), Response::RespOk);
        }
        GameEventStorage ges;
        ASSERT_EQ(resolve(player, spell, ges), Response::RespOk) << noticeText(ges).toStdString();
    }
};

} // namespace

TEST_F(EffectStaticProhibitATest, EffectHostedCantRegenerateStopsTheShield)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear");
    castAndResolve(players[0], "Test Shield", bear); // the shield is on, no static yet
    ASSERT_EQ(game->regenShieldsOf(1, bear->getId()), 1);
    castAndResolve(players[0], "Test No Regen", bear);
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    castAndResolve(players[0], "Test Doom", bear);
    EXPECT_EQ(bear->getZone()->getName(), QString::fromLatin1(ZoneNames::GRAVE))
        << "the Effect's CantRegenerate covers the remembered creature";
    // The destroy is one undo unit: the creature comes back.
    Command_UndoResolve undo;
    ResponseContainer rc(0);
    GameEventStorage undoGes;
    ASSERT_EQ(players[0]->cmdUndoResolve(undo, rc, undoGes), Response::RespOk);
    EXPECT_EQ(bear->getZone()->getName(), QString::fromLatin1(ZoneNames::TABLE));
}

TEST_F(EffectStaticProhibitATest, EffectHostedCantBeActivatedRefusesTheActivation)
{
    startGame();
    Server_Card *rock = put(players[0], "Test Rock");
    const rules::ScriptAbility draw = rules::ScriptAbility::parse(QStringLiteral("AB$ Draw | Cost$ 0"));
    EXPECT_TRUE(serverrules::activationRefusal(game, server.library, players[0]->getPlayerId(), rock, &draw).isEmpty());
    castAndResolve(players[0], "Test Lock", rock);
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    EXPECT_FALSE(
        serverrules::activationRefusal(game, server.library, players[0]->getPlayerId(), rock, &draw).isEmpty());
}

TEST_F(EffectStaticProhibitATest, EffectHostedNumLoyaltyActRaisesTheLimit)
{
    startGame();
    Server_Card *walker = put(players[0], "Test Walker");
    EXPECT_EQ(serverrules::loyaltyActivationLimit(game, server.library, walker), 1);
    castAndResolve(players[0], "Test Double");
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    EXPECT_EQ(serverrules::loyaltyActivationLimit(game, server.library, walker), 2);
}
