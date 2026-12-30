/** @file t8_623_target_forms_for_mass_effects_test.cpp
 *  @brief t8-623 target forms of mass effects: ChangeZoneAll naming the targeted permanent (Hubris, Scarab of the
 *         Unseen) and Token counting over several targeted players (Call the Coppercoats). The ability lines are the
 *         Forge scripts' own, under made-up names.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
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
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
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
    {"aura", "Name:Test Aura\nManaCost:W\nTypes:Enchantment Aura\nK:Enchant:Creature\n"},
    {"hubris", "Name:Test Hubris\nManaCost:1 U\nTypes:Sorcery\n"
               "A:SP$ ChangeZoneAll | ValidTgts$ Creature | ChangeType$ TargetedCard.Self,Aura.AttachedTo Targeted | "
               "Origin$ Battlefield | Destination$ Hand | UseAllOriginZones$ True\n"},
    {"scarab", "Name:Test Scarab\nManaCost:1 U\nTypes:Sorcery\n"
               "A:SP$ ChangeZoneAll | ValidTgts$ Permanent.YouOwn | ChangeType$ Aura.AttachedTo Targeted | "
               "Origin$ Battlefield | Destination$ Hand | UseAllOriginZones$ True\n"},
    {"wrong", "Name:Test Untied\nManaCost:1 U\nTypes:Sorcery\n"
              "A:SP$ ChangeZoneAll | ValidTgts$ Creature | ChangeType$ Creature | Origin$ Battlefield | "
              "Destination$ Hand\n"},
    {"coats", "Name:Test Coppercoats\nManaCost:2 W\nTypes:Instant\n"
              "A:SP$ Token | TokenAmount$ X | TokenScript$ w_1_1_human_soldier | TokenOwner$ You | ValidTgts$ Opponent "
              "| TargetMin$ 0 | TargetMax$ MaxTargets\n"
              "SVar:MaxTargets:PlayerCountOpponents$Amount\nSVar:X:Count$Valid Creature.TargetedPlayerCtrl\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 24; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (const char *name : {"Test Aura", "Test Hubris", "Test Scarab", "Test Untied", "Test Coppercoats"}) {
        deck.addCard(name, "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T8623MassTargetsTest : public ::testing::Test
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
        server.library.addTokenScript("w_1_1_human_soldier",
                                      "Name:Human Soldier Token\nManaCost:no cost\nColors:white\n"
                                      "Types:Creature Human Soldier\nPT:1/1\nOracle:\n");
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
    void arrowTo(Server_Card *spell, Server_Player *target, Server_Card *card = nullptr)
    {
        Command_CreateArrow arrow;
        arrow.set_start_player_id(players[0]->getPlayerId());
        arrow.set_start_zone(ZoneNames::STACK);
        arrow.set_start_card_id(spell->getId());
        arrow.set_target_player_id(target->getPlayerId());
        if (card) {
            arrow.set_target_zone(ZoneNames::TABLE);
            arrow.set_target_card_id(card->getId());
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdCreateArrow(arrow, rc, ges), Response::RespOk);
    }

    void attach(Server_Player *owner, Server_Card *aura, Server_Player *hostPlayer, Server_Card *host)
    {
        Command_AttachCard cmd;
        cmd.set_start_zone(ZoneNames::TABLE);
        cmd.set_card_id(aura->getId());
        cmd.set_target_player_id(hostPlayer->getPlayerId());
        cmd.set_target_zone(ZoneNames::TABLE);
        cmd.set_target_card_id(host->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(owner->cmdAttachCard(cmd, rc, ges), Response::RespOk);
    }
};

int count(Server_Player *player, const char *name)
{
    return int(player->getZones().value(name)->getCards().size());
}

Server_Card *named(Server_Player *player, const char *zoneName, const QString &name)
{
    for (Server_Card *card : player->getZones().value(zoneName)->getCards()) {
        if (card->getName() == name) {
            return card;
        }
    }
    return nullptr;
}

QStringList reasonsFor(const char *script)
{
    for (const auto &[path, text] : kScripts) {
        if (qstrcmp(path, script) == 0) {
            const rules::FaceSupport support = rules::checkSupport(rules::CardScript::parse(text).faces.first());
            QStringList reasons = support.vetoReasons;
            for (const rules::AbilitySupport &ability : support.abilities) {
                reasons.append(ability.reasons);
            }
            return reasons;
        }
    }
    return {QStringLiteral("no such script")};
}

TEST(T8623Support, TargetedPermanentAndSeveralCountedPlayersAreSupported)
{
    EXPECT_EQ(reasonsFor("hubris"), QStringList());
    EXPECT_EQ(reasonsFor("scarab"), QStringList());
    EXPECT_EQ(reasonsFor("coats"), QStringList());
    EXPECT_TRUE(reasonsFor("wrong").contains(QStringLiteral("targets:ChangeZoneAll")));
}

TEST_F(T8623MassTargetsTest, TargetedCreatureAndItsAurasReturnAndUndoReattaches)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear");
    Server_Card *other = put(players[1], "Test Bear");
    Server_Card *aura = put(players[0], "Test Aura");
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(aura, nullptr);
    attach(players[0], aura, players[1], bear);
    Server_Card *spell = put(players[0], "Test Hubris", ZoneNames::STACK);
    arrowTo(spell, players[1], bear);
    const int hand0 = count(players[0], ZoneNames::HAND);
    const int hand1 = count(players[1], ZoneNames::HAND);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE), 1);
    EXPECT_NE(other, nullptr);
    EXPECT_EQ(count(players[1], ZoneNames::HAND), hand1 + 1);
    EXPECT_EQ(count(players[0], ZoneNames::HAND), hand0 + 1);
    EXPECT_NE(named(players[0], ZoneNames::HAND, "Test Aura"), nullptr);

    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE), 2);
    EXPECT_EQ(count(players[1], ZoneNames::HAND), hand1);
    EXPECT_EQ(count(players[0], ZoneNames::HAND), hand0);
    Server_Card *auraBack = named(players[0], ZoneNames::TABLE, "Test Aura");
    ASSERT_NE(auraBack, nullptr);
    ASSERT_NE(auraBack->getParentCard(), nullptr);
    EXPECT_EQ(auraBack->getParentCard()->getName(), QStringLiteral("Test Bear"));
}

TEST_F(T8623MassTargetsTest, OnlyTheAurasOnTheTargetReturn)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *aura = put(players[0], "Test Aura");
    attach(players[0], aura, players[0], bear);
    Server_Card *spell = put(players[0], "Test Scarab", ZoneNames::STACK);
    arrowTo(spell, players[0], bear);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_NE(named(players[0], ZoneNames::TABLE, "Test Bear"), nullptr);
    EXPECT_NE(named(players[0], ZoneNames::HAND, "Test Aura"), nullptr);
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_NE(named(players[0], ZoneNames::TABLE, "Test Aura"), nullptr);
}

TEST_F(T8623MassTargetsTest, TokensCountTheCreaturesOfEveryTargetedOpponent)
{
    startGame();
    put(players[0], "Test Bear");
    put(players[1], "Test Bear");
    put(players[1], "Test Bear");
    put(players[2], "Test Bear");
    Server_Card *spell = put(players[0], "Test Coppercoats", ZoneNames::STACK);
    arrowTo(spell, players[1]);
    arrowTo(spell, players[2]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE), 1 + 3);
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE), 1);
}

TEST_F(T8623MassTargetsTest, WithNoTargetedPermanentNothingMoves)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *aura = put(players[0], "Test Aura");
    attach(players[0], aura, players[0], bear);
    Server_Card *spell = put(players[0], "Test Hubris", ZoneNames::STACK);
    const int table = count(players[0], ZoneNames::TABLE);
    const int hand = count(players[0], ZoneNames::HAND);
    GameEventStorage ges;
    resolve(players[0], spell, ges);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE), table);
    EXPECT_EQ(count(players[0], ZoneNames::HAND), hand);
}

} // namespace
