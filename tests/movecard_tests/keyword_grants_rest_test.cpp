/** @file keyword_grants_rest_test.cpp
 *  @brief W21-6: Remaining keyword grant forms (protection:ChosenType, landwalk:ChosenType/YourBasic,
 *         variable Ward:X, Hexproof:<quality>, Toxic:N). Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_keyword_statics.h"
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
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deal_combat_damage.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_declare_blocker.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_combat_damage_plan.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (this test is in grouped-tests.cmake).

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

constexpr int kDeclareAttackers = 5;
constexpr int kDeclareBlockers = 6;

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"toughbear", "Name:Test Tough Bear\nManaCost:2 G\nTypes:Creature Bear\nPT:2/10\n"},
    {"goblin", "Name:Test Goblin\nManaCost:1 R\nTypes:Creature Goblin\nPT:2/2\n"},
    {"goblinbolt", "Name:Test Goblin Bolt\nManaCost:R\nTypes:Creature Goblin\nPT:1/1\n"
                   "A:SP$ DealDamage | ValidTgts$ Creature | NumDmg$ 2\n"},
    {"redbolt", "Name:Test Red Bolt\nManaCost:R\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Creature | NumDmg$ 2\n"},
    {"multicolorbolt",
     "Name:Test Multi Bolt\nManaCost:U R\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Creature | NumDmg$ 2\n"},
    {"colorlessbolt",
     "Name:Test Colorless Bolt\nManaCost:2\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Creature | NumDmg$ 2\n"},
    {"typeguard",
     "Name:Test Type Guard\nManaCost:2 W\nTypes:Creature Human\nPT:2/2\n"
     "K:ETBReplacement:Other:ChooseCT\n"
     "SVar:ChooseCT:DB$ ChooseType | Defined$ You | Type$ Creature\n"
     "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddKeyword$ Protection:Creature.ChosenType:ChosenType\n"},
    {"landcloak",
     "Name:Test Land Cloak\nManaCost:2 U\nTypes:Enchantment Aura\nK:Enchant:Creature\n"
     "K:ETBReplacement:Other:ChooseLT\n"
     "SVar:ChooseLT:DB$ ChooseType | Defined$ You | Type$ Basic Land\n"
     "S:Mode$ Continuous | AffectedDefined$ Enchanted | Affected$ Creature | AddKeyword$ Landwalk:ChosenType\n"},
    {"domainwalker", "Name:Test Domain Walker\nManaCost:4 G\nTypes:Creature Treefolk\nPT:2/6\n"
                     "S:Mode$ Continuous | AffectedDefined$ Self | AddKeyword$ Landwalk:YourBasic\n"},
    {"expward", "Name:Test Exp Ward\nManaCost:2 W B\nTypes:Creature Elf Cleric\nPT:2/2\n"
                "S:Mode$ Continuous | AffectedDefined$ Self | AddKeyword$ Ward:X\n"
                "SVar:X:Count$YourCountersExperience\n"},
    {"gainexp", "Name:Test Gain Exp\nManaCost:1\nTypes:Sorcery\n"
                "A:SP$ PutCounter | Defined$ You | CounterType$ Experience | CounterNum$ 2\n"},
    {"monohex", "Name:Test Mono Hex\nManaCost:1\nTypes:Enchantment\n"
                "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddKeyword$ Hexproof:Card.MonoColor:monocolored\n"},
    {"toxicgrant", "Name:Test Toxic Grant\nManaCost:1 B\nTypes:Enchantment\n"
                   "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddKeyword$ Toxic:1\n"},
    {"greenbolt",
     "Name:Test Green Bolt\nManaCost:G\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Creature | NumDmg$ 2\n"},
    {"colorguard", "Name:Test Color Guard\nManaCost:W\nTypes:Enchantment\n"
                   "S:Mode$ Continuous | Affected$ Creature | AddKeyword$ Protection from cardColors\n"},
    {"ctrlguard", "Name:Test Ctrl Guard\nManaCost:W\nTypes:Creature Human\nPT:1/1\n"
                  "S:Mode$ Continuous | AffectedDefined$ Self | AddKeyword$ Protection from colorsYouCtrl\n"},
    {"plains", "Name:Plains\nTypes:Basic Land Plains\n"},
    {"island", "Name:Island\nTypes:Basic Land Island\n"},
    {"swamp", "Name:Swamp\nTypes:Basic Land Swamp\n"},
    {"mountain", "Name:Mountain\nTypes:Basic Land Mountain\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"dual", "Name:Test Dual\nTypes:Land Island Forest\n"},
    {"redmoon", "Name:Test Red Moon\nManaCost:2 R\nTypes:Enchantment\n"
                "S:Mode$ Continuous | Affected$ Land.nonBasic | SetType$ Land | AddType$ Mountain\n"},
    {"omen", "Name:Test Omen\nManaCost:1 G\nTypes:Enchantment\n"
             "S:Mode$ Continuous | Affected$ Land.YouCtrl | AddType$ Swamp\n"},
};

const char *kNames[] = {
    "Test Bear",
    "Test Bear",
    "Test Tough Bear",
    "Test Goblin",
    "Test Goblin Bolt",
    "Test Red Bolt",
    "Test Red Bolt",
    "Test Multi Bolt",
    "Test Colorless Bolt",
    "Test Type Guard",
    "Test Land Cloak",
    "Test Domain Walker",
    "Test Exp Ward",
    "Test Gain Exp",
    "Test Mono Hex",
    "Test Toxic Grant",
    "Plains",
    "Island",
    "Swamp",
    "Mountain",
    "Forest",
    "Test Dual",
    "Test Red Moon",
    "Test Omen",
    "Test Green Bolt",
    "Test Color Guard",
    "Test Ctrl Guard",
    "Test No Script",
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : kNames) {
        deck.addCard(name, "main");
    }
    return deck.writeToString_Native().toStdString();
}

class KeywordGrantsRestTest : public ::testing::Test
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
                            if (name == QLatin1String("Test Bear") || name == QLatin1String("Test Goblin")) {
                                moved->setPT(QStringLiteral("2/2"));
                            } else if (name == QLatin1String("Test Tough Bear")) {
                                moved->setPT(QStringLiteral("2/10"));
                            } else if (name == QLatin1String("Test Domain Walker")) {
                                moved->setPT(QStringLiteral("2/6"));
                            } else if (name == QLatin1String("Test Type Guard") ||
                                       name == QLatin1String("Test Exp Ward")) {
                                moved->setPT(QStringLiteral("2/2"));
                            }
                            return moved;
                        }
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static Server_Card *enter(Server_Player *player, const QString &name)
    {
        Server_CardZone *deck = zone(player, ZoneNames::DECK);
        Server_Card *inHand = nullptr;
        for (int i = 0; i < deck->getCards().size() && !inHand; ++i) {
            if (deck->getCards()[i]->getName() == name) {
                CardToMove cardMove;
                cardMove.set_card_id(i);
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&cardMove}, zone(player, ZoneNames::HAND), 0, 0),
                          Response::RespOk);
                inHand = zone(player, ZoneNames::HAND)->getCards().last();
            }
        }
        if (!inHand) {
            ADD_FAILURE() << "no " << name.toStdString();
            return nullptr;
        }
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(ZoneNames::HAND);
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        cmd->set_x(0);
        cmd->set_y(0);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(inHand->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
        return zone(player, ZoneNames::TABLE)->getCard(inHand->getId());
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    Response::ResponseCode answerPrompt(Server_Player *player, unsigned option, GameEventStorage &ges)
    {
        const PendingResolve *pending = game->getPendingResolve();
        if (!pending) {
            ADD_FAILURE() << "no pending resolve";
            return Response::RespFunctionNotAllowed;
        }
        Command_PromptResponse cmd;
        cmd.set_prompt_id(pending->promptId);
        cmd.add_option(option);
        ResponseContainer rc(0);
        return player->cmdPromptResponse(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    Response::ResponseCode arrowCmd(Server_Player *from, Server_Card *source, Server_Card *target)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_CreateArrow::ext);
        cmd->set_start_player_id(from->getPlayerId());
        cmd->set_start_zone(ZoneNames::STACK);
        cmd->set_start_card_id(source->getId());
        cmd->set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        cmd->set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        const Response::ResponseCode r = from->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return r;
    }

    Response::ResponseCode resolveCmd(Server_Player *player, Server_Card *card)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        const Response::ResponseCode r = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return r;
    }

    static QList<Server_Card *> offersOf(Server_Player *player)
    {
        QList<Server_Card *> result;
        for (Server_Card *card : player->getZones().value(ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                result.append(card);
            }
        }
        return result;
    }

    void attackAndAdvance(Server_Player *attackerOwner, const QList<Server_Card *> &attackers, int defender = 1)
    {
        game->setActivePhase(kDeclareAttackers);
        for (Server_Card *card : attackers) {
            Command_DeclareAttacker cmd;
            cmd.set_card_id(card->getId());
            cmd.set_defender_player_id(defender);
            cmd.set_defender_card_id(-1);
            ResponseContainer rc(0);
            GameEventStorage ges;
            ASSERT_EQ(attackerOwner->cmdDeclareAttacker(cmd, rc, ges), Response::RespOk);
        }
        Command_ConfirmCombat confirm;
        confirm.set_step(Command_ConfirmCombat::ATTACKERS);
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(attackerOwner->cmdConfirmCombat(confirm, rc, ges), Response::RespOk);
        game->setActivePhase(kDeclareBlockers);
    }

    static Response::ResponseCode
    block(Server_Player *player, const Server_Card *card, int attackerPlayer, int attackerCard)
    {
        Command_DeclareBlocker cmd;
        cmd.set_card_id(card->getId());
        cmd.set_attacker_player_id(attackerPlayer);
        cmd.set_attacker_card_id(attackerCard);
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdDeclareBlocker(cmd, rc, ges);
    }
};

#define LIB server.library

TEST_F(KeywordGrantsRestTest, ChosenTypeProtectionFiltersByChosenCreatureTypeAndUndoes)
{
    startGame();
    Server_Card *bear = put(players[0], QStringLiteral("Test Bear"));
    Server_Card *goblinBlocker = put(players[1], QStringLiteral("Test Goblin"));
    Server_Card *goblinSpell = put(players[1], QStringLiteral("Test Goblin Bolt"), ZoneNames::STACK);
    Server_Card *redBolt = put(players[1], QStringLiteral("Test Red Bolt"), ZoneNames::STACK);

    // Enters with ChooseType for Creature; choose Goblin.
    Server_Card *guard = enter(players[0], QStringLiteral("Test Type Guard"));
    ASSERT_NE(guard, nullptr);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    // Before a type is chosen, protection is Unknown.
    EXPECT_EQ(protectedFrom(LIB, bear, goblinSpell), rules::Match::Unknown);

    const int goblinIdx = pendingOptionIndex(game, QStringLiteral("Goblin"));
    ASSERT_GE(goblinIdx, 0);
    GameEventStorage done;
    ASSERT_EQ(answerPrompt(players[0], unsigned(goblinIdx), done), Response::RespOk);
    ASSERT_EQ(guard->getChosenType(), QStringLiteral("Goblin"));

    EXPECT_TRUE(combatKeywordsOf(LIB, bear).contains(QStringLiteral("Protection:Creature.Goblin")));
    EXPECT_EQ(protectedFrom(LIB, bear, goblinSpell), rules::Match::Yes);
    EXPECT_EQ(protectedFrom(LIB, bear, redBolt), rules::Match::No);

    // Goblin creature cannot block protected bear.
    attackAndAdvance(players[0], {bear}, 1);
    EXPECT_NE(block(players[1], goblinBlocker, 0, bear->getId()), Response::RespOk);

    // Undo clears the ETB type choice and protection.
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_TRUE(guard->getChosenType().isEmpty());
    EXPECT_EQ(protectedFrom(LIB, bear, goblinSpell), rules::Match::Unknown);
}

// T8-396: protection from the holder's own colours, and from the colours of what its controller controls.
TEST_F(KeywordGrantsRestTest, OwnColoursAndControlledColoursProtection)
{
    startGame();
    Server_Card *bear = put(players[0], QStringLiteral("Test Bear")); // green
    Server_Card *redBolt = put(players[1], QStringLiteral("Test Red Bolt"), ZoneNames::STACK);
    Server_Card *greenBolt = put(players[1], QStringLiteral("Test Green Bolt"), ZoneNames::STACK);
    EXPECT_EQ(protectedFrom(LIB, bear, greenBolt), rules::Match::No);

    Server_Card *colorGuard = put(players[0], QStringLiteral("Test Color Guard"));
    ASSERT_NE(colorGuard, nullptr);
    EXPECT_EQ(protectedFrom(LIB, bear, greenBolt), rules::Match::Yes);
    EXPECT_EQ(protectedFrom(LIB, bear, redBolt), rules::Match::No);

    // A white creature: protection from the colours of what its controller controls (white, green).
    Server_Card *ctrlGuard = put(players[0], QStringLiteral("Test Ctrl Guard"));
    ASSERT_NE(ctrlGuard, nullptr);
    EXPECT_EQ(protectedFrom(LIB, ctrlGuard, greenBolt), rules::Match::Yes);
    EXPECT_EQ(protectedFrom(LIB, ctrlGuard, redBolt), rules::Match::No);

    // CR 702.26b: a phased-out red permanent contributes no colour to "colours you control".
    Server_Card *redGoblin = put(players[0], QStringLiteral("Test Goblin"));
    ASSERT_NE(redGoblin, nullptr);
    EXPECT_EQ(protectedFrom(LIB, ctrlGuard, redBolt), rules::Match::Yes);
    redGoblin->setPhasedOut(true);
    EXPECT_EQ(protectedFrom(LIB, ctrlGuard, redBolt), rules::Match::No);
    EXPECT_EQ(protectedFrom(LIB, ctrlGuard, greenBolt), rules::Match::Yes);
}

TEST_F(KeywordGrantsRestTest, ChosenTypeProtectionAutomationOffGrantsNothing)
{
    startGame(false, false);
    Server_Card *guard = put(players[0], QStringLiteral("Test Type Guard"));
    guard->setChosenType(QStringLiteral("Goblin"));
    Server_Card *bear = put(players[0], QStringLiteral("Test Bear"));
    Server_Card *goblin = put(players[1], QStringLiteral("Test Goblin"));
    EXPECT_EQ(protectedFrom(LIB, bear, goblin), rules::Match::No);
}

TEST_F(KeywordGrantsRestTest, ChosenTypeLandwalkEnforcesBlockRestrictionAndUndoes)
{
    startGame();
    Server_Card *bear = put(players[0], QStringLiteral("Test Bear"));
    put(players[1], QStringLiteral("Island"));
    Server_Card *blocker1 = put(players[1], QStringLiteral("Test Bear"));
    put(players[2], QStringLiteral("Plains"));
    Server_Card *blocker2 = put(players[2], QStringLiteral("Test Bear"));

    Server_Card *cloak = enter(players[0], QStringLiteral("Test Land Cloak"));
    ASSERT_NE(cloak, nullptr);
    cloak->setParentCard(bear);
    ASSERT_NE(game->getPendingResolve(), nullptr);

    // Before a land type is chosen, keywords are marked unknown so combat doesn't falsely forbid.
    bool kwUnknown = false;
    const QStringList beforeKws = combatKeywordsOf(LIB, bear, &kwUnknown);
    EXPECT_TRUE(kwUnknown);
    EXPECT_TRUE(beforeKws.contains(QStringLiteral("Landwalk:ChosenType")));

    // Basic Land order: Plains(0), Island(1), Swamp(2), Mountain(3), Forest(4).
    GameEventStorage done;
    ASSERT_EQ(answerPrompt(players[0], 1u, done), Response::RespOk);
    ASSERT_EQ(cloak->getChosenType(), QStringLiteral("Island"));

    kwUnknown = true;
    const QStringList afterKws = combatKeywordsOf(LIB, bear, &kwUnknown);
    EXPECT_FALSE(kwUnknown);
    EXPECT_TRUE(afterKws.contains(QStringLiteral("Landwalk:Island")));

    attackAndAdvance(players[0], {bear}, 1);
    EXPECT_NE(block(players[1], blocker1, 0, bear->getId()), Response::RespOk)
        << "defender 1 controls an Island: Islandwalk prevents blocking";

    // Undo clears the choice.
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_TRUE(cloak->getChosenType().isEmpty());

    // Re-set Island and verify defender 2 (controls only Plains) can block.
    cloak->setChosenType(QStringLiteral("Island"));
    bear->setTapped(false);
    game->getCombat().clear();
    attackAndAdvance(players[0], {bear}, 2);
    EXPECT_EQ(block(players[2], blocker2, 0, bear->getId()), Response::RespOk);
}

TEST_F(KeywordGrantsRestTest, YourBasicLandwalkTracksControlledBasicLandTypes)
{
    startGame();
    Server_Card *walker = put(players[0], QStringLiteral("Test Domain Walker"));
    put(players[1], QStringLiteral("Forest"));
    Server_Card *blocker1 = put(players[1], QStringLiteral("Test Bear"));
    put(players[2], QStringLiteral("Plains"));
    Server_Card *blocker2 = put(players[2], QStringLiteral("Test Bear"));

    // Controlling 0 basic lands: no Landwalk: keywords, defender with Forest can block.
    bool kwUnknown = true;
    EXPECT_FALSE(combatKeywordsOf(LIB, walker, &kwUnknown).contains(QStringLiteral("Landwalk:Forest")));
    EXPECT_FALSE(kwUnknown);

    // Put Forest + Island under controller's control.
    put(players[0], QStringLiteral("Forest"));
    put(players[0], QStringLiteral("Island"));
    const QStringList kws = combatKeywordsOf(LIB, walker, &kwUnknown);
    EXPECT_FALSE(kwUnknown);
    EXPECT_TRUE(kws.contains(QStringLiteral("Landwalk:Forest")));
    EXPECT_TRUE(kws.contains(QStringLiteral("Landwalk:Island")));
    EXPECT_FALSE(kws.contains(QStringLiteral("Landwalk:Plains")));

    attackAndAdvance(players[0], {walker}, 1);
    EXPECT_NE(block(players[1], blocker1, 0, walker->getId()), Response::RespOk);

    walker->setTapped(false);
    game->getCombat().clear();
    attackAndAdvance(players[0], {walker}, 2);
    EXPECT_EQ(block(players[2], blocker2, 0, walker->getId()), Response::RespOk);

    // An unscripted face-up permanent makes controlled basic land types uncertain.
    put(players[0], QStringLiteral("Test No Script"));
    combatKeywordsOf(LIB, walker, &kwUnknown);
    EXPECT_TRUE(kwUnknown);
}

TEST_F(KeywordGrantsRestTest, YourBasicLandwalkMarksUnknownWhenTypeChangingStaticIsPresent)
{
    startGame();
    Server_Card *walker = put(players[0], QStringLiteral("Test Domain Walker"));
    put(players[0], QStringLiteral("Test Dual"));
    put(players[1], QStringLiteral("Forest"));
    Server_Card *blocker = put(players[1], QStringLiteral("Test Bear"));

    // Plain subtype AddType$ (without card types or removal) stays decidable via factsOf.
    Server_Card *omen = put(players[0], QStringLiteral("Test Omen"));
    bool kwUnknown = true;
    const QStringList omenKws = combatKeywordsOf(LIB, walker, &kwUnknown);
    EXPECT_FALSE(kwUnknown);
    EXPECT_TRUE(omenKws.contains(QStringLiteral("Landwalk:Island")));
    EXPECT_TRUE(omenKws.contains(QStringLiteral("Landwalk:Forest")));
    EXPECT_TRUE(omenKws.contains(QStringLiteral("Landwalk:Swamp")));

    // An unmodeled type-changing static (Blood Moon-like) makes basic land types unknown:
    // mark unknown=true, include raw Landwalk:YourBasic, omit unreliable Landwalk:<basic>, and don't refuse blocks.
    put(players[2], QStringLiteral("Test Red Moon"));
    kwUnknown = false;
    const QStringList moonKws = combatKeywordsOf(LIB, walker, &kwUnknown);
    EXPECT_TRUE(kwUnknown);
    EXPECT_TRUE(moonKws.contains(QStringLiteral("Landwalk:YourBasic")));
    EXPECT_FALSE(moonKws.contains(QStringLiteral("Landwalk:Forest")));
    EXPECT_FALSE(moonKws.contains(QStringLiteral("Landwalk:Island")));

    attackAndAdvance(players[0], {walker}, 1);
    EXPECT_EQ(block(players[1], blocker, 0, walker->getId()), Response::RespOk)
        << "under an unmodeled type-changing static, Landwalk:YourBasic must not falsely refuse blocks";

    // Even when printed types + plain AddType$ already cover all 5 basic land types, an unmodeled type-changing
    // static can still remove basic land types, so unknown must remain true with the raw keyword.
    Q_UNUSED(omen);
    put(players[0], QStringLiteral("Plains"));
    put(players[0], QStringLiteral("Mountain"));
    kwUnknown = false;
    const QStringList allFiveKws = combatKeywordsOf(LIB, walker, &kwUnknown);
    EXPECT_TRUE(kwUnknown);
    EXPECT_TRUE(allFiveKws.contains(QStringLiteral("Landwalk:YourBasic")));
}

TEST_F(KeywordGrantsRestTest, VariableWardResolvesSVarAndCountersOnDeclineWithUndo)
{
    startGame();
    Server_Card *warden = put(players[1], QStringLiteral("Test Exp Ward"));
    EXPECT_TRUE(combatKeywordsOf(LIB, warden).contains(QStringLiteral("Ward:0")));

    // Give player 1 two experience counters via real spell resolution.
    Server_Card *gain = put(players[1], QStringLiteral("Test Gain Exp"), ZoneNames::STACK);
    GameEventStorage gainGes;
    ASSERT_EQ(resolve(players[1], gain, gainGes), Response::RespOk);
    EXPECT_TRUE(combatKeywordsOf(LIB, warden).contains(QStringLiteral("Ward:2")));

    // Opponent targets warden -> Ward {2} triggers -> decline counters bolt -> undo restores bolt.
    Server_Card *bolt = put(players[0], QStringLiteral("Test Red Bolt"), ZoneNames::STACK);
    ASSERT_EQ(arrowCmd(players[0], bolt, warden), Response::RespOk);
    ASSERT_EQ(offersOf(players[1]).size(), 1);
    ASSERT_EQ(resolveCmd(players[1], offersOf(players[1]).first()), Response::RespOk);
    const PendingResolve *pending = game->getPendingResolve();
    ASSERT_NE(pending, nullptr);
    EXPECT_EQ(pending->spec.kind, PromptSpec::UnlessPay);
    EXPECT_EQ(pending->responderId, players[0]->getPlayerId());
    EXPECT_TRUE(pending->spec.text.contains(QStringLiteral("Pay 2")));

    // Decline (option 1) -> bolt is countered to graveyard.
    GameEventStorage declined;
    ASSERT_EQ(answerPrompt(players[0], 1u, declined), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 1);

    // Undo resolve restores bolt onto stack.
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[1], undone), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 0);
    EXPECT_TRUE(zone(players[0], ZoneNames::STACK)->getCards().contains(bolt));
}

TEST_F(KeywordGrantsRestTest, GrantedHexproofFromMonocoloredBlocksMonocoloredOnly)
{
    startGame();
    Server_Card *hex = put(players[1], QStringLiteral("Test Mono Hex"));
    Server_Card *bear = put(players[1], QStringLiteral("Test Tough Bear"));

    // Opponent's monocolored Red Bolt is refused.
    Server_Card *oppRed = put(players[0], QStringLiteral("Test Red Bolt"), ZoneNames::STACK);
    ASSERT_EQ(arrowCmd(players[0], oppRed, bear), Response::RespOk);
    GameEventStorage r1;
    EXPECT_NE(resolve(players[0], oppRed, r1), Response::RespOk);

    // Opponent's multicolored and colorless bolts resolve.
    Server_Card *multi = put(players[0], QStringLiteral("Test Multi Bolt"), ZoneNames::STACK);
    ASSERT_EQ(arrowCmd(players[0], multi, bear), Response::RespOk);
    GameEventStorage r2;
    EXPECT_EQ(resolve(players[0], multi, r2), Response::RespOk);
    EXPECT_EQ(bear->getDamage(), 2);

    Server_Card *colorless = put(players[0], QStringLiteral("Test Colorless Bolt"), ZoneNames::STACK);
    ASSERT_EQ(arrowCmd(players[0], colorless, bear), Response::RespOk);
    GameEventStorage r3;
    EXPECT_EQ(resolve(players[0], colorless, r3), Response::RespOk);
    EXPECT_EQ(bear->getDamage(), 4);

    // Own monocolored bolt resolves (Hexproof only stops opponents).
    Server_Card *ownRed = put(players[1], QStringLiteral("Test Red Bolt"), ZoneNames::STACK);
    ASSERT_EQ(arrowCmd(players[1], ownRed, bear), Response::RespOk);
    GameEventStorage r4;
    EXPECT_EQ(resolve(players[1], ownRed, r4), Response::RespOk);
    EXPECT_EQ(bear->getDamage(), 6);

    // Removing the grantor allows opponent's Red Bolt to resolve.
    CardToMove mv;
    mv.set_card_id(hex->getId());
    GameEventStorage moveGes;
    ASSERT_EQ(players[1]->moveCard(moveGes, zone(players[1], ZoneNames::TABLE), {&mv},
                                   zone(players[1], ZoneNames::GRAVE), 0, 0),
              Response::RespOk);
    EXPECT_EQ(resolve(players[0], oppRed, r1), Response::RespOk);
}

TEST_F(KeywordGrantsRestTest, GrantedToxicMatchesCombatPoison)
{
    startGame();
    put(players[0], QStringLiteral("Test Toxic Grant"));
    Server_Card *bear = put(players[0], QStringLiteral("Test Bear"));
    EXPECT_TRUE(combatKeywordsOf(LIB, bear).contains(QStringLiteral("Toxic:1")));

    attackAndAdvance(players[0], {bear}, 1);
    Command_ConfirmCombat confirmBlock;
    confirmBlock.set_step(Command_ConfirmCombat::BLOCKERS);
    ResponseContainer rc(0);
    GameEventStorage blkGes;
    ASSERT_EQ(players[1]->cmdConfirmCombat(confirmBlock, rc, blkGes), Response::RespOk);

    // #1295 automated Toxic on combat damage: a granted Toxic:1 is read like a printed one, so the damage is dealt and
    // the defender also gets a poison counter.
    Command_DealCombatDamage dmg;
    ResponseContainer dmgRc(0);
    GameEventStorage dmgGes;
    EXPECT_EQ(players[0]->cmdDealCombatDamage(dmg, dmgRc, dmgGes), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 38);
    const Server_Counter *poison = players[1]->getCounters().value(players[1]->getPoisonCounterId(), nullptr);
    ASSERT_NE(poison, nullptr);
    EXPECT_EQ(poison->getCount(), 1);
}

} // namespace
