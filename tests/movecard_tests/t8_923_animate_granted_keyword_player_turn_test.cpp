/** @file t8_923_animate_granted_keyword_player_turn_test.cpp
 *  @brief t8-923: an Animate-granted self keyword gated by Condition$ PlayerTurn, read by every keyword reader
 *         Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_cant_actions.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
#include "game/server_combat_restrictions.h"
#include "game/server_game.h"
#include "game/server_keyword_statics.h"
#include "game/server_player.h"
#include "game/server_rules_support.h"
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
    {"compel", "Name:Test Compel\nManaCost:1 R\nTypes:Instant\n"
               "A:SP$ Animate | ValidTgts$ Creature | staticAbilities$ StMust\n"
               "SVar:StMust:Mode$ MustAttack | ValidCreature$ Card.Self\n"},
    {"ward", "Name:Test Ward\nManaCost:1 U\nTypes:Instant\n"
             "A:SP$ Animate | ValidTgts$ Creature | staticAbilities$ StNoBlock\n"
             "SVar:StNoBlock:Mode$ CantBlockBy | ValidAttacker$ Card.Self | ValidBlocker$ Creature\n"},
    {"strip",
     "Name:Test Strip\nManaCost:1 U\nTypes:Instant\nA:SP$ Animate | ValidTgts$ Creature | RemoveAllAbilities$ True\n"},
    {"marshal", "Name:Test Marshal\nManaCost:1 R\nTypes:Enchantment\n"
                "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddStaticAbility$ MarshalMust\n"
                "SVar:MarshalMust:Mode$ MustAttack | ValidCreature$ Card.Self\n"},
    {"noregen", "Name:Test Noregen\nManaCost:1 B\nTypes:Instant\n"
                "A:SP$ Animate | ValidTgts$ Creature | staticAbilities$ StNoRegen\n"
                "SVar:StNoRegen:Mode$ CantRegenerate | ValidCard$ Card.Self\n"},
    {"nosac", "Name:Test Nosac\nManaCost:1 B\nTypes:Instant\n"
              "A:SP$ Animate | ValidTgts$ Creature | staticAbilities$ StNoSac | Duration$ Permanent\n"
              "SVar:StNoSac:Mode$ CantSacrifice | ValidCard$ Card.Self\n"},
    {"heist", "Name:Test Heist\nManaCost:2 R\nTypes:Instant\n"
              "A:SP$ GainControl | ValidTgts$ Creature | LoseControl$ UntilTheEndOfYourNextTurn | SubAbility$ DBNoSac\n"
              "SVar:DBNoSac:DB$ Animate | Defined$ Targeted | staticAbilities$ StNoSac | "
              "Duration$ UntilTheEndOfYourNextTurn\n"
              "SVar:StNoSac:Mode$ CantSacrifice | ValidCard$ Card.Self\n"},
    {"guard", "Name:Test Guard\nManaCost:1 W\nTypes:Enchantment\n"
              "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddStaticAbility$ GuardNoSac\n"
              "SVar:GuardNoSac:Mode$ CantSacrifice | ValidCard$ Card.Self | Secondary$ True\n"},
    {"spire", "Name:Test Spire\nManaCost:U R\nTypes:Instant\n"
              "A:SP$ Animate | ValidTgts$ Creature | Power$ 5 | Toughness$ 1 | Types$ Elemental | "
              "staticAbilities$ StFirst\n"
              "SVar:StFirst:Mode$ Continuous | AffectedDefined$ Self | AddKeyword$ First Strike | "
              "Condition$ PlayerTurn\n"},
    {"reader", "Name:Test Reader\nManaCost:1 W\nTypes:Enchantment\n"
               "S:Mode$ Continuous | Affected$ Creature.YouCtrl+withFirst Strike | AddKeyword$ Vigilance\n"},
    {"shield", "Name:Test Shield\nManaCost:G\nTypes:Instant\nA:SP$ Regenerate | ValidTgts$ Creature\n"},
    {"doom", "Name:Test Doom\nManaCost:1 B\nTypes:Instant\nA:SP$ Destroy | ValidTgts$ Creature\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
        for (const char *name : {"Test Compel", "Test Ward", "Test Strip", "Test Marshal", "Test Noregen", "Test Nosac",
                                 "Test Heist", "Test Guard", "Test Spire", "Test Reader", "Test Shield", "Test Doom"}) {
            deck.addCard(name, "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

class T8923PlayerTurnKeywordTest : public ::testing::Test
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
                return QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
            }
        }
        return {};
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

    /// Casts @p spell from P0 on @p target and resolves it.
    Response::ResponseCode cast(const QString &spell, Server_Card *target)
    {
        Server_Card *card = put(players[0], spell, ZoneNames::STACK);
        EXPECT_EQ(arrow(players[0], card, target), Response::RespOk);
        GameEventStorage ges;
        const auto response = resolve(players[0], card, ges);
        EXPECT_EQ(response, Response::RespOk) << noticeText(ges).toStdString();
        return response;
    }

    static CombatAttack attack(const Server_Card *attacker,
                               int attackerPlayer,
                               int defender,
                               QList<QPair<int, const Server_Card *>> blockers = {})
    {
        CombatAttack result;
        result.attackerPlayerId = attackerPlayer;
        result.attackerCardId = attacker->getId();
        result.defenderPlayerId = defender;
        for (const auto &[player, card] : blockers) {
            result.blockers.append({player, card->getId()});
        }
        return result;
    }

    QList<CombatIssue> issues(const QList<CombatAttack> &attacks, bool blockersDeclared = false)
    {
        return combatRestrictionIssues(game, server.library, attacks, blockersDeclared);
    }

    int bears(Server_Player *player, const char *zoneName)
    {
        int n = 0;
        for (const Server_Card *card : zone(player, zoneName)->getCards()) {
            n += card->getName() == "Test Bear" ? 1 : 0;
        }
        return n;
    }
};

} // namespace

TEST_F(T8923PlayerTurnKeywordTest, PlayerTurnKeywordParsesAndOtherConditionsStayRefused)
{
    const QMap<QString, QString> good = {
        {"StFirst", "Mode$ Continuous | AffectedDefined$ Self | AddKeyword$ First Strike | Condition$ PlayerTurn"}};
    const auto parsed =
        rules::AnimateSpec::parse(rules::ScriptAbility::parse("AB$ Animate | Defined$ Self | Power$ 2 | Toughness$ 1 | "
                                                              "staticAbilities$ StFirst | Types$ Creature,Elemental"),
                                  good);
    EXPECT_TRUE(parsed.isSupported());
    const QMap<QString, QString> bad = {
        {"StFirst", "Mode$ Continuous | AffectedDefined$ Self | AddKeyword$ First Strike | Condition$ Hellbent"}};
    EXPECT_FALSE(rules::AnimateSpec::parse(rules::ScriptAbility::parse("AB$ Animate | Defined$ Self | "
                                                                       "staticAbilities$ StFirst"),
                                           bad)
                     .isSupported());
}

TEST_F(T8923PlayerTurnKeywordTest, PlayerTurnKeywordOnlyOnTheControllersTurnAndUndoes)
{
    startGame();
    const int active = game->getActivePlayer();
    ASSERT_GE(active, 0);
    const int other = (active + 1) % 3;
    Server_Card *mine = put(players[active], "Test Bear");
    Server_Card *theirs = put(players[other], "Test Bear");
    int power = 0, toughness = 0;
    for (Server_Card *target : {mine, theirs}) {
        Server_Card *card = put(players[0], "Test Spire", ZoneNames::STACK);
        ASSERT_EQ(arrow(players[0], card, target), Response::RespOk);
        GameEventStorage ges;
        ASSERT_EQ(resolve(players[0], card, ges), Response::RespOk) << noticeText(ges).toStdString();
    }
    EXPECT_TRUE(game->eotKeywordsOf(active, mine->getId()).contains("First Strike")) << "its controller's turn";
    EXPECT_FALSE(game->eotKeywordsOf(other, theirs->getId()).contains("First Strike")) << "the opponent's turn";
    for (auto [pid, card] : {std::pair<int, Server_Card *>{active, mine}, {other, theirs}}) {
        ASSERT_TRUE(game->eotSetPtOf(pid, card->getId(), power, toughness)) << "the base P/T holds on both turns";
        EXPECT_EQ(power, 5);
        EXPECT_EQ(toughness, 1);
    }
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_FALSE(game->eotSetPtOf(other, theirs->getId(), power, toughness));
    EXPECT_TRUE(game->eotKeywordsOf(active, mine->getId()).contains("First Strike")) << "the first animation stays";
}

TEST_F(T8923PlayerTurnKeywordTest, PlayerTurnKeywordReachesCombatKeywordsOnlyOnTheControllersTurn)
{
    startGame();
    const int active = game->getActivePlayer();
    ASSERT_GE(active, 0);
    const int other = (active + 1) % 3;
    Server_Card *mine = put(players[active], "Test Bear");
    Server_Card *theirs = put(players[other], "Test Bear");
    for (Server_Card *target : {mine, theirs}) {
        Server_Card *card = put(players[0], "Test Spire", ZoneNames::STACK);
        ASSERT_EQ(arrow(players[0], card, target), Response::RespOk);
        GameEventStorage ges;
        ASSERT_EQ(resolve(players[0], card, ges), Response::RespOk) << noticeText(ges).toStdString();
    }
    EXPECT_TRUE(combatKeywordsOf(server.library, mine).contains("First Strike"));
    EXPECT_FALSE(combatKeywordsOf(server.library, theirs).contains("First Strike"));
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_FALSE(combatKeywordsOf(server.library, theirs).contains("First Strike"));
    EXPECT_TRUE(combatKeywordsOf(server.library, mine).contains("First Strike"));
}

TEST_F(T8923PlayerTurnKeywordTest, PlayerTurnKeywordSurvivesALaterLoseAllAbilitiesInFactsAndKeywordStatics)
{
    startGame();
    const int active = game->getActivePlayer();
    ASSERT_GE(active, 0);
    const int other = (active + 1) % 3;
    Server_Card *mine = put(players[active], "Test Bear");
    Server_Card *theirs = put(players[other], "Test Bear");
    for (Server_Card *target : {mine, theirs}) {
        Server_Card *strip = put(players[0], "Test Strip", ZoneNames::STACK);
        ASSERT_EQ(arrow(players[0], strip, target), Response::RespOk);
        GameEventStorage stripGes;
        ASSERT_EQ(resolve(players[0], strip, stripGes), Response::RespOk);
    }
    // The readers arrive after the removal, so their own grants survive it.
    put(players[active], "Test Reader");
    put(players[other], "Test Reader");
    for (Server_Card *target : {mine, theirs}) {
        Server_Card *spire = put(players[0], "Test Spire", ZoneNames::STACK);
        ASSERT_EQ(arrow(players[0], spire, target), Response::RespOk);
        GameEventStorage ges;
        ASSERT_EQ(resolve(players[0], spire, ges), Response::RespOk) << noticeText(ges).toStdString();
    }
    EXPECT_TRUE(serverrules::factsOf(server.library, mine, true).keywords.contains("First Strike"))
        << "facts: the controller's turn";
    EXPECT_FALSE(serverrules::factsOf(server.library, theirs, true).keywords.contains("First Strike"))
        << "facts: the opponent's turn";
    EXPECT_TRUE(grantedKeywordsOf(game, server.library, mine).keywords.contains("Vigilance"))
        << "a keyword reader sees the gated keyword on its controller's turn";
    EXPECT_FALSE(grantedKeywordsOf(game, server.library, theirs).keywords.contains("Vigilance"))
        << "and not on the opponent's turn";
}
