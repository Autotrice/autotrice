/** @file copy_permanent_test.cpp
 *  @brief Tests for CopyPermanent and Clone on the server (COPY-S1b): support check, token copies of a targeted
 *         permanent, undo, refusals (exceptions, tokens, copies), a clone becoming a copy and reading the copied
 *         script, ServerInfo_Card.copy_of. Made-up cards.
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
#include "game/server_sba.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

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
#include <libcockatrice/rules/valid_selector.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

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

const char *kScripts[][2] = {
    {"duplicate", "Name:Test Duplicate\nManaCost:1 U\nTypes:Instant\nA:SP$ CopyPermanent | ValidTgts$ Creature | "
                  "NumCopies$ 2 | TokenTapped$ True\n"},
    {"fancy",
     "Name:Test Fancy\nManaCost:1 U\nTypes:Instant\nA:SP$ CopyPermanent | ValidTgts$ Creature | PumpKeywords$ Haste\n"},
    {"mirror", "Name:Test Mirror\nManaCost:1 U\nTypes:Instant\nA:SP$ CopyPermanent | ValidTgts$ Creature | "
               "NonLegendary$ True | AddTypes$ Artifact | AddKeywords$ Haste | SetPower$ 7 | SetToughness$ 6\n"},
    {"half", "Name:Test Half\nManaCost:1 U\nTypes:Instant\nA:SP$ CopyPermanent | ValidTgts$ Creature | SetPower$ 5\n"},
    {"host", "Name:Test Host\nManaCost:1 U\nTypes:Instant\nA:SP$ CopyPermanent | ValidTgts$ Creature | "
             "Controller$ TargetedController\n"},
    {"chosen", "Name:Test Chosen\nManaCost:1 U\nTypes:Instant\n"
               "A:SP$ CopyPermanent | Defined$ Valid Creature.ChosenType | TokenTapped$ True\n"},
    {"tutor", "Name:Test Tutor\nManaCost:1 U\nTypes:Sorcery\n"
              "A:SP$ CopyPermanent | Choices$ Creature | TokenTapped$ True\n"},
    {"alias", "Name:Test Alias\nManaCost:1 U\nTypes:Instant\n"
              "A:SP$ CopyPermanent | ValidTgts$ Creature | NewName$ Test Impostor\n"},
    {"legion", "Name:Test Legion\nManaCost:2 U\nTypes:Sorcery\n"
               "A:SP$ CopyPermanent | Defined$ Valid Creature.YouCtrl+nonLegendary | TokenTapped$ True\n"},
    {"king", "Name:Test King\nManaCost:2 W\nTypes:Legendary Creature Human\nPT:3/3\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"shell", "Name:Test Shell\nManaCost:3\nTypes:Creature Shapeshifter\nPT:0/0\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Duplicate", "Test Duplicate", "Test Legion", "Test Fancy", "Test Shell", "Test Mirror", "Test King",
          "Test Half", "Test Host", "Test Chosen", "Test Tutor", "Test Alias"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 6; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class CopyTest : public ::testing::Test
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

TEST_F(CopyTest, SupportCheck)
{
    using rules::ScriptAbility;
    const auto reasons = [](const char *line) {
        return rules::checkAbilityLink(ScriptAbility::parse(line), false, nullptr);
    };
    EXPECT_TRUE(reasons("SP$ CopyPermanent | ValidTgts$ Creature | NumCopies$ 2").isEmpty());
    EXPECT_TRUE(reasons("AB$ CopyPermanent | Defined$ Self").isEmpty());
    EXPECT_TRUE(reasons("DB$ Clone | Choices$ Creature.Other | Optional$ True").isEmpty());
    EXPECT_TRUE(reasons("SP$ CopyPermanent | ValidTgts$ Creature | AddTypes$ Artifact | NonLegendary$ True").isEmpty());
    EXPECT_TRUE(reasons("SP$ CopyPermanent | ValidTgts$ Creature | AddKeywords$ Haste | SetPower$ 1 | SetToughness$ 1")
                    .isEmpty());
    // SetPower$ and SetToughness$ are separate exceptions: one side alone replaces that side.
    EXPECT_TRUE(reasons("SP$ CopyPermanent | ValidTgts$ Creature | SetPower$ 1").isEmpty());
    EXPECT_TRUE(reasons("SP$ CopyPermanent | ValidTgts$ Creature | SetToughness$ 1").isEmpty());
    // Controller$ names the player who creates the tokens: the target's controller, the parent link's target's, ...
    EXPECT_TRUE(reasons("SP$ CopyPermanent | ValidTgts$ Creature | Controller$ TargetedController").isEmpty());
    EXPECT_TRUE(reasons("SP$ CopyPermanent | ValidTgts$ Creature | Controller$ ParentTarget").isEmpty());
    EXPECT_FALSE(reasons("SP$ CopyPermanent | ValidTgts$ Creature | Controller$ Bogus").isEmpty());
    // Choices$: one matching permanent is picked and copied; a target or a Controller$ alongside it stays manual.
    EXPECT_TRUE(reasons("SP$ CopyPermanent | Choices$ Creature").isEmpty());
    EXPECT_FALSE(reasons("SP$ CopyPermanent | Choices$ Creature | ValidTgts$ Creature").isEmpty());
    EXPECT_FALSE(reasons("SP$ CopyPermanent | Choices$ Creature | Controller$ Opponent").isEmpty());
    // A Valid selector that reads an earlier ChooseType's choice is read at resolve (the check can't see the chain).
    EXPECT_TRUE(reasons("SP$ CopyPermanent | Defined$ Valid Creature.ChosenType").isEmpty());
    EXPECT_FALSE(reasons("SP$ CopyPermanent | Populate$ True | AddKeywords$ Haste").isEmpty());
    // A pump keyword with no PumpDuration$ is a permanent copy exception (t8-184).
    EXPECT_TRUE(reasons("SP$ CopyPermanent | ValidTgts$ Creature | PumpKeywords$ Haste").isEmpty());
    EXPECT_FALSE(reasons("SP$ CopyPermanent | ValidTgts$ Creature | NumCopies$ X").isEmpty());
    EXPECT_FALSE(reasons("SP$ CopyPermanent | Defined$ TriggeredCard").isEmpty());
    // P4b: Defined$ Valid <selector> with ValidTgts$ names two subjects (the arrows and the selector's cards), so the
    // copy link stays manual; without a target the selector's cards are copied.
    const QStringList tokenSubjectReasons =
        reasons("SP$ CopyPermanent | ValidTgts$ Creature | Defined$ Valid Creature.YouCtrl+token | TokenTapped$ True");
    EXPECT_FALSE(tokenSubjectReasons.isEmpty()) << tokenSubjectReasons.join(',').toStdString();
    EXPECT_TRUE(reasons("SP$ CopyPermanent | Defined$ Valid Creature.YouCtrl+token | TokenTapped$ True").isEmpty());
    EXPECT_FALSE(reasons("SP$ CopyPermanent | Defined$ Valid Creature.Bogus$Prop").isEmpty());
    // #2637: the selector's copies can enter attacking, but only for the caster.
    EXPECT_TRUE(reasons("SP$ CopyPermanent | Defined$ Valid Creature.YouCtrl | TokenAttacking$ True").isEmpty());
    EXPECT_TRUE(reasons("SP$ CopyPermanent | Defined$ Valid Creature.YouCtrl | TokenAttacking$ True | "
                        "Controller$ Opponent")
                    .contains(QStringLiteral("param:CopyPermanent.TokenAttacking")));
    EXPECT_FALSE(reasons("SP$ CopyPermanent | Defined$ Valid Creature.YouCtrl | Controller$ Opponent").isEmpty());
    EXPECT_TRUE(reasons("SP$ CopyPermanent | Defined$ ValidExile Card.YouOwn").isEmpty());
    // #2305: the shared subject reader knows more forms than this handler copies (ChosenCard). They stay manual with
    // a defined:CopyPermanent reason. t8-183 made Enchanted and Exiled / ExiledWith planned subjects; t8-184 made
    // Sacrificed, RememberedLKI, Equipped and the zone-scoped Valid forms planned subjects too.
    for (const char *line : {"SP$ CopyPermanent | Defined$ ChosenCard"}) {
        const QStringList why = reasons(line);
        EXPECT_FALSE(why.isEmpty()) << line;
        EXPECT_TRUE(why.join(',').contains(QStringLiteral("defined:CopyPermanent."))) << line;
    }
    // The subjects the handler does plan stay supported.
    EXPECT_TRUE(reasons("SP$ CopyPermanent | Defined$ Remembered").isEmpty());
    // #2415 made the handler plan Defined$ Imprinted (token copies of the imprinted cards).
    EXPECT_TRUE(reasons("SP$ CopyPermanent | Defined$ Imprinted").isEmpty());
    // A Clone's exceptions are applied as copy mods.
    EXPECT_TRUE(reasons("DB$ Clone | Choices$ Creature.Other | AddTypes$ Illusion | AddKeywords$ Haste | SetPower$ 4 | "
                        "SetToughness$ 4")
                    .isEmpty());
    EXPECT_FALSE(reasons("DB$ Clone | Choices$ Creature.Other | AddKeywords$ Ward:2").isEmpty());
    EXPECT_TRUE(reasons("DB$ Clone | Choices$ Creature.Other | NonLegendary$ True | SetColor$ Black").isEmpty());
    EXPECT_TRUE(reasons("DB$ Clone | Choices$ Creature.Other | Duration$ UntilEndOfTurn")
                    .isEmpty()); // W22-12: reverts at cleanup
    EXPECT_TRUE(reasons("DB$ Clone | Choices$ Creature.Other | Duration$ UntilHostLeavesPlay")
                    .isEmpty()); // T8-506: tied to the source
}

// #2305: a subject the CopyPermanent handler cannot copy ends in a refusal reason, never in a silent no-op.
TEST_F(CopyTest, UncopyableSubjectIsRefusedWithAReason)
{
    startGame();
    put(players[0], "Test Bear", ZoneNames::TABLE);
    const EffectHandler *handler = EffectHandlerRegistry::instance().find("CopyPermanent");
    ASSERT_NE(handler, nullptr);
    EffectPlanContext ctx;
    ctx.game = game;
    ctx.caster = players[0];
    ctx.library = &server.library;
    ctx.players = {players[0], players[1]};
    // #2415 made Defined$ Imprinted a planned subject (copies of the imprinted cards), so it is no longer listed here.
    // t8-184 made Sacrificed, Equipped and the zone-scoped Valid forms planned subjects too.
    for (const char *defined : {"ChosenCard"}) {
        EffectPlan plan;
        const QString line = QStringLiteral("SP$ CopyPermanent | Defined$ %1").arg(QString::fromLatin1(defined));
        const QString reason = handler->plan(rules::ScriptAbility::parse(line), ctx, plan);
        EXPECT_EQ(reason, QStringLiteral("this CopyPermanent copies %1; do it by hand").arg(defined)) << defined;
        EXPECT_TRUE(plan.effects.isEmpty()) << defined;
    }
    // t8-183: the planned subjects still refuse at resolve when their record is missing, with their own reason.
    for (const char *defined : {"Enchanted", "Exiled", "ExiledWith"}) {
        EffectPlan plan;
        const QString line = QStringLiteral("SP$ CopyPermanent | Defined$ %1").arg(QString::fromLatin1(defined));
        const QString reason = handler->plan(rules::ScriptAbility::parse(line), ctx, plan);
        EXPECT_FALSE(reason.isEmpty()) << defined;
        EXPECT_TRUE(plan.effects.isEmpty()) << defined;
    }
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 1);
}

// P4b: `Defined$ Valid <selector>` copies every matching battlefield permanent, once each, and undo removes them.
TEST_F(CopyTest, ValidSelectorCopiesEveryMatchingPermanentAndUndoRemovesThem)
{
    startGame();
    put(players[0], "Test Bear", ZoneNames::TABLE);
    put(players[0], "Test Bear", ZoneNames::TABLE);
    put(players[0], "Test King", ZoneNames::TABLE); // legendary: not selected
    put(players[1], "Test Bear", ZoneNames::TABLE); // not yours: not selected
    Server_Card *spell = put(players[0], "Test Legion", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 4);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test King"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 2);
}

TEST_F(CopyTest, ValidSelectorMatchingNothingMakesNoCopies)
{
    startGame();
    put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Legion", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 0);
}

TEST_F(CopyTest, MakesTokenCopiesOfATargetAndUndoRemovesThem)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[1], "Test Duplicate", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[1], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[1], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    // The caster, player 1, gets two tapped copies.
    Server_CardZone *table = players[1]->getZones().value(ZoneNames::TABLE);
    ASSERT_EQ(table->getCards().size(), 2);
    for (const Server_Card *token : table->getCards()) {
        EXPECT_EQ(token->getName(), QString("Test Bear"));
        EXPECT_EQ(token->getCopyOf(), QString("Test Bear"));
        EXPECT_TRUE(token->getTapped());
        EXPECT_EQ(token->getPT(), QString("2/2"));
        const rules::CardFacts facts = serverrules::factsOf(server.library, token, true);
        EXPECT_TRUE(facts.isToken);
        EXPECT_TRUE(facts.types.contains("Creature"));
        ServerInfo_Card info;
        const_cast<Server_Card *>(token)->getInfo(&info);
        EXPECT_EQ(info.copy_of(), std::string("Test Bear"));
    }
    ServerInfo_Card original;
    bear->getInfo(&original);
    EXPECT_FALSE(original.has_copy_of());
    EXPECT_TRUE(bear->getCopyOf().isEmpty());
    ASSERT_EQ(undoResolve(players[1]), Response::RespOk);
    EXPECT_TRUE(table->getCards().isEmpty());
}

// A PumpKeywords$ with no PumpDuration$ is a permanent copy exception, so the copy is made with the keyword.
TEST_F(CopyTest, NoDurationPumpKeywordCopiesWithTheKeyword)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *fancy = put(players[1], "Test Fancy", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[1], fancy, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[1], fancy, ges), Response::RespOk) << refusalOf(ges).toStdString();
    Server_CardZone *table = players[1]->getZones().value(ZoneNames::TABLE);
    ASSERT_EQ(table->getCards().size(), 1);
    EXPECT_TRUE(serverrules::factsOf(server.library, table->getCards().first(), true)
                    .keywords.contains(QStringLiteral("Haste")));
}

TEST_F(CopyTest, TokenCopyAppliesItsExceptionsAndIsNotCheckedByTheLegendRule)
{
    startGame();
    Server_Card *king = put(players[0], "Test King", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Mirror", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, king), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    Server_CardZone *table = players[0]->getZones().value(ZoneNames::TABLE);
    ASSERT_EQ(table->getCards().size(), 2);
    const Server_Card *token = table->getCards().last();
    ASSERT_NE(token, king);
    EXPECT_EQ(token->getCopyOf(), QString("Test King"));
    EXPECT_TRUE(token->getCopyMods().nonLegendary);
    EXPECT_EQ(token->getPT(), QString("7/6"));
    EXPECT_TRUE(token->getAnnotation().contains("not legendary"));
    const rules::CardFacts facts = serverrules::factsOf(server.library, token, true);
    EXPECT_TRUE(facts.types.contains("Artifact"));
    EXPECT_FALSE(facts.types.contains("Legendary"));
    EXPECT_EQ(rules::ValidSelector::parse("Creature.Legendary").matches(facts), rules::Match::No);
    EXPECT_TRUE(facts.keywords.contains("Haste"));
    game->recomputeStatics(ges);
    EXPECT_EQ(token->getPT(), QString("7/6"));
    for (const SbaFinding &finding : computeAdvisorySbas(game, server.library)) {
        EXPECT_NE(finding.kind, SbaFinding::LegendRule);
    }
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(table->getCards().size(), 1);
}

// COPY-EXCEPTIONS: SetPower$ alone replaces only the power; the toughness stays the copied one.
TEST_F(CopyTest, OneSidedSetPowerKeepsTheCopiedToughness)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Half", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    Server_CardZone *table = players[0]->getZones().value(ZoneNames::TABLE);
    ASSERT_EQ(table->getCards().size(), 2);
    const Server_Card *token = table->getCards().last();
    EXPECT_EQ(token->getCopyOf(), QString("Test Bear"));
    EXPECT_EQ(token->getPT(), QString("5/2"));
    EXPECT_TRUE(token->getCopyMods().setsPower);
    EXPECT_FALSE(token->getCopyMods().setsToughness);
    const rules::CardFacts facts = serverrules::factsOf(server.library, token, true);
    EXPECT_EQ(facts.power, 5);
    EXPECT_EQ(facts.toughness, 2);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(table->getCards().size(), 1);
}

// COPY-CONTROLLER: Controller$ TargetedController gives the token to the targeted permanent's controller, not the
// caster.
TEST_F(CopyTest, ControllerTargetedControllerCreatesTheTokenForTheTargetsController)
{
    startGame();
    Server_Card *theirs = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Host", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, theirs), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_TRUE(players[0]->getZones().value(ZoneNames::TABLE)->getCards().isEmpty());
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 2);
}

// CHOOSE-TYPE-SPELLS: a CopyPermanent's Defined$ Valid selector reads the type an earlier ChooseType link chose.
TEST_F(CopyTest, DefinedValidReadsTheChosenTypeOfAnEarlierChoose)
{
    startGame();
    put(players[0], "Test Bear", ZoneNames::TABLE);
    put(players[0], "Test King", ZoneNames::TABLE);
    const EffectHandler *handler = EffectHandlerRegistry::instance().find("CopyPermanent");
    ASSERT_NE(handler, nullptr);
    RememberedCards remembered;
    remembered.spellChosenType = QStringLiteral("Bear");
    EffectPlanContext ctx;
    ctx.game = game;
    ctx.caster = players[0];
    ctx.library = &server.library;
    ctx.players = {players[0], players[1]};
    ctx.remembered = &remembered;
    EffectPlan plan;
    ASSERT_EQ(handler
                  ->plan(rules::ScriptAbility::parse(
                             "SP$ CopyPermanent | Defined$ Valid Creature.ChosenType | TokenTapped$ True"),
                         ctx, plan)
                  .toStdString(),
              std::string());
    ASSERT_EQ(plan.effects.size(), 1); // the bear only, not the king
    GameEventStorage ges;
    QList<ResolveUndoStep> steps;
    plan.effects.first()->execute(ges, steps);
    Server_CardZone *table = players[0]->getZones().value(ZoneNames::TABLE);
    ASSERT_EQ(table->getCards().size(), 3);
    const Server_Card *token = table->getCards().last();
    EXPECT_EQ(token->getName(), QString("Test Bear"));
    EXPECT_TRUE(token->getTapped());
}

// Choices$ on a CopyPermanent: the caster picks one matching battlefield permanent, and it is copied.
TEST_F(CopyTest, ChoicesCopiesThePickedMatchingPermanent)
{
    startGame();
    put(players[0], "Test Bear", ZoneNames::TABLE);
    put(players[1], "Test Bear", ZoneNames::TABLE);
    const EffectHandler *handler = EffectHandlerRegistry::instance().find("CopyPermanent");
    ASSERT_NE(handler, nullptr);
    EffectPlanContext ctx;
    ctx.game = game;
    ctx.caster = players[0];
    ctx.library = &server.library;
    ctx.players = {players[0], players[1]};
    PromptSpec seen;
    ctx.ask = [&](const PromptSpec &spec, QStringList &keys) {
        seen = spec;
        keys = {spec.options.value(0).key};
        return true;
    };
    EffectPlan plan;
    ASSERT_EQ(
        handler
            ->plan(rules::ScriptAbility::parse("SP$ CopyPermanent | Choices$ Creature | TokenTapped$ True"), ctx, plan)
            .toStdString(),
        std::string());
    ASSERT_EQ(seen.options.size(), 2); // both bears are offered
    ASSERT_EQ(plan.effects.size(), 1);
    GameEventStorage ges;
    QList<ResolveUndoStep> steps;
    plan.effects.first()->execute(ges, steps);
    Server_CardZone *table = players[0]->getZones().value(ZoneNames::TABLE);
    ASSERT_EQ(table->getCards().size(), 2);
    const Server_Card *token = table->getCards().last();
    EXPECT_EQ(token->getName(), QString("Test Bear"));
    EXPECT_TRUE(token->getTapped());
}

// NewName$ on a CopyPermanent: kept as a copy exception (the note says so) and part of the token's copy mods.
TEST_F(CopyTest, NewNameIsKeptAsACopyException)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Alias", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    const Server_Card *token = players[0]->getZones().value(ZoneNames::TABLE)->getCards().last();
    EXPECT_EQ(token->getCopyMods().newName, QString("Test Impostor"));
    EXPECT_TRUE(token->getAnnotation().contains("named Test Impostor"));
}

TEST_F(CopyTest, ACopyOfACopyKeepsItsCopiableValues)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    bear->setCopyOf("Test Shell");
    Server_Card *spell = put(players[1], "Test Duplicate", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[1], spell, bear), Response::RespOk);
    GameEventStorage ges2;
    ASSERT_EQ(resolve(players[1], spell, ges2), Response::RespOk) << refusalOf(ges2).toStdString();
    Server_CardZone *table = players[1]->getZones().value(ZoneNames::TABLE);
    ASSERT_EQ(table->getCards().size(), 2);
    for (const Server_Card *token : table->getCards()) {
        EXPECT_EQ(token->getCopyOf(), QString("Test Shell"));
        EXPECT_EQ(token->getPT(), QString("0/0"));
    }
    ASSERT_EQ(undoResolve(players[1]), Response::RespOk);
    EXPECT_TRUE(table->getCards().isEmpty());
}

TEST_F(CopyTest, CloneBecomesACopyReadsTheCopiedScriptAndUndoRestores)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Bear", ZoneNames::TABLE), nullptr);
    Server_Card *shell = put(players[0], "Test Shell", ZoneNames::TABLE);
    // Before: the printed 0/0 face.
    ASSERT_NE(serverrules::faceOf(server.library, shell), nullptr);
    EXPECT_EQ(serverrules::faceOf(server.library, shell)->pt, QString("0/0"));

    const EffectHandler *handler = EffectHandlerRegistry::instance().find("Clone");
    ASSERT_NE(handler, nullptr);
    const rules::ScriptAbility link = rules::ScriptAbility::parse("DB$ Clone | Choices$ Creature.Other");
    QList<Server_Player *> live = {players[0], players[1]};
    EffectPlanContext ctx;
    ctx.game = game;
    ctx.caster = players[0];
    ctx.library = &server.library;
    ctx.sourcePermanent = shell;
    ctx.players = live;
    PromptSpec seen;
    ctx.ask = [&](const PromptSpec &spec, QStringList &keys) {
        seen = spec;
        keys = {spec.options.value(0).key};
        return true;
    };
    EffectPlan plan;
    ASSERT_EQ(handler->plan(link, ctx, plan).toStdString(), std::string());
    ASSERT_EQ(plan.effects.size(), 1);
    ASSERT_EQ(seen.options.size(), 1); // only the bear: "Other" leaves the shell out
    EXPECT_EQ(seen.options.first().label, QString("Test Bear"));
    GameEventStorage ges;
    QList<ResolveUndoStep> steps;
    plan.effects.first()->execute(ges, steps);
    ASSERT_EQ(steps.size(), 1);
    EXPECT_EQ(shell->getCopyOf(), QString("Test Bear"));
    EXPECT_EQ(shell->getName(), QString("Test Shell"));
    EXPECT_EQ(serverrules::faceOf(server.library, shell)->pt, QString("2/2"));
    ServerInfo_Card info;
    shell->getInfo(&info);
    EXPECT_EQ(info.copy_of(), std::string("Test Bear"));
    game->recomputeStatics(ges);
    EXPECT_EQ(shell->getPT(), QString("2/2"));

    // A copy can't be copied again by the server, and a card with no script isn't copied at all.
    EXPECT_TRUE(handler->checkUndo(game, steps.first()).isEmpty());
    handler->undo(game, steps.first(), ges);
    EXPECT_TRUE(shell->getCopyOf().isEmpty());
    EXPECT_EQ(serverrules::faceOf(server.library, shell)->pt, QString("0/0"));
    EXPECT_FALSE(shell->getAnnotation().contains("Copy of"));

    shell->setCopyOf("No Such Card");
    EXPECT_EQ(serverrules::faceOf(server.library, shell), nullptr); // never falls back to the printed face
}

TEST_F(CopyTest, CloneAbilityAppliesItsExceptionsAndUndoRestoresThem)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Bear", ZoneNames::TABLE), nullptr);
    Server_Card *shell = put(players[0], "Test Shell", ZoneNames::TABLE);
    const EffectHandler *handler = EffectHandlerRegistry::instance().find("Clone");
    ASSERT_NE(handler, nullptr);
    const rules::ScriptAbility link =
        rules::ScriptAbility::parse("DB$ Clone | Choices$ Creature.Other | AddTypes$ Illusion | AddKeywords$ Haste | "
                                    "SetPower$ 7 | SetToughness$ 6");
    QList<Server_Player *> live = {players[0], players[1]};
    EffectPlanContext ctx;
    ctx.game = game;
    ctx.caster = players[0];
    ctx.library = &server.library;
    ctx.sourcePermanent = shell;
    ctx.players = live;
    ctx.ask = [&](const PromptSpec &spec, QStringList &keys) {
        keys = {spec.options.value(0).key};
        return true;
    };
    EffectPlan plan;
    ASSERT_EQ(handler->plan(link, ctx, plan).toStdString(), std::string());
    ASSERT_EQ(plan.effects.size(), 1);
    GameEventStorage ges;
    QList<ResolveUndoStep> steps;
    plan.effects.first()->execute(ges, steps);
    ASSERT_EQ(steps.size(), 1);
    const CardRulesState::CopyMods &mods = shell->getCopyMods();
    EXPECT_EQ(mods.addTypes, QStringList{"Illusion"});
    EXPECT_EQ(mods.addKeywords, QStringList{"Haste"});
    EXPECT_TRUE(mods.setsPower && mods.setsToughness);
    EXPECT_EQ(mods.power, 7);
    EXPECT_EQ(mods.toughness, 6);
    handler->undo(game, steps.first(), ges);
    EXPECT_TRUE(shell->getCopyMods().isEmpty());
    EXPECT_TRUE(shell->getCopyOf().isEmpty());
}

// CLONE-TARGET: the permanent that becomes the copy is the one the line names, not its source.
TEST_F(CopyTest, CloneTargetFormsSupportCheck)
{
    using rules::ScriptAbility;
    const auto reasons = [](const char *line) {
        return rules::checkAbilityLink(ScriptAbility::parse(line), false, nullptr);
    };
    EXPECT_TRUE(reasons("SP$ Clone | Defined$ Targeted | CloneTarget$ Valid Creature.YouCtrl+NotDefinedTargeted | "
                        "Duration$ UntilEndOfTurn | ValidTgts$ Creature.YouCtrl | NonLegendary$ True")
                    .isEmpty());
    EXPECT_TRUE(reasons("SP$ Clone | Defined$ Targeted | CloneTarget$ Valid Creature.NotDefinedTargeted | "
                        "ValidTgts$ Creature")
                    .isEmpty());
    EXPECT_TRUE(reasons("DB$ Clone | CloneTarget$ ParentTarget | ValidTgts$ Creature | TargetUnique$ True").isEmpty());
    EXPECT_TRUE(
        reasons("DB$ Clone | CloneTarget$ Self | ValidTgts$ Creature.Other | Duration$ UntilEndOfTurn").isEmpty());
    // VALID-CLONE-TARGET: the copied card may come from an earlier link (`Defined$ Targeted`) and the optional
    // form asks the caster first; a Choices$ pick beside it is still manual.
    EXPECT_TRUE(reasons("DB$ Clone | Defined$ Targeted | CloneTarget$ Valid Creature.YouCtrl").isEmpty());
    EXPECT_TRUE(reasons("DB$ Clone | Defined$ Targeted | CloneTarget$ Valid Creature.YouCtrl | ValidTgts$ Creature | "
                        "Optional$ True")
                    .isEmpty());
    // Still manual: an "up to one" target, a Choices$ pick, an unknown selector, other durations and the forms that
    // need a replacement, an attachment or a remembered card.
    EXPECT_FALSE(reasons("DB$ Clone | Defined$ Targeted | CloneTarget$ Valid Creature.YouCtrl | ValidTgts$ Creature | "
                         "TargetMin$ 0 | TargetMax$ 1")
                     .isEmpty());
    // "Up to one" is accepted: the handler copies each target actually chosen (none chosen copies nothing).
    EXPECT_TRUE(
        reasons("DB$ Clone | CloneTarget$ ParentTarget | ValidTgts$ Creature | TargetMin$ 0 | TargetMax$ 1").isEmpty());
    EXPECT_TRUE(
        reasons("DB$ Clone | CloneTarget$ ParentTarget | ValidTgts$ Creature | Duration$ UntilYourNextTurn").isEmpty());
    EXPECT_TRUE( // T8-506: tied to the source
        reasons("DB$ Clone | CloneTarget$ ParentTarget | ValidTgts$ Creature | Duration$ UntilUnattached").isEmpty());
    EXPECT_FALSE(reasons("DB$ Clone | Defined$ Targeted | CloneTarget$ Valid Land.Bogus+YouCtrl | ValidTgts$ Creature")
                     .isEmpty());
    EXPECT_FALSE(reasons("DB$ Clone | Defined$ ReplacedCard | CloneTarget$ ReplacedCard").isEmpty());
    // Enchanted is a shared subject form since T5A/T6; the handler still refuses at resolve when it can't name the
    // card (this shape has no target to become the copy).
    EXPECT_TRUE(reasons("DB$ Clone | CloneTarget$ Enchanted | Defined$ ParentTarget").isEmpty());
    // Q5a: a Defined card with no target is the plain form; with a target the Defined$ is not what is copied.
    EXPECT_TRUE(reasons("DB$ Clone | CloneTarget$ Self | Defined$ Remembered").isEmpty());
    EXPECT_FALSE(reasons("DB$ Clone | CloneTarget$ Self | Defined$ Remembered | ValidTgts$ Creature").isEmpty());
    // T5A-COPY-SUBJECT: Exiled is a subject form now; a card form outside the copy vocabulary still stays manual.
    EXPECT_TRUE(reasons("DB$ Clone | Defined$ Exiled").isEmpty());
    EXPECT_FALSE(reasons("DB$ Clone | Defined$ ReplacedCard").isEmpty());
}

class CloneTargetTest : public CopyTest
{
protected:
    const EffectHandler *handler = nullptr;
    QList<Server_Player *> live;
    EffectPlanContext ctx;

    /// Call after startGame() and after the permanents are on the battlefield.
    void begin(Server_Card *source, Server_Card *target)
    {
        handler = EffectHandlerRegistry::instance().find("Clone");
        ASSERT_NE(handler, nullptr);
        live = {players[0], players[1]};
        ctx.game = game;
        ctx.caster = players[0];
        ctx.library = &server.library;
        ctx.sourcePermanent = source;
        ctx.players = live;
        if (target) {
            retarget(target);
        }
    }

    void retarget(Server_Card *target)
    {
        ctx.targeted = true;
        ctx.targetCard = target;
        ctx.targetPlayer = nullptr;
        ctx.targetZone = ZoneNames::TABLE;
        ctx.targetController = qobject_cast<Server_Player *>(target->getZone()->getPlayer());
        ctx.targets = {EffectTarget{nullptr, target, ctx.targetController}};
    }

    QString planOf(const char *line, EffectPlan &plan)
    {
        return handler->plan(rules::ScriptAbility::parse(line), ctx, plan);
    }

    static QList<ResolveUndoStep> run(EffectPlan &plan, GameEventStorage &ges)
    {
        QList<ResolveUndoStep> steps;
        for (const auto &effect : plan.effects) {
            effect->execute(ges, steps);
        }
        return steps;
    }
};

TEST_F(CloneTargetTest, ValidMakesEachMatchingPermanentACopyOfTheTargetAndUndoRestoresAll)
{
    startGame();
    Server_Card *king = put(players[0], "Test King", ZoneNames::TABLE);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *shell = put(players[0], "Test Shell", ZoneNames::TABLE);
    Server_Card *theirs = put(players[1], "Test Bear", ZoneNames::TABLE);
    begin(shell, king);
    EffectPlan plan;
    ASSERT_EQ(planOf("SP$ Clone | Defined$ Targeted | CloneTarget$ Valid Creature.YouCtrl+NotDefinedTargeted | "
                     "Duration$ UntilEndOfTurn | ValidTgts$ Creature.YouCtrl | AddTypes$ Artifact",
                     plan)
                  .toStdString(),
              std::string());
    EXPECT_EQ(plan.effects.size(), 2); // the bear and the shell; not the king (the target) or the opponent's bear
    EXPECT_TRUE(bear->getCopyOf().isEmpty()); // planning changes nothing
    GameEventStorage ges;
    const QList<ResolveUndoStep> steps = run(plan, ges);
    EXPECT_EQ(steps.size(), 2);
    EXPECT_EQ(bear->getCopyOf(), QString("Test King"));
    EXPECT_EQ(shell->getCopyOf(), QString("Test King"));
    EXPECT_EQ(bear->getCopyMods().addTypes, QStringList{"Artifact"});
    EXPECT_TRUE(king->getCopyOf().isEmpty());
    EXPECT_TRUE(theirs->getCopyOf().isEmpty());
    for (int i = steps.size() - 1; i >= 0; --i) {
        EXPECT_TRUE(handler->checkUndo(game, steps.at(i)).isEmpty());
        handler->undo(game, steps.at(i), ges);
    }
    EXPECT_TRUE(bear->getCopyOf().isEmpty());
    EXPECT_TRUE(shell->getCopyOf().isEmpty());
    EXPECT_TRUE(bear->getCopyMods().isEmpty());
}

TEST_F(CloneTargetTest, ValidWithoutTheExclusionLeavesTheTargetAloneAndReachesEveryController)
{
    startGame();
    Server_Card *king = put(players[0], "Test King", ZoneNames::TABLE);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *theirs = put(players[1], "Test Bear", ZoneNames::TABLE);
    begin(bear, king);
    EffectPlan plan;
    ASSERT_EQ(
        planOf("SP$ Clone | Defined$ Targeted | CloneTarget$ Valid Creature | ValidTgts$ Creature", plan).toStdString(),
        std::string());
    EXPECT_EQ(plan.effects.size(), 2); // both bears; the target itself has nothing to become
    GameEventStorage ges;
    run(plan, ges);
    EXPECT_EQ(theirs->getCopyOf(), QString("Test King"));
    EXPECT_TRUE(king->getCopyOf().isEmpty());
}

TEST_F(CloneTargetTest, ValidRefusesWholeWhenOneMatchCannotBecomeACopy)
{
    startGame();
    Server_Card *king = put(players[0], "Test King", ZoneNames::TABLE);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *shell = put(players[0], "Test Shell", ZoneNames::TABLE);
    shell->setCopyOf("Test Bear"); // already a copy: the server can't copy it again
    begin(bear, king);
    EffectPlan plan;
    EXPECT_FALSE(planOf("SP$ Clone | Defined$ Targeted | CloneTarget$ Valid Creature.YouCtrl+NotDefinedTargeted | "
                        "ValidTgts$ Creature.YouCtrl",
                        plan)
                     .isEmpty());
    EXPECT_TRUE(plan.effects.isEmpty());
    EXPECT_TRUE(bear->getCopyOf().isEmpty());
}

TEST_F(CloneTargetTest, ParentTargetBecomesACopyOfThisLinksTarget)
{
    startGame();
    Server_Card *king = put(players[0], "Test King", ZoneNames::TABLE);
    Server_Card *shell = put(players[0], "Test Shell", ZoneNames::TABLE);
    begin(shell, king); // `shell` is the earlier link's target; the source is a spell on the stack in the game
    EffectTarget parent{nullptr, shell, players[0]};
    ctx.parentTargets = {parent};
    EffectPlan plan;
    ASSERT_EQ(planOf("DB$ Clone | CloneTarget$ ParentTarget | ValidTgts$ Creature | TargetUnique$ True | "
                     "Duration$ UntilEndOfTurn",
                     plan)
                  .toStdString(),
              std::string());
    ASSERT_EQ(plan.effects.size(), 1);
    GameEventStorage ges;
    const QList<ResolveUndoStep> steps = run(plan, ges);
    EXPECT_EQ(shell->getCopyOf(), QString("Test King"));
    EXPECT_TRUE(king->getCopyOf().isEmpty());
    handler->undo(game, steps.first(), ges);
    EXPECT_TRUE(shell->getCopyOf().isEmpty());
}

TEST_F(CloneTargetTest, ParentTargetRefusesTheSamePermanentForBothTargetsWhenUnique)
{
    startGame();
    Server_Card *shell = put(players[0], "Test Shell", ZoneNames::TABLE);
    begin(shell, shell);
    ctx.parentTargets = {EffectTarget{nullptr, shell, players[0]}};
    EffectPlan plan;
    EXPECT_FALSE(
        planOf("DB$ Clone | CloneTarget$ ParentTarget | ValidTgts$ Creature | TargetUnique$ True", plan).isEmpty());
    EXPECT_TRUE(plan.effects.isEmpty());
    // Without TargetUnique the permanent copying itself changes nothing.
    EffectPlan loose;
    EXPECT_EQ(planOf("DB$ Clone | CloneTarget$ ParentTarget | ValidTgts$ Creature", loose).toStdString(),
              std::string());
    EXPECT_TRUE(loose.effects.isEmpty());
}

TEST_F(CloneTargetTest, ParentTargetNeedsAnEarlierTarget)
{
    startGame();
    Server_Card *king = put(players[0], "Test King", ZoneNames::TABLE);
    begin(king, king);
    EffectPlan plan;
    EXPECT_FALSE(planOf("DB$ Clone | CloneTarget$ ParentTarget | ValidTgts$ Creature", plan).isEmpty());
}

TEST_F(CloneTargetTest, SelfIsTheSourceBecomingACopyOfTheTarget)
{
    startGame();
    Server_Card *king = put(players[0], "Test King", ZoneNames::TABLE);
    Server_Card *shell = put(players[0], "Test Shell", ZoneNames::TABLE);
    begin(shell, king);
    EffectPlan plan;
    ASSERT_EQ(planOf("DB$ Clone | CloneTarget$ Self | ValidTgts$ Creature.Other", plan).toStdString(), std::string());
    ASSERT_EQ(plan.effects.size(), 1);
    GameEventStorage ges;
    const QList<ResolveUndoStep> steps = run(plan, ges);
    EXPECT_EQ(shell->getCopyOf(), QString("Test King"));
    EXPECT_TRUE(king->getCopyOf().isEmpty());
    handler->undo(game, steps.first(), ges);
    EXPECT_TRUE(shell->getCopyOf().isEmpty());
}

// CHOOSE-TYPE-SPELLS: a Clone's Choices$ selector reads the type an earlier ChooseType link chose.
TEST_F(CloneTargetTest, ChoicesReadsTheChosenType)
{
    startGame();
    put(players[0], "Test Bear", ZoneNames::TABLE);
    put(players[0], "Test King", ZoneNames::TABLE);
    Server_Card *shell = put(players[0], "Test Shell", ZoneNames::TABLE);
    begin(shell, nullptr);
    RememberedCards remembered;
    remembered.spellChosenType = QStringLiteral("Bear");
    ctx.remembered = &remembered;
    int offered = 0;
    ctx.ask = [&](const PromptSpec &spec, QStringList &keys) {
        offered = spec.options.size();
        keys = {spec.options.value(0).key};
        return true;
    };
    EffectPlan plan;
    ASSERT_EQ(planOf("DB$ Clone | Choices$ Creature.ChosenType", plan).toStdString(), std::string());
    EXPECT_EQ(offered, 1); // the bear only, not the king
    GameEventStorage ges;
    const QList<ResolveUndoStep> steps = run(plan, ges);
    EXPECT_EQ(shell->getCopyOf(), QString("Test Bear"));
    handler->undo(game, steps.first(), ges);
    EXPECT_TRUE(shell->getCopyOf().isEmpty());
}

// T5B-COPY-SOURCE: `Defined$ Targeted` with no target of its own copies what the earlier link targeted.
TEST_F(CloneTargetTest, DefinedTargetedInheritsTheEarlierLinksTarget)
{
    startGame();
    Server_Card *king = put(players[0], "Test King", ZoneNames::TABLE);
    Server_Card *shell = put(players[0], "Test Shell", ZoneNames::TABLE);
    begin(shell, nullptr);
    ctx.parentTargets = {EffectTarget{nullptr, king, players[0]}};
    EffectPlan plan;
    ASSERT_EQ(planOf("DB$ Clone | Defined$ Targeted", plan).toStdString(), std::string());
    ASSERT_EQ(plan.effects.size(), 1);
    GameEventStorage ges;
    const QList<ResolveUndoStep> steps = run(plan, ges);
    EXPECT_EQ(shell->getCopyOf(), QString("Test King"));
    EXPECT_TRUE(king->getCopyOf().isEmpty());
    handler->undo(game, steps.first(), ges);
    EXPECT_TRUE(shell->getCopyOf().isEmpty());
}

// T5B-COPY-SOURCE: an optional inherited-target Clone asks before changing the permanent.
TEST_F(CloneTargetTest, OptionalDefinedTargetedAsksBeforeBecomingTheCopy)
{
    startGame();
    Server_Card *king = put(players[0], "Test King", ZoneNames::TABLE);
    Server_Card *shell = put(players[0], "Test Shell", ZoneNames::TABLE);
    begin(shell, nullptr);
    ctx.parentTargets = {EffectTarget{nullptr, king, players[0]}};
    bool asked = false;
    ctx.ask = [&](const PromptSpec &prompt, QStringList &keys) {
        asked = true;
        EXPECT_EQ(prompt.kind, PromptSpec::Confirm);
        keys = {QStringLiteral("no")};
        return true;
    };
    EffectPlan plan;
    ASSERT_EQ(planOf("DB$ Clone | Defined$ Targeted | Optional$ True", plan).toStdString(), std::string());
    EXPECT_TRUE(asked);
    EXPECT_TRUE(plan.effects.isEmpty());
    EXPECT_TRUE(shell->getCopyOf().isEmpty());
}

} // namespace
