/** @file t8_1053_clone_choice_optional_clonetarget_test.cpp
 *  @brief t8-1053: Clone API: ChoiceOptional$, CloneTarget$ Valid, ExcludeChosen$ (Brudiclad, Telchor Engineer + 4):
 * t8-1053: Clone API: ChoiceOptional$, CloneTarget$ Valid, ExcludeChosen$ (Brudiclad, Telchor Engineer + 4) Uses
 * made-up scripts only.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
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
    {"giant", "Name:Test Giant\nManaCost:4 R\nTypes:Creature Giant\nPT:4/4\n"},
    {"myr", "Name:Test Myr\nManaCost:2\nTypes:Artifact Creature Myr\nPT:1/1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 30; ++i) {
        deck.addCard(i % 3 == 0 ? "Test Bear" : i % 3 == 1 ? "Test Giant" : "Test Myr", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T81053CloneChoiceOptionalClonetargetTest : public ::testing::Test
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
};

const char *kLine = "DB$ Clone | Choices$ Creature.YouCtrl | ChoiceOptional$ True | ExcludeChosen$ True | "
                    "CloneTarget$ Valid Creature.YouCtrl";

TEST_F(T81053CloneChoiceOptionalClonetargetTest, ChosenStaysAndOthersBecomeCopiesThenUndo)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *giant = put(players[0], "Test Giant");
    Server_Card *myr = put(players[0], "Test Myr");
    Server_Card *theirs = put(players[1], "Test Bear");
    const EffectHandler *handler = EffectHandlerRegistry::instance().find("Clone");
    ASSERT_NE(handler, nullptr);
    EffectPlanContext ctx;
    ctx.game = game;
    ctx.caster = players[0];
    ctx.library = &server.library;
    ctx.sourcePermanent = bear;
    ctx.players = {players[0], players[1], players[2]};
    ctx.ask = [&](const PromptSpec &spec, QStringList &keys) {
        for (const PromptOption &o : spec.options) {
            if (o.label == "Test Myr") {
                keys = {o.key};
            }
        }
        return true;
    };
    EffectPlan plan;
    ASSERT_EQ(handler->plan(rules::ScriptAbility::parse(kLine), ctx, plan).toStdString(), std::string());
    ASSERT_EQ(plan.effects.size(), 2);
    GameEventStorage ges;
    QList<ResolveUndoStep> steps;
    for (auto &e : plan.effects) {
        e->execute(ges, steps);
    }
    EXPECT_EQ(bear->getCopyOf(), QString("Test Myr"));
    EXPECT_EQ(giant->getCopyOf(), QString("Test Myr"));
    EXPECT_TRUE(myr->getCopyOf().isEmpty());
    EXPECT_TRUE(theirs->getCopyOf().isEmpty()); // not YouCtrl
    for (int i = steps.size() - 1; i >= 0; --i) {
        handler->undo(game, steps[i], ges);
    }
    EXPECT_TRUE(bear->getCopyOf().isEmpty());
    EXPECT_TRUE(giant->getCopyOf().isEmpty());
}

TEST_F(T81053CloneChoiceOptionalClonetargetTest, DecliningChangesNothing)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    put(players[0], "Test Giant");
    const EffectHandler *handler = EffectHandlerRegistry::instance().find("Clone");
    ASSERT_NE(handler, nullptr);
    EffectPlanContext ctx;
    ctx.game = game;
    ctx.caster = players[0];
    ctx.library = &server.library;
    ctx.sourcePermanent = bear;
    ctx.players = {players[0], players[1], players[2]};
    ctx.ask = [&](const PromptSpec &, QStringList &keys) {
        keys.clear();
        return true;
    };
    EffectPlan plan;
    EXPECT_EQ(handler->plan(rules::ScriptAbility::parse(kLine), ctx, plan).toStdString(), std::string());
    EXPECT_TRUE(plan.effects.isEmpty());
}

} // namespace
