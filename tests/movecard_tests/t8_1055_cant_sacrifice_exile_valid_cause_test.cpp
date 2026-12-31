/** @file t8_1055_cant_sacrifice_exile_valid_cause_test.cpp
 *  @brief TRAIN-T8-1055-CANT-SACRIFICE-EXILE-VALID-CAUSE: Focused slice tests
 *         Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_cant_actions.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "movecard_test_fixture.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

using movecard_test::QuietRng;

using movecard_test::QuietUserInterface;

using movecard_test::ScriptedServer;

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"master", "Name:Test Master\nManaCost:3 U\nTypes:Legendary Enchantment\n"
               "S:Mode$ CantSacrifice | ValidCard$ Creature.YouCtrl+token | ValidCause$ Triggered.YouCtrl | "
               "ForCost$ False | Description$ x\n"
               "S:Mode$ CantExile | ValidCard$ Creature.YouCtrl+token | ValidCause$ Triggered.YouCtrl | "
               "ForCost$ False | Description$ x\n"},
    {"maker", "Name:Test Maker\nManaCost:1\nTypes:Sorcery\nA:SP$ Token | TokenScript$ w_1_1_test | TokenAmount$ 1\n"},
    {"sacrificer", "Name:Test Sacrificer\nManaCost:2\nTypes:Artifact\n"
                   "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigSac\n"
                   "SVar:TrigSac:DB$ Sacrifice | Defined$ You | SacValid$ Creature | Amount$ 1\n"},
    {"sweeper", "Name:Test Sweeper\nManaCost:2\nTypes:Artifact\n"
                "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigAll\n"
                "SVar:TrigAll:DB$ SacrificeAll | ValidCards$ Creature.YouCtrl\n"},
    {"exiler", "Name:Test Exiler\nManaCost:2\nTypes:Artifact\n"
               "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigExile\n"
               "SVar:TrigExile:DB$ ChangeZoneAll | ChangeType$ Creature.YouCtrl | Origin$ Battlefield | "
               "Destination$ Exile\n"},
    {"selfmaker", "Name:Test Selfmaker\nManaCost:1\nTypes:Sorcery\n"
                  "A:SP$ Token | TokenScript$ w_1_1_selfsac | TokenAmount$ 1\n"},
    {"selfexiler", "Name:Test Selfexiler\nManaCost:2\nTypes:Artifact\n"
                   "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigExile\n"
                   "SVar:TrigExile:DB$ ChangeZone | Origin$ Battlefield | Destination$ Exile | "
                   "Defined$ Valid Creature.token+YouCtrl\n"},
    {"actmaker", "Name:Test Actmaker\nManaCost:1\nTypes:Sorcery\n"
                 "A:SP$ Token | TokenScript$ w_1_1_actsac | TokenAmount$ 1\n"},
    {"spellsweep", "Name:Test Spell Sweep\nManaCost:2\nTypes:Sorcery\n"
                   "A:SP$ SacrificeAll | ValidCards$ Creature.YouCtrl\n"},
    {"brood", "Name:Test Brood\nManaCost:2\nTypes:Artifact\n"
              "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigToken\n"
              "SVar:TrigToken:DB$ Token | TokenScript$ rg_1_1_devour | TokenAmount$ 1\n"},
    {"broodsweep", "Name:Test Brood Sweep\nManaCost:2\nTypes:Artifact\n"
                   "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigToken\n"
                   "SVar:TrigToken:DB$ Token | TokenScript$ rg_1_1_devour | TokenAmount$ 1 | SubAbility$ DBAll\n"
                   "SVar:DBAll:DB$ SacrificeAll | ValidCards$ Creature.YouCtrl\n"},
    {"reanimator", "Name:Test Reanimator\nManaCost:2\nTypes:Artifact\n"
                   "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigBack\n"
                   "SVar:TrigBack:DB$ ChangeZone | Defined$ ValidGraveyard Creature.YouOwn | Origin$ Graveyard | "
                   "Destination$ Battlefield\n"},
    {"devourer", "Name:Test Devourer\nManaCost:3 R\nTypes:Creature Dragon\nPT:1/1\nK:Devour:2\n"},
    {"broodspell", "Name:Test Brood Spell\nManaCost:1\nTypes:Sorcery\n"
                   "A:SP$ Token | TokenScript$ rg_1_1_devour | TokenAmount$ 1\n"},
    {"saclock", "Name:Test Sac Lock\nManaCost:2\nTypes:Enchantment\n"
                "S:Mode$ CantSacrifice | ValidCard$ Creature.YouCtrl+token | Description$ x\n"},
    {"exilelock", "Name:Test Exile Lock\nManaCost:2\nTypes:Enchantment\n"
                  "S:Mode$ CantExile | ValidCard$ Creature.YouCtrl+token | ValidCause$ Triggered.YouCtrl | "
                  "ForCost$ False | Description$ x\n"},
    {"eotexile", "Name:Test Eot Exile\nManaCost:1\nTypes:Sorcery\nA:SP$ Token | TokenScript$ w_1_1_test | "
                 "TokenAmount$ 1 | AtEOT$ Exile\n"},
    {"eotsac", "Name:Test Eot Sac\nManaCost:1\nTypes:Sorcery\nA:SP$ Token | TokenScript$ w_1_1_test | "
               "TokenAmount$ 1 | AtEOT$ Sacrifice\n"},
    {"eotcombat", "Name:Test Eot Combat\nManaCost:1\nTypes:Sorcery\nA:SP$ Token | TokenScript$ w_1_1_test | "
                  "TokenAmount$ 1 | AtEOT$ ExileCombat\n"},
    {"sorceryexile", "Name:Test Sorcery Exile\nManaCost:1\nTypes:Sorcery\n"
                     "A:SP$ ChangeZoneAll | ChangeType$ Creature.YouCtrl | Origin$ Battlefield | "
                     "Destination$ Exile\n"},
    {"void", "Name:Test Void\nManaCost:1 W\nTypes:Enchantment\n"
             "R:Event$ Moved | ValidCard$ Card | Destination$ Graveyard | ReplaceWith$ Exile\n"
             "SVar:Exile:DB$ ChangeZone | Defined$ ReplacedCard | Origin$ All | Destination$ Exile\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (const char *name :
         {"Test Master",      "Test Maker",     "Test Sacrificer",  "Test Sweeper",     "Test Exiler",
          "Test Spell Sweep", "Test Selfmaker", "Test Actmaker",    "Test Selfexiler",  "Test Sac Lock",
          "Test Exile Lock",  "Test Eot Exile", "Test Eot Sac",     "Test Eot Combat",  "Test Sorcery Exile",
          "Test Void",        "Test Brood",     "Test Brood Sweep", "Test Brood Spell", "Test Reanimator",
          "Test Devourer"}) {
        deck.addCard(name, "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T81055CantSacrificeExileValidCauseTest : public ::testing::Test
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
        server.library.addTokenScript(
            "w_1_1_test", "Name:Test Soldier Token\nColors:white\nTypes:Creature Soldier\nPT:1/1\nOracle:\n");
        server.library.addTokenScript("rg_1_1_devour", "Name:Test Devour Token\nColors:red,green\n"
                                                       "Types:Creature Dragon\nPT:1/1\nK:Devour:2\nOracle:\n");
        server.library.addScript("devour_token", "Name:Test Devour Token\nColors:red,green\n"
                                                 "Types:Creature Dragon\nPT:1/1\nK:Devour:2\n");
        server.library.addTokenScript(
            "w_1_1_selfsac",
            "Name:Test Selfsac Token\nColors:white\nTypes:Creature Soldier\nPT:1/1\n"
            "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigMake\n"
            "SVar:TrigMake:DB$ Token | TokenScript$ w_1_1_test | TokenAmount$ 1 | SubAbility$ DBSac\n"
            "SVar:DBSac:DB$ Sacrifice | Defined$ Self\n"
            "Oracle:\n");
        server.library.addTokenScript("w_1_1_actsac",
                                      "Name:Test Actsac Token\nColors:white\nTypes:Creature Soldier\nPT:1/1\n"
                                      "A:AB$ Token | Cost$ 0 | TokenScript$ w_1_1_test | TokenAmount$ 1 | "
                                      "SubAbility$ DBSac\n"
                                      "SVar:DBSac:DB$ Sacrifice | Defined$ Self\n"
                                      "Oracle:\n");
        server.library.addScript("actsac_token", "Name:Test Actsac Token\nTypes:Creature Soldier\nPT:1/1\n"
                                                 "A:AB$ Token | Cost$ 0 | TokenScript$ w_1_1_test | TokenAmount$ 1 | "
                                                 "SubAbility$ DBSac\n"
                                                 "SVar:DBSac:DB$ Sacrifice | Defined$ Self\n");
        server.library.addScript(
            "selfsac_token",
            "Name:Test Selfsac Token\nTypes:Creature Soldier\nPT:1/1\n"
            "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigMake\n"
            "SVar:TrigMake:DB$ Token | TokenScript$ w_1_1_test | TokenAmount$ 1 | SubAbility$ DBSac\n"
            "SVar:DBSac:DB$ Sacrifice | Defined$ Self\n");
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

    /// A fresh token on @p player's battlefield, made by resolving a real Token spell.
    Server_Card *makeToken(Server_Player *player)
    {
        const QList<Server_Card *> before = zone(player, ZoneNames::TABLE)->getCards();
        Server_Card *maker = put(player, "Test Maker", ZoneNames::STACK);
        GameEventStorage ges;
        EXPECT_EQ(resolve(player, maker, ges), Response::RespOk) << noticeText(ges).toStdString();
        for (Server_Card *c : zone(player, ZoneNames::TABLE)->getCards()) {
            if (!before.contains(c)) {
                return c;
            }
        }
        ADD_FAILURE() << "no token made";
        return nullptr;
    }

    static bool onTable(Server_Player *player, const Server_Card *card)
    {
        return zone(player, ZoneNames::TABLE)->getCards().contains(const_cast<Server_Card *>(card));
    }

    /// Puts @p source on the table and resolves its upkeep trigger for player 0.
    Response::ResponseCode runUpkeepTrigger(const char *source, GameEventStorage &ges)
    {
        put(players[0], source);
        game->setActivePlayer(0);
        game->setActivePhase(1); // upkeep
        const QList<Server_Card *> stack = zone(players[0], ZoneNames::STACK)->getCards();
        EXPECT_EQ(stack.size(), 1);
        return stack.isEmpty() ? Response::RespInvalidCommand : resolve(players[0], stack.last(), ges);
    }

    Response::ResponseCode answer(const QList<int> &options, GameEventStorage &ges)
    {
        const PendingResolve *prompt = game->getPendingResolve();
        EXPECT_NE(prompt, nullptr);
        Command_PromptResponse cmd;
        cmd.set_prompt_id(prompt ? prompt->promptId : 0);
        for (int option : options) {
            cmd.add_option(option);
        }
        ResponseContainer rc(0);
        return players[0]->cmdPromptResponse(cmd, rc, ges);
    }

    static Server_Card *named(Server_Player *player, const QString &name)
    {
        for (Server_Card *card : zone(player, ZoneNames::TABLE)->getCards()) {
            if (card->getName() == name) {
                return card;
            }
        }
        return nullptr;
    }

    static int p1p1(Server_Card *card)
    {
        return card->getCounter(card->counterIdForType(QStringLiteral("+1/+1")));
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
};

// CR 614.1: a token's own devour is a replacement effect, not the trigger that makes the token (The Master, Multiplied
// with Dragon Broodmother): the creature tokens can be devoured, and one undo takes all of it back.
TEST_F(T81055CantSacrificeExileValidCauseTest, ATokenATriggerMakesDevoursCoveredTokens)
{
    startGame();
    put(players[0], "Test Master");
    Server_Card *token = makeToken(players[0]);
    ASSERT_NE(token, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(runUpkeepTrigger("Test Brood", ges), Response::RespOk) << noticeText(ges).toStdString();
    const PendingResolve *prompt = game->getPendingResolve();
    ASSERT_NE(prompt, nullptr) << "the token is offered to devour";
    ASSERT_EQ(prompt->spec.options.size(), 1);
    EXPECT_EQ(prompt->spec.options[0].cardId, token->getId());
    GameEventStorage answered;
    ASSERT_EQ(answer({0}, answered), Response::RespOk) << noticeText(answered).toStdString();
    EXPECT_EQ(named(players[0], "Test Soldier Token"), nullptr) << "devoured";
    Server_Card *dragon = named(players[0], "Test Devour Token");
    ASSERT_NE(dragon, nullptr);
    EXPECT_EQ(p1p1(dragon), 2);
    EXPECT_FALSE(game->isResolvingTriggered());

    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk) << noticeText(undone).toStdString();
    EXPECT_NE(named(players[0], "Test Soldier Token"), nullptr);
    EXPECT_EQ(named(players[0], "Test Devour Token"), nullptr);
}

// The same for a card the trigger puts onto the battlefield instead of a token it makes.
TEST_F(T81055CantSacrificeExileValidCauseTest, ACardATriggerPutsOntoTheBattlefieldDevoursCoveredTokens)
{
    startGame();
    put(players[0], "Test Master");
    ASSERT_NE(makeToken(players[0]), nullptr);
    ASSERT_NE(put(players[0], "Test Devourer", ZoneNames::GRAVE), nullptr);
    GameEventStorage ges;
    ASSERT_EQ(runUpkeepTrigger("Test Reanimator", ges), Response::RespOk) << noticeText(ges).toStdString();
    const PendingResolve *prompt = game->getPendingResolve();
    ASSERT_NE(prompt, nullptr) << "the token is offered to devour";
    ASSERT_EQ(prompt->spec.options.size(), 1);
    GameEventStorage answered;
    ASSERT_EQ(answer({0}, answered), Response::RespOk) << noticeText(answered).toStdString();
    EXPECT_EQ(named(players[0], "Test Soldier Token"), nullptr) << "devoured";
    Server_Card *devourer = named(players[0], "Test Devourer");
    ASSERT_NE(devourer, nullptr);
    EXPECT_EQ(p1p1(devourer), 2);
}

// Only the enter replacement is free of the trigger: what the trigger itself sacrifices afterwards is still stopped.
TEST_F(T81055CantSacrificeExileValidCauseTest, TheTriggersOwnSacrificeAfterTheDevourIsStillStopped)
{
    startGame();
    put(players[0], "Test Master");
    ASSERT_NE(makeToken(players[0]), nullptr);
    Server_Card *bear = put(players[0], "Test Bear");
    GameEventStorage ges;
    ASSERT_EQ(runUpkeepTrigger("Test Brood Sweep", ges), Response::RespOk) << noticeText(ges).toStdString();
    const PendingResolve *prompt = game->getPendingResolve();
    ASSERT_NE(prompt, nullptr);
    EXPECT_EQ(prompt->spec.options.size(), 2) << "the token and the bear";
    GameEventStorage answered;
    ASSERT_EQ(answer({}, answered), Response::RespOk) << noticeText(answered).toStdString();
    EXPECT_NE(named(players[0], "Test Soldier Token"), nullptr) << "a triggered ability can't take it";
    EXPECT_NE(named(players[0], "Test Devour Token"), nullptr) << "nor the token it made";
    EXPECT_FALSE(onTable(players[0], bear)) << "the nontoken creature is sacrificed";
}

// A spell that makes the token was never a triggered cause.
TEST_F(T81055CantSacrificeExileValidCauseTest, ATokenASpellMakesDevoursCoveredTokens)
{
    startGame();
    put(players[0], "Test Master");
    ASSERT_NE(makeToken(players[0]), nullptr);
    Server_Card *spell = put(players[0], "Test Brood Spell", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << noticeText(ges).toStdString();
    ASSERT_NE(game->getPendingResolve(), nullptr);
    GameEventStorage answered;
    ASSERT_EQ(answer({0}, answered), Response::RespOk) << noticeText(answered).toStdString();
    EXPECT_EQ(named(players[0], "Test Soldier Token"), nullptr) << "devoured";
    ASSERT_NE(named(players[0], "Test Devour Token"), nullptr);
    EXPECT_EQ(p1p1(named(players[0], "Test Devour Token")), 2);
}

TEST_F(T81055CantSacrificeExileValidCauseTest, TriggeredSacrificeOfOnlyTokensDoesNothing)
{
    startGame();
    put(players[0], "Test Master");
    Server_Card *token = makeToken(players[0]);
    ASSERT_NE(token, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(runUpkeepTrigger("Test Sacrificer", ges), Response::RespOk) << noticeText(ges).toStdString();
    EXPECT_TRUE(onTable(players[0], token)) << "a triggered ability can't make you sacrifice the token";
}

TEST_F(T81055CantSacrificeExileValidCauseTest, TriggeredSacrificeStillTakesANontokenCreature)
{
    startGame();
    put(players[0], "Test Master");
    Server_Card *token = makeToken(players[0]);
    Server_Card *bear = put(players[0], "Test Bear");
    GameEventStorage ges;
    ASSERT_EQ(runUpkeepTrigger("Test Sacrificer", ges), Response::RespOk) << noticeText(ges).toStdString();
    EXPECT_TRUE(onTable(players[0], token));
    EXPECT_FALSE(onTable(players[0], bear)) << "the nontoken creature is sacrificed";
}

TEST_F(T81055CantSacrificeExileValidCauseTest, TriggeredSacrificeAllSkipsTokens)
{
    startGame();
    Server_Card *token = makeToken(players[0]);
    Server_Card *master = put(players[0], "Test Master");
    Server_Card *bear = put(players[0], "Test Bear");
    GameEventStorage ges;
    ASSERT_EQ(runUpkeepTrigger("Test Sweeper", ges), Response::RespOk) << noticeText(ges).toStdString();
    EXPECT_TRUE(onTable(players[0], token));
    EXPECT_TRUE(onTable(players[0], master)) << "not a creature";
    EXPECT_FALSE(onTable(players[0], bear));
}

TEST_F(T81055CantSacrificeExileValidCauseTest, TriggeredExileSkipsTokens)
{
    startGame();
    Server_Card *token = makeToken(players[0]);
    put(players[0], "Test Master");
    Server_Card *bear = put(players[0], "Test Bear");
    GameEventStorage ges;
    ASSERT_EQ(runUpkeepTrigger("Test Exiler", ges), Response::RespOk) << noticeText(ges).toStdString();
    EXPECT_TRUE(onTable(players[0], token));
    EXPECT_FALSE(onTable(players[0], bear));
    EXPECT_EQ(zone(players[0], ZoneNames::EXILE)->getCards().size(), 1) << "only the bear";
}

TEST_F(T81055CantSacrificeExileValidCauseTest, TriggeredChangeZoneExileOfATokenIsRefused)
{
    startGame();
    put(players[0], "Test Master");
    Server_Card *token = makeToken(players[0]);
    GameEventStorage ges;
    EXPECT_NE(runUpkeepTrigger("Test Selfexiler", ges), Response::RespOk) << "the planner refuses the exile";
    EXPECT_TRUE(noticeText(ges).contains("can't be exiled by a triggered ability")) << noticeText(ges).toStdString();
    EXPECT_TRUE(onTable(players[0], token));
    EXPECT_EQ(zone(players[0], ZoneNames::EXILE)->getCards().size(), 0);
}

TEST_F(T81055CantSacrificeExileValidCauseTest, TriggeredSacrificeThisAfterABoardChangeSkipsTheToken)
{
    startGame();
    put(players[0], "Test Master");
    Server_Card *maker = put(players[0], "Test Selfmaker", ZoneNames::STACK);
    GameEventStorage g0;
    ASSERT_EQ(resolve(players[0], maker, g0), Response::RespOk) << noticeText(g0).toStdString();
    Server_Card *selfToken = nullptr;
    for (Server_Card *c : zone(players[0], ZoneNames::TABLE)->getCards()) {
        selfToken = c->getName() == "Test Selfsac Token" ? c : selfToken;
    }
    ASSERT_NE(selfToken, nullptr);
    game->setActivePlayer(0);
    game->setActivePhase(1); // upkeep
    const QList<Server_Card *> stack = zone(players[0], ZoneNames::STACK)->getCards();
    ASSERT_EQ(stack.size(), 1);
    GameEventStorage ges;
    const Response::ResponseCode result = resolve(players[0], stack.last(), ges);
    EXPECT_NE(result, Response::RespOk) << "the planner refuses a triggered sacrifice of the token";
    EXPECT_TRUE(noticeText(ges).contains("can't be sacrificed by a triggered ability"))
        << noticeText(ges).toStdString();
    EXPECT_TRUE(onTable(players[0], selfToken)) << "a triggered 'sacrifice this' can't take the token";
}

TEST_F(T81055CantSacrificeExileValidCauseTest, ActivatedSacrificeThisAfterABoardChangeIsNotRefused)
{
    startGame();
    put(players[0], "Test Master");
    Server_Card *maker = put(players[0], "Test Actmaker", ZoneNames::STACK);
    GameEventStorage g0;
    ASSERT_EQ(resolve(players[0], maker, g0), Response::RespOk) << noticeText(g0).toStdString();
    Server_Card *actToken = nullptr;
    for (Server_Card *c : zone(players[0], ZoneNames::TABLE)->getCards()) {
        actToken = c->getName() == "Test Actsac Token" ? c : actToken;
    }
    ASSERT_NE(actToken, nullptr);
    Command_ActivateAbility act;
    act.set_card_id(actToken->getId());
    act.set_ability_index(0);
    act.set_pay_cost(true);
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdActivateAbility(act, rc, ges), Response::RespOk) << noticeText(ges).toStdString();
    const QList<Server_Card *> stack = zone(players[0], ZoneNames::STACK)->getCards();
    ASSERT_EQ(stack.size(), 1);
    GameEventStorage g2;
    ASSERT_EQ(resolve(players[0], stack.last(), g2), Response::RespOk) << noticeText(g2).toStdString();
    EXPECT_FALSE(onTable(players[0], actToken)) << "an activated ability isn't a triggered cause";
}

TEST_F(T81055CantSacrificeExileValidCauseTest, ASpellStillSacrificesTheToken)
{
    startGame();
    put(players[0], "Test Master");
    Server_Card *token = makeToken(players[0]);
    Server_Card *spell = put(players[0], "Test Spell Sweep", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << noticeText(ges).toStdString();
    EXPECT_FALSE(onTable(players[0], token)) << "only a triggered ability is stopped";
}

TEST_F(T81055CantSacrificeExileValidCauseTest, ACostSacrificeIsNotStopped)
{
    startGame();
    put(players[0], "Test Master");
    Server_Card *token = makeToken(players[0]);
    EXPECT_TRUE(serverrules::canSacrifice(token, /*forCost=*/true, players[0]));
    EXPECT_TRUE(serverrules::canSacrifice(token, /*forCost=*/false, players[0])) << "not a triggered cause";
    EXPECT_FALSE(serverrules::canSacrifice(token, /*forCost=*/false, players[0], /*causeTriggered=*/true));
    EXPECT_TRUE(serverrules::canSacrifice(token, /*forCost=*/true, players[0], /*causeTriggered=*/true));
    EXPECT_FALSE(serverrules::canExile(token, players[0], /*causeTriggered=*/true));
    EXPECT_TRUE(serverrules::canExile(token, players[0], /*causeTriggered=*/false));
}

// review-G4: canSacrifice and canExile share one check (serverrules::canLeave); each reads only its own mode.
TEST_F(T81055CantSacrificeExileValidCauseTest, EachModeStopsOnlyItsOwnAction)
{
    startGame();
    Server_Card *token = makeToken(players[0]);
    put(players[0], "Test Exile Lock");
    EXPECT_FALSE(serverrules::canExile(token, players[0], /*causeTriggered=*/true));
    EXPECT_TRUE(serverrules::canSacrifice(token, /*forCost=*/false, players[0], /*causeTriggered=*/true))
        << "a CantExile does not stop a sacrifice";
    EXPECT_TRUE(serverrules::canSacrifice(token, /*forCost=*/true, players[0]));
    EXPECT_TRUE(serverrules::canLeave(token, serverrules::CantLeaveAction::Exile, /*forCost=*/true, players[0], true))
        << "costs are never stopped";
}

TEST_F(T81055CantSacrificeExileValidCauseTest, ACantSacrificeDoesNotStopAnExile)
{
    startGame();
    Server_Card *token = makeToken(players[0]);
    put(players[0], "Test Sac Lock");
    EXPECT_FALSE(serverrules::canSacrifice(token, /*forCost=*/false, players[0]));
    EXPECT_FALSE(serverrules::canSacrifice(token, /*forCost=*/true, players[0]));
    EXPECT_TRUE(serverrules::canExile(token, players[0], /*causeTriggered=*/true));
    EXPECT_TRUE(serverrules::canExile(token, players[0], /*causeTriggered=*/false));
}

TEST_F(T81055CantSacrificeExileValidCauseTest, EndStepExileDutyKeepsCoveredToken)
{
    startGame();
    put(players[0], "Test Master");
    Server_Card *maker = put(players[0], "Test Eot Exile", ZoneNames::STACK);
    GameEventStorage cast;
    ASSERT_EQ(resolve(players[0], maker, cast), Response::RespOk) << noticeText(cast).toStdString();
    Server_Card *token = nullptr;
    for (Server_Card *c : zone(players[0], ZoneNames::TABLE)->getCards()) {
        token = c->getTokenScript() == QLatin1String("w_1_1_test") ? c : token;
    }
    ASSERT_NE(token, nullptr);
    game->setActivePhase(10); // the end step: the token's AtEOT$ Exile duty comes due
    EXPECT_TRUE(onTable(players[0], token)) << "a delayed triggered ability can't exile the covered token";
    EXPECT_TRUE(zone(players[0], ZoneNames::EXILE)->getCards().isEmpty());
}

TEST_F(T81055CantSacrificeExileValidCauseTest, EndCombatExileDutyKeepsCoveredToken)
{
    startGame();
    put(players[0], "Test Master");
    game->setActivePhase(5); // combat: a token with AtEOT$ ExileCombat is made in combat
    Server_Card *maker = put(players[0], "Test Eot Combat", ZoneNames::STACK);
    GameEventStorage cast;
    ASSERT_EQ(resolve(players[0], maker, cast), Response::RespOk) << noticeText(cast).toStdString();
    Server_Card *token = nullptr;
    for (Server_Card *c : zone(players[0], ZoneNames::TABLE)->getCards()) {
        token = c->getTokenScript() == QLatin1String("w_1_1_test") ? c : token;
    }
    ASSERT_NE(token, nullptr);
    game->setActivePhase(8); // end of combat: the duty comes due
    EXPECT_TRUE(onTable(players[0], token)) << "a delayed triggered ability can't exile the covered token";
    EXPECT_TRUE(zone(players[0], ZoneNames::EXILE)->getCards().isEmpty());
}

TEST_F(T81055CantSacrificeExileValidCauseTest, EndStepSacrificeDutyKeepsCoveredToken)
{
    startGame();
    put(players[0], "Test Master");
    Server_Card *maker = put(players[0], "Test Eot Sac", ZoneNames::STACK);
    GameEventStorage cast;
    ASSERT_EQ(resolve(players[0], maker, cast), Response::RespOk) << noticeText(cast).toStdString();
    Server_Card *token = nullptr;
    for (Server_Card *c : zone(players[0], ZoneNames::TABLE)->getCards()) {
        token = c->getTokenScript() == QLatin1String("w_1_1_test") ? c : token;
    }
    ASSERT_NE(token, nullptr);
    game->setActivePhase(10); // the end step: the AtEOT$ Sacrifice duty comes due
    EXPECT_TRUE(onTable(players[0], token)) << "a delayed triggered ability can't make its controller sacrifice it";
    for (const Server_Card *c : zone(players[0], ZoneNames::GRAVE)->getCards()) {
        EXPECT_NE(c->getName(), QStringLiteral("Test Soldier Token")) << "the covered token was sacrificed";
    }
}

TEST_F(T81055CantSacrificeExileValidCauseTest, NonTriggeredExileStillMovesCoveredToken)
{
    startGame();
    put(players[0], "Test Master");
    makeToken(players[0]);
    Server_Card *spell = put(players[0], "Test Sorcery Exile", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << noticeText(ges).toStdString();
    for (const Server_Card *c : zone(players[0], ZoneNames::TABLE)->getCards()) {
        EXPECT_FALSE(c->getTokenScript() == QLatin1String("w_1_1_test"))
            << "a spell's exile is not a triggered ability";
    }
}

TEST_F(T81055CantSacrificeExileValidCauseTest, SacrificeRedirectedToExileRespectsCantExile)
{
    startGame();
    put(players[0], "Test Exile Lock");
    Server_Card *token = makeToken(players[0]);
    put(players[0], "Test Void");
    GameEventStorage ges;
    ASSERT_EQ(runUpkeepTrigger("Test Sweeper", ges), Response::RespOk) << noticeText(ges).toStdString();
    EXPECT_TRUE(onTable(players[0], token)) << "CantExile stops a triggered sacrifice redirected to exile";
    EXPECT_EQ(zone(players[0], ZoneNames::EXILE)->getCards().size(), 0);
}

TEST_F(T81055CantSacrificeExileValidCauseTest, UndoRestoresTheTriggeredMoves)
{
    startGame();
    Server_Card *token = makeToken(players[0]);
    put(players[0], "Test Master");
    Server_Card *bear = put(players[0], "Test Bear");
    const int graveBefore = zone(players[0], ZoneNames::GRAVE)->getCards().size(); // the spent Token spell
    GameEventStorage ges;
    ASSERT_EQ(runUpkeepTrigger("Test Sweeper", ges), Response::RespOk) << noticeText(ges).toStdString();
    ASSERT_FALSE(onTable(players[0], bear));
    ASSERT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), graveBefore + 1);
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_TRUE(onTable(players[0], token));
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), graveBefore);
    EXPECT_TRUE(onTable(players[0], bear));
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 4) << "token, master, bear, sweeper";
}

TEST(T81055CantSacrificeParser, TriggeredCauseNeedsForCostFalse)
{
    auto reasons = [](const char *line) {
        rules::CardFace face;
        return rules::checkStaticLine(face, rules::ScriptAbility::parse(QString::fromLatin1(line)));
    };
    EXPECT_TRUE(reasons("Mode$ CantSacrifice | ValidCard$ Creature.YouCtrl+token | ValidCause$ Triggered.YouCtrl | "
                        "ForCost$ False")
                    .isEmpty());
    EXPECT_FALSE(
        reasons("Mode$ CantSacrifice | ValidCard$ Creature.YouCtrl+token | ValidCause$ Triggered.YouCtrl").isEmpty());
    EXPECT_FALSE(
        reasons("Mode$ CantExile | ValidCard$ Creature.YouCtrl+token | ValidCause$ Triggered.YouCtrl").isEmpty());
}

} // namespace
