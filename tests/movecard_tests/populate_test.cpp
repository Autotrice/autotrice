/** @file populate_test.cpp
 *  @brief POPULATE: CopyPermanent | Populate$ True copies a creature token the caster controls (701.36): support check,
 *         real Rootborn Defenses / Growing Ranks scripts (FORGE_CARDSFOLDER; skipped when unset), the choice among
 *         several tokens, a copy of a copy token, nothing to copy, scriptless tokens staying manual, undo.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_rules_support.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <QProcessEnvironment>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>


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

/// The real script of @p file ("r/rootborn_defenses.txt"), or an empty string.
QString realScript(const QString &file)
{
    const QString folder = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    QFile f(folder + "/" + file);
    return !folder.isEmpty() && f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
}

const char *kScripts[][2] = {
    {"populator",
     "Name:Test Populator\nManaCost:1 G\nTypes:Sorcery\nA:SP$ CopyPermanent | Populate$ True | TokenTapped$ True\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
};

const char *kTokens[][2] = {
    {"g_1_1_test_saproling",
     "Name:Test Saproling Token\nManaCost:no cost\nColors:green\nTypes:Creature Saproling\nPT:1/1\nOracle:\n"},
    {"c_a_test_treasure", "Name:Test Treasure Token\nManaCost:no cost\nTypes:Artifact Treasure\nOracle:\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Populator", "Test Populator", "Rootborn Defenses", "Rootborn Defenses"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 6; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class PopulateTest : public ::testing::Test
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
        for (const auto &token : kTokens) {
            server.library.addTokenScript(token[0], token[1]);
        }
        if (const QString rootborn = realScript("r/rootborn_defenses.txt"); !rootborn.isEmpty()) {
            server.library.addScript("rootborn", rootborn);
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

    /// Moves the first card called @p name from the library to @p zone.
    static Server_Card *put(Server_Player *player, const QString &name, const char *zone)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *to = player->getZones().value(zone);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, to, 0, 0), Response::RespOk);
                return to->getCards().last();
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    /// A token from the test token script @p key (or a scriptless manual token when @p key is empty).
    Server_Card *token(Server_Player *player, const QString &name, const QString &key, const QString &pt = "1/1")
    {
        Server_CardZone *table = player->getZones().value(ZoneNames::TABLE);
        GameEventStorage ges;
        Server_Card *card = player->createTokenCard(table, {name, QString()}, table->getCards().size(), 0, QString(),
                                                    true, ges, false, "g", pt);
        if (!key.isEmpty()) {
            card->setTokenScript(key);
        }
        return card;
    }

    static int life(Server_Player *player)
    {
        return player->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
    }

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, Server_ArrowTarget *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        if (const auto *card = dynamic_cast<Server_Card *>(target)) {
            cmd.set_target_player_id(card->getZone()->getPlayer()->getPlayerId());
            cmd.set_target_zone(card->getZone()->getName().toStdString());
            cmd.set_target_card_id(card->getId());
        } else {
            cmd.set_target_player_id(dynamic_cast<Server_Player *>(target)->getPlayerId());
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    static int count(Server_Player *player, const char *zone, const QString &name)
    {
        int n = 0;
        for (const Server_Card *card : player->getZones().value(zone)->getCards()) {
            n += card->getName() == name ? 1 : 0;
        }
        return n;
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
};

TEST_F(PopulateTest, SupportCheck)
{
    using rules::ScriptAbility;
    const auto reasons = [](const QString &line) {
        return rules::checkAbilityLink(ScriptAbility::parse(line), false, nullptr);
    };
    EXPECT_TRUE(reasons("DB$ CopyPermanent | Populate$ True").isEmpty());
    EXPECT_TRUE(reasons("SP$ CopyPermanent | Populate$ True | TokenTapped$ True").isEmpty());
    // #2637: a populated token can enter attacking, but only for the caster.
    EXPECT_TRUE(reasons("SP$ CopyPermanent | Populate$ True | TokenTapped$ True | TokenAttacking$ True").isEmpty());
    EXPECT_TRUE(reasons("SP$ CopyPermanent | Populate$ True | TokenAttacking$ True | Controller$ Opponent")
                    .contains(QStringLiteral("param:CopyPermanent.TokenAttacking")));
    EXPECT_FALSE(reasons("SP$ CopyPermanent | Populate$ True | PumpKeywords$ Haste").isEmpty());
    EXPECT_FALSE(reasons("SP$ CopyPermanent | Populate$ True | Defined$ Self").isEmpty());
    // Without Populate$ nothing says what is copied.
    EXPECT_FALSE(reasons("DB$ CopyPermanent | TokenTapped$ True").isEmpty());

    const QString ranks = realScript("g/growing_ranks.txt");
    if (ranks.isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    for (const QString &line : ranks.split('\n')) {
        if (line.startsWith("SVar:DBCopy:")) {
            EXPECT_TRUE(reasons(line.section(':', 2).trimmed()).isEmpty()) << line.toStdString();
        }
    }
}

TEST_F(PopulateTest, RootbornDefensesCopiesTheOnlyCreatureTokenAndUndoRemovesIt)
{
    if (realScript("r/rootborn_defenses.txt").isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    token(players[0], "Test Treasure Token", "c_a_test_treasure", QString());
    token(players[0], "Test Saproling Token", "g_1_1_test_saproling");
    token(players[1], "Test Saproling Token", "g_1_1_test_saproling"); // the opponent's token is never a choice
    Server_Card *spell = put(players[0], "Rootborn Defenses", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Saproling Token"), 2);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Treasure Token"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Saproling Token"), 1);
    const Server_Card *made = players[0]->getZones().value(ZoneNames::TABLE)->getCards().last();
    EXPECT_EQ(made->getTokenScript(), QString("g_1_1_test_saproling"));
    EXPECT_TRUE(made->getCopyOf().isEmpty());
    EXPECT_EQ(made->getPT(), QString("1/1"));
    const rules::CardFacts facts = serverrules::factsOf(server.library, made, true);
    EXPECT_TRUE(facts.isToken);
    EXPECT_TRUE(facts.types.contains("Saproling"));
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Saproling Token"), 1);
}

TEST_F(PopulateTest, NoCreatureTokenMeansNothingHappens)
{
    startGame();
    put(players[0], "Test Bear", ZoneNames::TABLE);
    token(players[0], "Test Treasure Token", "c_a_test_treasure", QString());
    Server_Card *spell = put(players[0], "Test Populator", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::TABLE)->getCards().size(), 2);
}

TEST_F(PopulateTest, ChoosesAmongTokensAndCopiesACopyToken)
{
    startGame();
    token(players[0], "Test Saproling Token", "g_1_1_test_saproling");
    Server_Card *copyToken = token(players[0], "Test Bear", QString(), "2/2");
    copyToken->setCopyOf("Test Bear"); // a token that is a copy of Test Bear (an earlier CopyPermanent)

    const EffectHandler *handler = EffectHandlerRegistry::instance().find("CopyPermanent");
    ASSERT_NE(handler, nullptr);
    const rules::ScriptAbility link =
        rules::ScriptAbility::parse("SP$ CopyPermanent | Populate$ True | TokenTapped$ True");
    QList<Server_Player *> live = {players[0], players[1]};
    EffectPlanContext ctx;
    ctx.game = game;
    ctx.caster = players[0];
    ctx.library = &server.library;
    ctx.players = live;
    PromptSpec seen;
    ctx.ask = [&](const PromptSpec &spec, QStringList &keys) {
        seen = spec;
        for (const PromptOption &option : spec.options) {
            if (option.cardId == copyToken->getId()) {
                keys = {option.key};
            }
        }
        return true;
    };
    EffectPlan plan;
    ASSERT_EQ(handler->plan(link, ctx, plan).toStdString(), std::string());
    ASSERT_EQ(seen.options.size(), 2);
    ASSERT_EQ(plan.effects.size(), 1);
    GameEventStorage ges;
    QList<ResolveUndoStep> steps;
    plan.effects.first()->execute(ges, steps);
    ASSERT_EQ(steps.size(), 1);
    ASSERT_EQ(steps.first().createdTokenIds.size(), 1);
    const Server_Card *made =
        players[0]->getZones().value(ZoneNames::TABLE)->getCard(steps.first().createdTokenIds.first());
    ASSERT_NE(made, nullptr);
    EXPECT_EQ(made->getName(), QString("Test Bear"));
    EXPECT_EQ(made->getCopyOf(), QString("Test Bear"));
    EXPECT_TRUE(made->getTokenScript().isEmpty());
    EXPECT_TRUE(made->getTapped());
    EXPECT_TRUE(serverrules::factsOf(server.library, made, true).isToken);
}

TEST_F(PopulateTest, AScriptlessTokenLeavesPopulateManual)
{
    startGame();
    token(players[0], "Test Saproling Token", "g_1_1_test_saproling");
    token(players[0], "Mystery Token", QString());
    Server_Card *spell = put(players[0], "Test Populator", ZoneNames::STACK);
    GameEventStorage ges;
    EXPECT_NE(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Saproling Token"), 1);
}

} // namespace
