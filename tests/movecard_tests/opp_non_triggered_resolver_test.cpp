/** @file opp_non_triggered_resolver_test.cpp
 *  @brief definedresolver::resolvePlayers on `OppNonTriggeredTarget`: the caster's opponents except the damaged player.
 *  @ingroup Tests
 */

#include "game/defined_resolver.h"
#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <gtest/gtest.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/player_spec.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{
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

class OppNonTriggeredResolverTest : public ::testing::Test
{
protected:
    static constexpr int kPlayers = 4;
    FakeServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[kPlayers];
    QuietUserInterface *uis[kPlayers] = {};
    Server_Game *game = nullptr;
    QList<Server_Player *> players;

    void SetUp() override
    {
        for (int i = 0; i < kPlayers; ++i) {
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
    }

    void join(int count)
    {
        GameConfig config{.creatorInfo = users[0],
                          .gameId = 1,
                          .description = QString(),
                          .password = QString(),
                          .maxPlayers = kPlayers,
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
        for (int i = 0; i < count; ++i) {
            game->addPlayer(uis[i], rc, GameRoleInfo{}, false);
        }
        const auto all = game->getPlayers();
        for (int i = 0; i < count; ++i) {
            auto *p = qobject_cast<Server_Player *>(all.value(i));
            ASSERT_NE(p, nullptr);
            players.append(p);
        }
    }

    /// Resolves the form for players[0] as the caster; @p damaged is the record's damagedPlayer (-1 = none).
    QList<int> resolve(int damaged, QString *reason = nullptr, bool withOffer = true)
    {
        Server_Card offer({"Test Bear", "bear"}, players[0]->newCardId(), 0, 0);
        TriggerEventRecord record;
        record.damagedPlayer = damaged;
        offer.setOfferedEvent(record);
        EffectPlanContext ctx;
        ctx.game = game;
        ctx.caster = players[0];
        ctx.spell = withOffer ? &offer : nullptr;
        ctx.players = players;
        QList<Server_Player *> out;
        const QString refusal =
            definedresolver::resolvePlayers(rules::PlayerSpec::parse("OppNonTriggeredTarget"), ctx, out);
        if (reason) {
            *reason = refusal;
        }
        QList<int> ids;
        for (auto *p : out) {
            ids.append(p->getPlayerId());
        }
        return ids;
    }
};
} // namespace

TEST_F(OppNonTriggeredResolverTest, FourPlayersNamesTheTwoOpponentsNotDamaged)
{
    join(4);
    QString reason;
    EXPECT_EQ(resolve(players[1]->getPlayerId(), &reason),
              (QList<int>{players[2]->getPlayerId(), players[3]->getPlayerId()}));
    EXPECT_TRUE(reason.isEmpty());
}

TEST_F(OppNonTriggeredResolverTest, TwoPlayersNamesNobody)
{
    join(2);
    QString reason;
    EXPECT_TRUE(resolve(players[1]->getPlayerId(), &reason).isEmpty());
    EXPECT_TRUE(reason.isEmpty());
}

TEST_F(OppNonTriggeredResolverTest, NoDamagedPlayerIsRefusedNotEveryOpponent)
{
    join(4);
    QString reason;
    EXPECT_TRUE(resolve(-1, &reason).isEmpty());
    EXPECT_FALSE(reason.isEmpty());
    QString noOffer;
    EXPECT_TRUE(resolve(players[1]->getPlayerId(), &noOffer, false).isEmpty());
    EXPECT_FALSE(noOffer.isEmpty());
}
