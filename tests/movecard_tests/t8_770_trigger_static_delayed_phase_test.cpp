/** @file t8_770_trigger_static_delayed_phase_test.cpp
 *  @brief T8-770: a `Static$ True` delayed Phase trigger whose Effect keeps the carried player
 * (`RememberObjects$ DelayTriggerRemembered`): Taunt and Gideon Jura. Real Forge scripts (FORGE_CARDSFOLDER;
 * skipped when unset).
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat_restrictions.h"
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
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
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

/// The real script of @p file ("t/taunt.txt"), or an empty string.
QString realScript(const QString &file)
{
    const QString folder = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    QFile f(folder + "/" + file);
    return !folder.isEmpty() && f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
}

/// The reasons the dump would list for @p file, or "(no script)".
QStringList dumpReasons(const QString &file)
{
    const QString text = realScript(file);
    if (text.isEmpty()) {
        return {QStringLiteral("(no script)")};
    }
    const rules::FaceSupport support = rules::checkSupport(rules::CardScript::parse(text).faces[0]);
    QStringList reasons = support.vetoReasons;
    for (const rules::AbilitySupport &a : support.abilities) {
        if (!a.supported) {
            for (const QString &why : a.reasons) {
                reasons.append(a.source + QStringLiteral(" ") + why);
            }
        }
    }
    return reasons;
}

const char *kBear = "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n";

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Taunt", "main");
    deck.addCard("Gideon Jura", "main");
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T8770Test : public ::testing::Test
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
        if (realScript("t/taunt.txt").isEmpty()) {
            GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
        }
        rng = &testRng;
        server.library.addScript("bear", kBear);
        for (const char *file : {"t/taunt.txt", "g/gideon_jura.txt"}) {
            server.library.addScript(file, realScript(file));
        }
        for (int i = 0; i < 3; ++i) {
            users[i].set_name(std::string(1, char('A' + i)));
            users[i].set_user_level(ServerInfo_User::IsRegistered);
            uis[i] = new QuietUserInterface(&server, users[i]);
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
                          .automateCardEffects = true};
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

    Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, Server_Player *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(player->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getPlayerId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undo(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    void upkeepOf(int seat)
    {
        game->setActivePlayer(players[seat]->getPlayerId());
        game->setActivePhase(1);
    }

    static int offers(Server_Player *player)
    {
        int n = 0;
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            n += card->isOfferedTrigger() ? 1 : 0;
        }
        return n;
    }

    /// The entry the Effect made at the upkeep, or null.
    const EffectStatic *effectEntry() const
    {
        for (const EffectStatic &entry : game->getEffectStatics()) {
            if (!entry.delayed) {
                return &entry;
            }
        }
        return nullptr;
    }

    static CombatAttack attack(const Server_Card *attacker, int defender, int defenderCard = -1)
    {
        CombatAttack result;
        result.attackerPlayerId = attacker->getZone()->getPlayer()->getPlayerId();
        result.attackerCardId = attacker->getId();
        result.defenderPlayerId = defender;
        result.defenderCardId = defenderCard;
        return result;
    }

    QList<CombatIssue> issues(const QList<CombatAttack> &attacks)
    {
        return combatRestrictionIssues(game, server.library, attacks, false);
    }
};

TEST(T8770Parse, TauntAndGideonJuraAreSupported)
{
    if (realScript("t/taunt.txt").isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    EXPECT_EQ(dumpReasons("t/taunt.txt"), QStringList{});
    EXPECT_EQ(dumpReasons("g/gideon_jura.txt"), QStringList{});
}

TEST_F(T8770Test, TauntBindsTheTargetedPlayersCreaturesAtTheirUpkeep)
{
    Server_Card *first = put(players[1], "Test Bear");
    Server_Card *second = put(players[1], "Test Bear");
    Server_Card *taunt = put(players[0], "Taunt", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], taunt, players[1]), Response::RespOk);
    ASSERT_EQ(resolve(players[0], taunt), Response::RespOk);
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    EXPECT_EQ(effectEntry(), nullptr);
    EXPECT_TRUE(issues({attack(first, players[2]->getPlayerId())}).isEmpty()) << "not yet their turn";

    upkeepOf(1);
    EXPECT_EQ(offers(players[0]), 0) << "a static trigger runs, it is never offered";
    ASSERT_NE(effectEntry(), nullptr);
    EXPECT_EQ(effectEntry()->rememberedPlayers, QList<int>{players[1]->getPlayerId()});
    EXPECT_FALSE(issues({attack(first, players[2]->getPlayerId())}).isEmpty());
    EXPECT_TRUE(
        issues({attack(first, players[0]->getPlayerId()), attack(second, players[0]->getPlayerId())}).isEmpty());

    // The effect lasts that turn only.
    upkeepOf(2);
    EXPECT_EQ(effectEntry(), nullptr);
}

TEST_F(T8770Test, TauntUndoneBindsNobody)
{
    Server_Card *bear = put(players[1], "Test Bear");
    put(players[1], "Test Bear");
    Server_Card *taunt = put(players[0], "Taunt", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], taunt, players[1]), Response::RespOk);
    ASSERT_EQ(resolve(players[0], taunt), Response::RespOk);
    ASSERT_EQ(undo(players[0]), Response::RespOk);
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
    upkeepOf(1);
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
    EXPECT_TRUE(issues({attack(bear, players[2]->getPlayerId())}).isEmpty());
}

TEST_F(T8770Test, TauntAimedAtYourselfRequiresNoAttack)
{
    put(players[0], "Test Bear");
    Server_Card *other = put(players[0], "Test Bear");
    Server_Card *taunt = put(players[0], "Taunt", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], taunt, players[0]), Response::RespOk);
    ASSERT_EQ(resolve(players[0], taunt), Response::RespOk);
    upkeepOf(0);
    ASSERT_NE(effectEntry(), nullptr);
    EXPECT_TRUE(issues({attack(other, players[1]->getPlayerId())}).isEmpty());
}

TEST_F(T8770Test, GideonJuraPlusTwoMakesTheOpponentsCreaturesAttackGideon)
{
    Server_Card *first = put(players[1], "Test Bear");
    Server_Card *second = put(players[1], "Test Bear");
    Server_Card *gideon = put(players[0], "Gideon Jura");

    Command_ActivateAbility cmd;
    cmd.set_card_id(gideon->getId());
    cmd.set_ability_index(0);
    cmd.set_pay_cost(true);
    GameEventStorage ges;
    ResponseContainer rc(0);
    ASSERT_EQ(players[0]->cmdActivateAbility(cmd, rc, ges), Response::RespOk);
    const QList<Server_Card *> stack = zone(players[0], ZoneNames::STACK)->getCards();
    ASSERT_FALSE(stack.isEmpty());
    ASSERT_EQ(arrow(players[0], stack.last(), players[1]), Response::RespOk);
    ASSERT_EQ(resolve(players[0], stack.last()), Response::RespOk);

    upkeepOf(1);
    ASSERT_NE(effectEntry(), nullptr);
    EXPECT_FALSE(issues({attack(first, players[0]->getPlayerId())}).isEmpty()) << "the player is not Gideon";
    EXPECT_TRUE(issues({attack(first, players[0]->getPlayerId(), gideon->getId()),
                        attack(second, players[0]->getPlayerId(), gideon->getId())})
                    .isEmpty());
}

} // namespace
