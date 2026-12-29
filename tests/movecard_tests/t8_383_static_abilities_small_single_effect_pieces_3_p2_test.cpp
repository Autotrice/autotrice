/** @file t8_383_static_abilities_small_single_effect_pieces_3_p2_test.cpp
 *  @brief T8-383 p2: printed `CantTransform` is read by the parser, `CantBecomeMonarch` (printed and Effect-hosted)
 *         is enforced where the designation is given, and an Effect's `CantGainLife` reads remembered players.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_abilities.h"
#include "game/server_cant_actions.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_life_statics.h"
#include "game/server_phasing.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_designation.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/cant_action_static.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/combat_restriction.h>
#include <libcockatrice/rules/effects/effect_static.h>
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
    {"monarch_lock", "Name:Test Monarch Lock\nManaCost:1 W\nTypes:Enchantment\n"
                     "S:Mode$ CantBecomeMonarch | ValidPlayer$ You\n"},
    {"crown", "Name:Test Crown\nManaCost:2 W\nTypes:Sorcery\nA:SP$ BecomeMonarch | Defined$ You\n"},
    {"nemesis_spell", "Name:Test Nemesis Spell\nManaCost:R\nTypes:Sorcery\n"
                      "A:SP$ DealDamage | Defined$ Player.Opponent | NumDmg$ 1 | RememberDamaged$ True | "
                      "SubAbility$ DBFx\n"
                      "SVar:DBFx:DB$ Effect | RememberObjects$ Player.IsRemembered | StaticAbilities$ STNoGain | "
                      "Duration$ Permanent\n"
                      "SVar:STNoGain:Mode$ CantGainLife | ValidPlayer$ Player.IsRemembered\n"},
    {"wolf_lock", "Name:Test Wolf Lock\nManaCost:1 R\nTypes:Creature Wolf\nPT:2/2\n"
                  "S:Mode$ CantTransform | ValidCard$ Creature.YouCtrl\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 4; ++i) {
        for (const char *name :
             {"Test Bear", "Test Monarch Lock", "Test Crown", "Test Nemesis Spell", "Test Wolf Lock"}) {
            deck.addCard(name, "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

rules::ScriptAbility line(const char *text)
{
    return rules::ScriptAbility::parse(QString::fromUtf8(text));
}

class MonarchPiecesTest : public ::testing::Test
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
};

} // namespace

namespace
{
rules::FaceSupport supportOf(const char *text)
{
    return rules::checkSupport(rules::CardScript::parse(QString::fromUtf8(text)).faces[0]);
}

bool anyReasonContains(const rules::FaceSupport &s, const QString &needle)
{
    for (const QString &reason : s.vetoReasons) {
        if (reason.contains(needle)) {
            return true;
        }
    }
    return false;
}
} // namespace

// Immerwolf: a printed CantTransform with ValidCard$ is read; the server's canTransform enforces it.
TEST_F(MonarchPiecesTest, PrintedCantTransformIsRead)
{
    const rules::FaceSupport s = supportOf("Name:Test Wolf\nManaCost:1 R G\nTypes:Creature Wolf\nPT:2/2\n"
                                           "S:Mode$ CantTransform | ValidCard$ Creature.Werewolf+nonHuman+YouCtrl | "
                                           "Description$ x\n");
    EXPECT_FALSE(anyReasonContains(s, QStringLiteral("CantTransform"))) << s.vetoReasons.join(',').toStdString();
    const rules::FaceSupport odd = supportOf("Name:Test Wolf\nManaCost:1 R G\nTypes:Creature Wolf\nPT:2/2\n"
                                             "S:Mode$ CantTransform | ValidCard$ Creature.YouCtrl | Bogus$ 1\n");
    EXPECT_TRUE(anyReasonContains(odd, QStringLiteral("static:CantTransform:param:Bogus")))
        << odd.vetoReasons.join(',').toStdString();
}

// Jared: an Effect's CantBecomeMonarch is read (was static:mode.CantBecomeMonarch).
TEST_F(MonarchPiecesTest, EffectHostedCantBecomeMonarchIsRead)
{
    const auto parse = [](const QString &line) {
        return rules::EffectStaticSpec::parse(
            rules::ScriptAbility::parse(QStringLiteral("DB$ Effect | StaticAbilities$ ST")),
            {{QStringLiteral("ST"), line}});
    };
    const rules::EffectStaticSpec ok = parse(QStringLiteral("Mode$ CantBecomeMonarch | ValidPlayer$ You"));
    EXPECT_TRUE(ok.supported()) << ok.reasons.join(',').toStdString();
    EXPECT_FALSE(parse(QStringLiteral("Mode$ CantBecomeMonarch | ValidPlayer$ Bogus")).supported());
}

// Stigma Lasher: an Effect's CantGainLife over the remembered player is read; with no remembered player it is not.
TEST_F(MonarchPiecesTest, EffectHostedCantGainLifeReadsRememberedPlayers)
{
    const QMap<QString, QString> svars = {
        {QStringLiteral("ST"), QStringLiteral("Mode$ CantGainLife | ValidPlayer$ Player.IsRemembered")}};
    const rules::EffectStaticSpec ok = rules::EffectStaticSpec::parse(
        rules::ScriptAbility::parse(QStringLiteral(
            "DB$ Effect | StaticAbilities$ ST | Duration$ Permanent | RememberObjects$ TriggeredTarget")),
        svars);
    EXPECT_TRUE(ok.supported());
    EXPECT_TRUE(ok.remembersPlayer);
    const rules::EffectStaticSpec none = rules::EffectStaticSpec::parse(
        rules::ScriptAbility::parse(QStringLiteral("DB$ Effect | StaticAbilities$ ST")), svars);
    EXPECT_FALSE(none.supported());
    // A printed line has no remembered set.
    const rules::FaceSupport printed = supportOf("Name:Test X\nManaCost:1\nTypes:Enchantment\n"
                                                 "S:Mode$ CantGainLife | ValidPlayer$ Player.IsRemembered\n");
    EXPECT_TRUE(anyReasonContains(printed, QStringLiteral("CantGainLife")))
        << printed.vetoReasons.join(',').toStdString();
}

namespace
{
Response::ResponseCode resolveCard(Server_Player *player, Server_Card *card)
{
    Command_ResolveCard cmd;
    cmd.set_card_id(card->getId());
    ResponseContainer rc(0);
    GameEventStorage ges;
    return player->cmdResolveCard(cmd, rc, ges);
}
} // namespace

// BecomeMonarch resolves normally for a player no static names, and not for the one a CantBecomeMonarch names.
TEST_F(MonarchPiecesTest, BecomeMonarchIsRefusedForTheNamedPlayerOnly)
{
    startGame();
    put(players[0], "Test Monarch Lock");
    ASSERT_EQ(resolveCard(players[0], put(players[0], "Test Crown", ZoneNames::STACK)), Response::RespOk);
    EXPECT_NE(game->getDesignationHolder(Command_SetDesignation::MONARCH), players[0]->getPlayerId());
    ASSERT_EQ(resolveCard(players[1], put(players[1], "Test Crown", ZoneNames::STACK)), Response::RespOk);
    EXPECT_EQ(game->getDesignationHolder(Command_SetDesignation::MONARCH), players[1]->getPlayerId());
}

// The monarch leaving hands the designation to the active player unless a static names that player.
TEST_F(MonarchPiecesTest, MonarchLeavingDoesNotPassToAPlayerTheStaticNames)
{
    startGame();
    GameEventStorage ges;
    const int active = game->getActivePlayer();
    Server_Player *keeper = players[active == players[0]->getPlayerId() ? 0 : 1];
    Server_Player *leaver = players[active == players[0]->getPlayerId() ? 1 : 0];
    put(keeper, "Test Monarch Lock");
    game->setDesignationHolder(Command_SetDesignation::MONARCH, leaver->getPlayerId(), ges);
    game->passDesignationsFrom(leaver->getPlayerId(), ges);
    EXPECT_NE(game->getDesignationHolder(Command_SetDesignation::MONARCH), keeper->getPlayerId());
}

// A pending monarch is not claimed by the next turn's active player while a static names them (CR 724.4).
TEST_F(MonarchPiecesTest, PendingMonarchIsNotClaimedByANamedNextActivePlayer)
{
    startGame();
    GameEventStorage ges;
    put(players[0], "Test Monarch Lock");
    put(players[1], "Test Monarch Lock");
    const int active = game->getActivePlayer();
    Server_Player *leaver = players[active == players[0]->getPlayerId() ? 1 : 0];
    game->setDesignationHolder(Command_SetDesignation::MONARCH, leaver->getPlayerId(), ges);
    game->passDesignationsFrom(leaver->getPlayerId(), ges);
    EXPECT_EQ(game->getDesignationHolder(Command_SetDesignation::MONARCH), -1);
    game->nextTurn(true);
    EXPECT_EQ(game->getDesignationHolder(Command_SetDesignation::MONARCH), -1);
}

// Screaming Nemesis shape: the damaged player is remembered and the Effect's CantGainLife names only them.
TEST_F(MonarchPiecesTest, RememberedDamagedPlayerCantGainLifeAfterTheSpellResolves)
{
    startGame();
    EXPECT_TRUE(serverrules::canGainLife(players[1]));
    ASSERT_EQ(resolveCard(players[0], put(players[0], "Test Nemesis Spell", ZoneNames::STACK)), Response::RespOk);
    EXPECT_FALSE(serverrules::canGainLife(players[1]));
    EXPECT_TRUE(serverrules::canGainLife(players[0]));
}

// Immerwolf: the printed CantTransform covers its controller's creatures only.
TEST_F(MonarchPiecesTest, PrintedCantTransformStopsOnlyTheCoveredCreatures)
{
    startGame();
    Server_Card *mine = put(players[0], "Test Bear");
    Server_Card *theirs = put(players[1], "Test Bear");
    EXPECT_TRUE(serverrules::canTransform(mine));
    put(players[0], "Test Wolf Lock");
    EXPECT_FALSE(serverrules::canTransform(mine));
    EXPECT_TRUE(serverrules::canTransform(theirs));
}

TEST_F(MonarchPiecesTest, CantBecomeMonarchRefusesTheNamedPlayer)
{
    startGame();
    EXPECT_TRUE(serverrules::canBecomeMonarch(players[0]));
    put(players[0], "Test Monarch Lock");
    EXPECT_FALSE(serverrules::canBecomeMonarch(players[0]));
    EXPECT_TRUE(serverrules::canBecomeMonarch(players[1]));
}
