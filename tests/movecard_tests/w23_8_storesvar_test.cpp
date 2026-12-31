/** @file w23_8_storesvar_test.cpp
 *  @brief Behavioral tests for StoreSVar: plan(), CardEffectResolver::resolve()/undo() across Number and CountSVar
 *         (Plus/Minus/Times), chained links reading the stored SVar, and runtime refusal cases.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/effect_support_board_eval.h"
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (this test is in grouped-tests.cmake).

namespace
{

class FixedRng : public RNG_Abstract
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
    {"num", "Name:Store Number Spell\nManaCost:G\nTypes:Sorcery\n"
            "A:SP$ StoreSVar | SVar$ X | Type$ Number | Expression$ 5 | SubAbility$ DBLife\n"
            "SVar:X:Number$0\n"
            "SVar:DBLife:DB$ GainLife | LifeAmount$ X\n"},
    {"chain", "Name:Store Chain Spell\nManaCost:1 G\nTypes:Sorcery\n"
              "A:SP$ StoreSVar | SVar$ X | Type$ CountSVar | Expression$ Base/Plus.3 | SubAbility$ DBMul\n"
              "SVar:Base:Count$Valid Creature.YouCtrl\n"
              "SVar:X:Number$0\n"
              "SVar:Y:Number$0\n"
              "SVar:Z:Number$0\n"
              "SVar:DBMul:DB$ StoreSVar | SVar$ Y | Type$ CountSVar | Expression$ X/Times.2 | SubAbility$ DBSub\n"
              "SVar:DBSub:DB$ StoreSVar | SVar$ Z | Type$ CountSVar | Expression$ Y/Minus.4 | SubAbility$ DBLife\n"
              "SVar:DBLife:DB$ GainLife | LifeAmount$ Z\n"},
    {"self", "Name:Store Self Update Spell\nManaCost:U\nTypes:Sorcery\n"
             "A:SP$ StoreSVar | SVar$ X | Type$ Number | Expression$ 2 | SubAbility$ DBInc\n"
             "SVar:X:Number$0\n"
             "SVar:DBInc:DB$ StoreSVar | SVar$ X | Type$ CountSVar | Expression$ X/Plus.4 | SubAbility$ DBDraw\n"
             "SVar:DBDraw:DB$ Draw | NumCards$ X\n"},
    {"solo", "Name:Store Solo Spell\nManaCost:U\nTypes:Sorcery\n"
             "A:SP$ StoreSVar | SVar$ X | Type$ Number | Expression$ 3\n"
             "SVar:X:Number$0\n"},
    {"cnt", "Name:Store Count Spell\nManaCost:G\nTypes:Sorcery\n"
            "A:SP$ StoreSVar | SVar$ X | Type$ Count | Expression$ Base | SubAbility$ DBLife\n"
            "SVar:Base:Count$Valid Creature.YouCtrl\n"
            "SVar:X:Number$0\n"
            "SVar:DBLife:DB$ GainLife | LifeAmount$ X\n"},
    {"cntlit", "Name:Store Count Literal Spell\nManaCost:G\nTypes:Sorcery\n"
               "A:SP$ StoreSVar | SVar$ X | Type$ Count | Expression$ 3 | SubAbility$ DBLife\n"
               "SVar:X:Number$0\n"
               "SVar:DBLife:DB$ GainLife | LifeAmount$ X\n"},
    {"calc", "Name:Store Calc Spell\nManaCost:G\nTypes:Sorcery\n"
             "A:SP$ StoreSVar | SVar$ P | Type$ Calculate | Expression$ Base/Plus.Base | SubAbility$ DBM\n"
             "SVar:Base:Count$Valid Creature.YouCtrl\n"
             "SVar:P:Number$0\n"
             "SVar:M:Number$0\n"
             "SVar:T:Number$0\n"
             "SVar:DBM:DB$ StoreSVar | SVar$ M | Type$ Calculate | Expression$ P/Minus.1 | SubAbility$ DBT\n"
             "SVar:DBT:DB$ StoreSVar | SVar$ T | Type$ Calculate | Expression$ M/Times.Base | SubAbility$ DBLife\n"
             "SVar:DBLife:DB$ GainLife | LifeAmount$ T\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Store Number Spell", "main");
    deck.addCard("Store Chain Spell", "main");
    deck.addCard("Store Self Update Spell", "main");
    deck.addCard("Store Solo Spell", "main");
    deck.addCard("Store Count Spell", "main");
    deck.addCard("Store Count Literal Spell", "main");
    deck.addCard("Store Calc Spell", "main");
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class StoreSvarResolveTest : public ::testing::Test
{
protected:
    FixedRng testRng;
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
        keepAllOpeningHands(game);
    }

    static Server_Card *put(Server_Player *player, const QString &name, const char *zone)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *to = player->getZones().value(zone);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                const QList<Server_Card *> before = to->getCards();
                CardToMove move;
                move.set_card_id(i);
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, to, 0, 0), Response::RespOk);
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

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }
};

} // namespace

TEST_F(StoreSvarResolveTest, NumberStoreFeedsSubsequentLinkAndUndoReverts)
{
    startGame();
    Server_Card *spell = put(players[0], QStringLiteral("Store Number Spell"), ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 45);
    EXPECT_EQ(spell->getZone()->getName(), QLatin1String(ZoneNames::GRAVE));

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
    EXPECT_EQ(spell->getZone()->getName(), QLatin1String(ZoneNames::STACK));
}

TEST_F(StoreSvarResolveTest, CountSvarPlusTimesMinusChainResolvesAndUndoes)
{
    startGame();
    ASSERT_NE(put(players[0], QStringLiteral("Test Bear"), ZoneNames::TABLE), nullptr);
    ASSERT_NE(put(players[0], QStringLiteral("Test Bear"), ZoneNames::TABLE), nullptr);
    // Base = 2 -> X = 2 + 3 = 5 -> Y = 5 * 2 = 10 -> Z = 10 - 4 = 6 -> GainLife Z (+6)
    Server_Card *spell = put(players[0], QStringLiteral("Store Chain Spell"), ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 46);

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
    EXPECT_EQ(spell->getZone()->getName(), QLatin1String(ZoneNames::STACK));
}

TEST_F(StoreSvarResolveTest, SelfUpdateStoreFeedsDrawAndUndoes)
{
    startGame();
    const int handBefore = players[0]->getZones().value(ZoneNames::HAND)->getCards().size();
    Server_Card *spell = put(players[0], QStringLiteral("Store Self Update Spell"), ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::HAND)->getCards().size(), handBefore + 6);

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::HAND)->getCards().size(), handBefore);
}

TEST_F(StoreSvarResolveTest, SoloStoreResolvesAndUndoesCleanly)
{
    startGame();
    Server_Card *spell = put(players[0], QStringLiteral("Store Solo Spell"), ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(spell->getZone()->getName(), QLatin1String(ZoneNames::GRAVE));

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(spell->getZone()->getName(), QLatin1String(ZoneNames::STACK));
}

TEST_F(StoreSvarResolveTest, PlanDirectSuccessAndRuntimeRefusals)
{
    const EffectHandler *handler = EffectHandlerRegistry::instance().find(QStringLiteral("StoreSVar"));
    ASSERT_NE(handler, nullptr);
    EXPECT_EQ(handler->family(), QStringLiteral("StoreSVar"));

    startGame();
    Server_Card *spell = put(players[0], QStringLiteral("Store Number Spell"), ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);

    // When ctx.svars is null, plan() falls back to serverrules::printedFaceOf(*ctx.library, ctx.spell).
    EffectPlanContext ctx;
    ctx.game = game;
    ctx.caster = players[0];
    ctx.library = &server.library;
    ctx.spell = spell;
    EffectPlan plan;
    EXPECT_TRUE(handler
                    ->plan(rules::ScriptAbility::parse(
                               QStringLiteral("DB$ StoreSVar | SVar$ X | Type$ Number | Expression$ -4")),
                           ctx, plan)
                    .isEmpty());
    ASSERT_NE(ctx.svars, nullptr);
    EXPECT_EQ(ctx.svars->value(QStringLiteral("X")), QStringLiteral("Number$-4"));
    int evalOut = 0;
    EXPECT_TRUE(effectsupport::evalAmount(QStringLiteral("X"), ctx, &evalOut));
    EXPECT_EQ(evalOut, -4);

    // Undo hooks are safe no-ops.
    ResolveUndoStep step;
    EXPECT_TRUE(handler->checkUndo(game, step).isEmpty());
    GameEventStorage undoGes;
    handler->undo(game, step, undoGes);

    // Refusal cases: empty/invalid SVar name, non-integer Number, malformed/uncomputable CountSVar, unknown Type.
    const QMap<QString, QString> badSvars{
        {QStringLiteral("Bad"), QStringLiteral("Count$NoSuchCount")},
    };
    EffectPlanContext badCtx;
    badCtx.game = game;
    badCtx.caster = players[0];
    badCtx.library = &server.library;
    badCtx.svars = &badSvars;

    EXPECT_FALSE(
        handler
            ->plan(rules::ScriptAbility::parse(QStringLiteral("DB$ StoreSVar | SVar$ | Type$ Number | Expression$ 1")),
                   badCtx, plan)
            .isEmpty());
    EXPECT_FALSE(handler
                     ->plan(rules::ScriptAbility::parse(
                                QStringLiteral("DB$ StoreSVar | SVar$ 1X | Type$ Number | Expression$ 1")),
                            badCtx, plan)
                     .isEmpty());
    EXPECT_FALSE(handler
                     ->plan(rules::ScriptAbility::parse(
                                QStringLiteral("DB$ StoreSVar | SVar$ X | Type$ Number | Expression$ Y")),
                            badCtx, plan)
                     .isEmpty());
    EXPECT_FALSE(handler
                     ->plan(rules::ScriptAbility::parse(
                                QStringLiteral("DB$ StoreSVar | SVar$ X | Type$ CountSVar | Expression$ Bad")),
                            badCtx, plan)
                     .isEmpty());
    EXPECT_FALSE(handler
                     ->plan(rules::ScriptAbility::parse(QStringLiteral(
                                "DB$ StoreSVar | SVar$ X | Type$ CountSVar | Expression$ Missing/Plus.1")),
                            badCtx, plan)
                     .isEmpty());
    EXPECT_FALSE(handler
                     ->plan(rules::ScriptAbility::parse(
                                QStringLiteral("DB$ StoreSVar | SVar$ X | Type$ CountSVar | Expression$ Bad/Plus.1")),
                            badCtx, plan)
                     .isEmpty());
    EXPECT_FALSE(handler
                     ->plan(rules::ScriptAbility::parse(
                                QStringLiteral("DB$ StoreSVar | SVar$ X | Type$ Calculate | Expression$ Bad/Plus.1")),
                            badCtx, plan)
                     .isEmpty());
    EXPECT_EQ(badCtx.svars, &badSvars);
}

TEST_F(StoreSvarResolveTest, CountStoreFeedsGainLife)
{
    startGame();
    ASSERT_NE(put(players[0], QStringLiteral("Test Bear"), ZoneNames::TABLE), nullptr);
    ASSERT_NE(put(players[0], QStringLiteral("Test Bear"), ZoneNames::TABLE), nullptr);
    Server_Card *spell = put(players[0], QStringLiteral("Store Count Spell"), ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 42);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
}

TEST_F(StoreSvarResolveTest, CountIntegerLiteralStoresAtRuntime)
{
    startGame();
    Server_Card *spell = put(players[0], QStringLiteral("Store Count Literal Spell"), ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 43);
}

TEST_F(StoreSvarResolveTest, CalculatePlusMinusTimesChain)
{
    startGame();
    for (int i = 0; i < 3; ++i) {
        ASSERT_NE(put(players[0], QStringLiteral("Test Bear"), ZoneNames::TABLE), nullptr);
    }
    // Base = 3 -> P = 3 + 3 = 6 -> M = 6 - 1 = 5 -> T = 5 * 3 = 15
    Server_Card *spell = put(players[0], QStringLiteral("Store Calc Spell"), ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 55);
}

TEST_F(StoreSvarResolveTest, TargetedStoreNeedsATarget)
{
    const EffectHandler *handler = EffectHandlerRegistry::instance().find(QStringLiteral("StoreSVar"));
    ASSERT_NE(handler, nullptr);
    startGame();
    Server_Card *bear = put(players[0], QStringLiteral("Test Bear"), ZoneNames::TABLE);
    Server_Card *spell = put(players[0], QStringLiteral("Store Number Spell"), ZoneNames::STACK);
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(spell, nullptr);
    const QMap<QString, QString> svars{{QStringLiteral("T"), QStringLiteral("Targeted$CardPower")}};
    const rules::ScriptAbility link =
        rules::ScriptAbility::parse(QStringLiteral("DB$ StoreSVar | SVar$ X | Type$ Targeted | Expression$ T"));
    EffectPlan plan;

    EffectPlanContext none;
    none.game = game;
    none.caster = players[0];
    none.library = &server.library;
    none.spell = spell;
    none.svars = &svars;
    EXPECT_FALSE(handler->plan(link, none, plan).isEmpty());
    EXPECT_EQ(none.svars, &svars); // refused: nothing stored

    EffectPlanContext withTarget = none;
    withTarget.targeted = true;
    withTarget.targetCard = bear;
    withTarget.targetController = players[0];
    EXPECT_TRUE(handler->plan(link, withTarget, plan).isEmpty());
    ASSERT_NE(withTarget.svars, nullptr);
    EXPECT_EQ(withTarget.svars->value(QStringLiteral("X")), QStringLiteral("Number$2"));
}
