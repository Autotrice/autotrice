/** @file t8_194_blocking_a_named_creature_attacking_or_blockin_test.cpp
 *  @brief t8-194: combat-relation selectors against a named creature, and the alone tests
 *         Uses made-up scripts only.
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
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_declare_blocker.pb.h>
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
    // Labyrinth Raptor's shape: the defending player sacrifices a creature blocking the
    // attacker that became blocked.
    {"raptor", "Name:Test Raptor\nManaCost:B R\nTypes:Creature Nightmare\nPT:2/2\nK:Menace\n"
               "T:Mode$ AttackerBlocked | ValidCard$ Creature.YouCtrl+withMenace | TriggerZones$ Battlefield | "
               "Execute$ TrigSac\n"
               "SVar:TrigSac:DB$ Sacrifice | Defined$ TriggeredDefendingPlayer | "
               "SacValid$ Creature.blockingTriggeredAttacker | Amount$ 1\n"},
    // The same sacrifice without menace, so one blocker can legally block and the sacrifice has one candidate.
    {"snatcher", "Name:Test Snatcher\nManaCost:2 B\nTypes:Creature Nightmare\nPT:2/2\n"
                 "T:Mode$ AttackerBlocked | ValidCard$ Card.Self | TriggerZones$ Battlefield | Execute$ TrigSac\n"
                 "SVar:TrigSac:DB$ Sacrifice | Defined$ TriggeredDefendingPlayer | "
                 "SacValid$ Creature.blockingTriggeredAttacker | Amount$ 1\n"},
    // Thijarian Witness's shape: a creature that dies while attacking or blocking alone is exiled.
    {"witness", "Name:Test Witness\nManaCost:1 G\nTypes:Creature Alien Cleric\nPT:0/4\nK:Flash\n"
                "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | "
                "ValidCard$ Creature.Other+attackingAlone,Creature.Other+blockingAlone | "
                "TriggerZones$ Battlefield | Execute$ TrigExile\n"
                "SVar:TrigExile:DB$ ChangeZone | Defined$ TriggeredNewCardLKICopy | Origin$ Graveyard | "
                "Destination$ Exile\n"},
};

QString scriptText(const char *path)
{
    for (const auto &[p, text] : kScripts) {
        if (qstrcmp(p, path) == 0) {
            return QString::fromLatin1(text);
        }
    }
    return {};
}

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 8; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 4; ++i) {
        deck.addCard("Test Raptor", "main");
        deck.addCard("Test Snatcher", "main");
        deck.addCard("Test Witness", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T8194BlockingANamedCreatureAttackingOrBlockinTest : public ::testing::Test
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

    static QList<Server_Card *> offers(Server_Player *player)
    {
        QList<Server_Card *> result;
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                result.append(card);
            }
        }
        return result;
    }

    static constexpr int kDeclareAttackers = 5;
    static constexpr int kDeclareBlockers = 6;

    Response::ResponseCode declare(Server_Player *player, const Server_Card *card, int defender)
    {
        Command_DeclareAttacker cmd;
        cmd.set_card_id(card->getId());
        cmd.set_defender_player_id(defender);
        cmd.set_defender_card_id(-1);
        GameEventStorage ges;
        const Response::ResponseCode response = player->cmdDeclareAttacker(cmd, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode confirm(Server_Player *player, bool blockers, bool unconfirm = false)
    {
        Command_ConfirmCombat cmd;
        cmd.set_step(blockers ? Command_ConfirmCombat::BLOCKERS : Command_ConfirmCombat::ATTACKERS);
        cmd.set_unconfirm(unconfirm);
        GameEventStorage ges;
        const Response::ResponseCode response = player->cmdConfirmCombat(cmd, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode block(Server_Player *player, const Server_Card *blocker, const Server_Card *attacked)
    {
        Command_DeclareBlocker cmd;
        cmd.set_card_id(blocker->getId());
        cmd.set_attacker_player_id(attacked->getZone()->getPlayer()->getPlayerId());
        cmd.set_attacker_card_id(attacked->getId());
        GameEventStorage ges;
        const Response::ResponseCode response = player->cmdDeclareBlocker(cmd, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    ResponseContainer rc{0};

    static QString noticeText(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                const Event_GameLogNotice notice = event.GetExtension(Event_GameLogNotice::ext);
                return notice.reason().empty() ? QString::fromStdString(notice.card_name())
                                               : QString::fromStdString(notice.reason());
            }
        }
        return {};
    }
};

TEST_F(T8194BlockingANamedCreatureAttackingOrBlockinTest, SacValidCombatRefSacrificesTheBlocker)
{
    startGame();
    Server_Card *raptor = put(players[0], "Test Snatcher");
    Server_Card *bear = put(players[1], "Test Bear");
    ASSERT_TRUE(raptor && bear);
    game->setActivePhase(kDeclareAttackers);
    ASSERT_EQ(declare(players[0], raptor, players[1]->getPlayerId()), Response::RespOk);
    ASSERT_EQ(confirm(players[0], false), Response::RespOk);
    game->setActivePhase(kDeclareBlockers);
    ASSERT_EQ(block(players[1], bear, raptor), Response::RespOk);
    ASSERT_EQ(confirm(players[1], true), Response::RespOk);
    const QList<Server_Card *> offered = offers(players[0]);
    ASSERT_EQ(offered.size(), 1);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offered.first(), ges), Response::RespOk);
    ges.sendToGame(game);
    EXPECT_EQ(bear->getZone()->getName(), QString(ZoneNames::GRAVE));
    // One undo takes the whole sacrifice back.
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    undoGes.sendToGame(game);
    EXPECT_EQ(bear->getZone()->getName(), QString(ZoneNames::TABLE));
}

TEST_F(T8194BlockingANamedCreatureAttackingOrBlockinTest, AutomationOffOffersNothing)
{
    startGame(false, false);
    Server_Card *snatcher = put(players[0], "Test Snatcher");
    Server_Card *bear = put(players[1], "Test Bear");
    ASSERT_TRUE(snatcher && bear);
    game->setActivePhase(kDeclareAttackers);
    declare(players[0], snatcher, players[1]->getPlayerId());
    confirm(players[0], false);
    game->setActivePhase(kDeclareBlockers);
    block(players[1], bear, snatcher);
    confirm(players[1], true);
    EXPECT_TRUE(offers(players[0]).isEmpty());
    EXPECT_EQ(bear->getZone()->getName(), QString(ZoneNames::TABLE));
}

} // namespace

// Parsing: a Sacrifice's SacValid$ is judged against the battlefield pool at resolve, where the arm fills
// the combat relations (with the trigger's attacker). Discard reads a hand, and a cost that sacrifices the
// source has no combat entry left to read, so both keep the refusal.
TEST(ScriptSupportT8194, SacValidReadsCombatRelationsButDiscardAndSourceCostsDoNot)
{
    // The scope a Mode$ AttackerBlocked trigger builds: its record names the defending player and the attacker.
    rules::TriggerScope scope;
    scope.hasTriggeredDefendingPlayer = true;
    scope.hasTriggeredAttacker = true;
    const auto reasons = [&scope](const char *line) {
        return rules::checkAbilityLink(rules::ScriptAbility::parse(line), false, nullptr, scope)
            .join(QStringLiteral(", "))
            .toStdString();
    };
    const auto refused = [&reasons](const char *line) { return !reasons(line).empty(); };
    const char *sac = "DB$ Sacrifice | Defined$ TriggeredDefendingPlayer | "
                      "SacValid$ Creature.blockingTriggeredAttacker | Amount$ 1";
    EXPECT_FALSE(refused(sac)) << reasons(sac);
    const char *alone = "DB$ Sacrifice | Defined$ TriggeredDefendingPlayer | SacValid$ Creature.attackingAlone";
    EXPECT_FALSE(refused(alone)) << reasons(alone);
    EXPECT_TRUE(refused("DB$ Sacrifice | Cost$ Sac<1/CARDNAME> | SacValid$ Creature.blockingTriggeredAttacker"));
    EXPECT_TRUE(refused("DB$ Discard | Defined$ TriggeredDefendingPlayer | "
                        "DiscardValid$ Creature.blockingTriggeredAttacker"));
}

// The alone tests on a dies trigger are read from the combat state: the watching face has no reasons.
TEST(ScriptSupportT8194, AloneDiesTriggerIsRead)
{
    const rules::CardScript script = rules::CardScript::parse(scriptText("witness"));
    const rules::FaceSupport support = rules::checkSupport(script.faces[0]);
    QStringList why = support.vetoReasons;
    for (const rules::AbilitySupport &ability : support.abilities) {
        why += ability.reasons;
    }
    EXPECT_TRUE(why.isEmpty()) << why.join(", ").toStdString();
}

// Labyrinth Raptor's exact lines parse: the blocked menace watcher and the SacValid combat reference.
TEST(ScriptSupportT8194, MenaceBlockedSacrificeIsRead)
{
    const rules::CardScript script = rules::CardScript::parse(scriptText("raptor"));
    const rules::FaceSupport support = rules::checkSupport(script.faces[0]);
    QStringList why = support.vetoReasons;
    for (const rules::AbilitySupport &ability : support.abilities) {
        why += ability.reasons;
    }
    EXPECT_TRUE(why.isEmpty()) << why.join(", ").toStdString();
}
