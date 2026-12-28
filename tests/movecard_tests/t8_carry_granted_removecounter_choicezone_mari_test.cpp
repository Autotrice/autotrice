// Picked up by the tests/movecard_tests *_test.cpp glob (develop removed test-list.cmake in #3694).
/** @file t8_carry_granted_removecounter_choicezone_mari_test.cpp
 *  @brief Mari, the Killing Quill: a granted DamageDone trigger whose RemoveCounter picks from `Choices$ ...
 *         OwnedBy TriggeredTarget | ChoiceZone$ Exile`, and the dies trigger exiling with a HIT counter.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_gap_recorder.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_deal_combat_damage.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/commands.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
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

// Mari, the Killing Quill (shape): exiles dying opposing creatures with HIT counters and grants a combat-damage
// trigger that removes one from an exiled card owned by the damaged player.
const char *kMari =
    "Name:Test Mari\nManaCost:1 B B\nTypes:Legendary Creature Vampire Assassin\nPT:3/2\n"
    "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Creature.OppCtrl | "
    "TriggerZones$ Battlefield | Execute$ TrigChange\n"
    "SVar:TrigChange:DB$ ChangeZone | Defined$ TriggeredNewCardLKICopy | Origin$ Graveyard | Destination$ Exile | "
    "WithCountersType$ HIT\n"
    "S:Mode$ Continuous | Affected$ Assassin.YouCtrl,Mercenary.YouCtrl,Rogue.YouCtrl | AddKeyword$ Deathtouch | "
    "AddTrigger$ TrigCombatDamagePlayer\n"
    "SVar:TrigCombatDamagePlayer:Mode$ DamageDone | ValidSource$ Card.Self | ValidTarget$ Player | "
    "CombatDamage$ True | TriggerZones$ Battlefield | OptionalDecider$ You | Execute$ TrigRemove\n"
    "SVar:TrigRemove:DB$ RemoveCounter | CounterType$ HIT | RememberRemoved$ True | "
    "Choices$ Card.counters_GE1_HIT+OwnedBy TriggeredTarget | ChoiceZone$ Exile | SubAbility$ DBDraw\n"
    "SVar:DBDraw:DB$ Draw | SubAbility$ DBTreasure | ConditionCheckSVar$ X\n"
    "SVar:DBTreasure:DB$ Token | ConditionCheckSVar$ X | TokenAmount$ 2 | TokenScript$ c_a_treasure_sac | "
    "SubAbility$ DBCleanup\n"
    "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
    "SVar:X:Count$RememberedSize\n";

const char *kTreasure = "Name:Treasure Token\nManaCost:no cost\nTypes:Artifact Treasure\nOracle:\n";
const char *kBear = "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n";
const char *kRemover =
    "Name:Test Remover\nManaCost:2\nTypes:Artifact\n"
    "A:AB$ RemoveCounter | Cost$ 0 | CounterType$ HIT | CounterNum$ 1 | Choices$ Card.counters_GE1_HIT | "
    "ChoiceZone$ Exile\n";
const char *kOwnerRemover =
    "Name:Test Owner Remover\nManaCost:2\nTypes:Artifact\n"
    "A:AB$ RemoveCounter | Cost$ 0 | CounterType$ HIT | Choices$ Card.counters_GE1_HIT+OwnedBy Opponent | "
    "ChoiceZone$ Exile\n";

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Bear", "Test Remover", "Test Owner Remover", "Test Mari"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T8CarryMariRuntime : public ::testing::Test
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
        server.library.addScript("mari", kMari);
        server.library.addTokenScript("c_a_treasure_sac", kTreasure);
        server.library.addScript("bear", kBear);
        server.library.addScript("remover", kRemover);
        server.library.addScript("ownerremover", kOwnerRemover);
        server.library.addScript("forest", "Name:Forest\nTypes:Basic Land Forest\n");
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

    static Server_CardZone *zone(Server_Player *p, const char *name)
    {
        return p->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from the library to @p to and returns it.
    static Server_Card *put(Server_Player *player, const QString &name, const char *to)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *dest = player->getZones().value(to);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                const QList<Server_Card *> before = dest->getCards();
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, dest, 0, 0), Response::RespOk);
                for (Server_Card *moved : dest->getCards()) {
                    if (!before.contains(moved)) {
                        return moved;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static Server_Card *onTable(Server_Player *p, const QString &name)
    {
        for (Server_Card *c : zone(p, ZoneNames::TABLE)->getCards()) {
            if (c->getName() == name) {
                return c;
            }
        }
        return nullptr;
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        const Response::ResponseCode code = player->cmdResolveCard(cmd, rc, ges);
        if (code != Response::RespOk) {
            for (const gaplog::GapRecord &gap : player->getGame()->gapRecorder().snapshot().gaps) {
                ADD_FAILURE() << gap.code.toStdString() << ": " << gap.detail.toStdString();
            }
        }
        return code;
    }
};

} // namespace

TEST(T8CarryMari, WholeFaceIsAutomated)
{
    rules::CardScriptLibrary library;
    library.addScript("testmari", kMari);
    const auto lookup = library.find(QStringLiteral("Test Mari"));
    ASSERT_TRUE(lookup);
    const rules::FaceSupport support = rules::checkSupport(lookup.script->faces[0]);
    EXPECT_FALSE(support.vetoed) << support.vetoReasons.join(", ").toStdString();
    for (const rules::AbilitySupport &a : support.abilities) {
        EXPECT_TRUE(a.supported) << a.source.toStdString() << ": " << a.reasons.join(", ").toStdString();
    }
}

TEST(T8CarryMari, OtherChoiceZonesAndKindsStayRefused)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    const QString reason = QStringLiteral("param:RemoveCounter.ChoiceZone");
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse("DB$ RemoveCounter | CounterType$ HIT | CounterNum$ 1 | "
                                                      "Choices$ Card | ChoiceZone$ Exile"))
                    .isEmpty());
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse("DB$ RemoveCounter | CounterType$ HIT | CounterNum$ 1 | "
                                                      "Choices$ Card | ChoiceZone$ Graveyard"))
                    .contains(reason));
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse("DB$ RemoveCounter | CounterType$ Any | CounterNum$ 1 | "
                                                      "Choices$ Card | ChoiceZone$ Exile"))
                    .contains(reason));
}

TEST_F(T8CarryMariRuntime, RemovesAHitCounterFromExileAndUndoes)
{
    startGame();
    Server_Card *exiled = put(players[0], "Test Bear", ZoneNames::EXILE);
    ASSERT_NE(exiled, nullptr);
    const int hit = exiled->counterIdForType(QStringLiteral("HIT"));
    ASSERT_TRUE(exiled->setCounterWithType(hit, QStringLiteral("HIT"), 2)); // named, as Mari's exile puts it
    Server_Card *remover = put(players[0], "Test Remover", ZoneNames::TABLE);
    ASSERT_NE(remover, nullptr);
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(remover->getId());
        cmd.set_ability_index(0);
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdActivateAbility(cmd, rc, ges), Response::RespOk);
        ges.sendToGame(game);
    }
    const QList<Server_Card *> stack = zone(players[0], ZoneNames::STACK)->getCards();
    ASSERT_FALSE(stack.isEmpty());
    ASSERT_EQ(resolve(players[0], stack.last()), Response::RespOk);
    EXPECT_EQ(exiled->getCounter(hit), 1);
    Command_UndoResolve undoCmd;
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdUndoResolve(undoCmd, rc, ges), Response::RespOk);
    EXPECT_EQ(exiled->getCounter(hit), 2);
}

TEST_F(T8CarryMariRuntime, RemovesFromAnOpponentsExiledCardOwnedByThem)
{
    startGame();
    Server_Card *exiled = put(players[1], "Test Bear", ZoneNames::EXILE);
    ASSERT_NE(exiled, nullptr);
    const int hit = exiled->counterIdForType(QStringLiteral("HIT"));
    ASSERT_TRUE(exiled->setCounterWithType(hit, QStringLiteral("HIT"), 2));
    Server_Card *remover = put(players[0], "Test Owner Remover", ZoneNames::TABLE);
    ASSERT_NE(remover, nullptr);
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(remover->getId());
        cmd.set_ability_index(0);
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdActivateAbility(cmd, rc, ges), Response::RespOk);
        ges.sendToGame(game);
    }
    const QList<Server_Card *> stack = zone(players[0], ZoneNames::STACK)->getCards();
    ASSERT_FALSE(stack.isEmpty());
    ASSERT_EQ(resolve(players[0], stack.last()), Response::RespOk);
    EXPECT_EQ(exiled->getCounter(hit), 1);
    Command_UndoResolve undoCmd;
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdUndoResolve(undoCmd, rc, ges), Response::RespOk);
    EXPECT_EQ(exiled->getCounter(hit), 2);
}

TEST_F(T8CarryMariRuntime, DiesTriggerExilesWithAHitCounter)
{
    startGame();
    Server_Card *mari = put(players[0], "Test Mari", ZoneNames::TABLE);
    ASSERT_NE(mari, nullptr);
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(players[1]->getPlayerId());
        cmd->set_start_zone(ZoneNames::TABLE);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(bear->getId());
        cmd->set_target_player_id(players[1]->getPlayerId());
        cmd->set_target_zone(ZoneNames::GRAVE);
        cmd->set_x(0);
        cmd->set_y(0);
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(players[1]->processGameCommand(command, rc, ges), Response::RespOk);
        ges.sendToGame(game);
    }
    Server_Card *offer = nullptr;
    for (Server_Card *c : zone(players[0], ZoneNames::STACK)->getCards()) {
        if (c->isOfferedTrigger()) {
            offer = c;
        }
    }
    ASSERT_NE(offer, nullptr) << "Mari's dies trigger is offered";
    ASSERT_EQ(resolve(players[0], offer), Response::RespOk);
    ASSERT_EQ(zone(players[1], ZoneNames::EXILE)->getCards().size(), 1);
    Server_Card *exiled = zone(players[1], ZoneNames::EXILE)->getCards().first();
    EXPECT_EQ(exiled->getCounter(exiled->counterIdForType(QStringLiteral("HIT"))), 1);
    Command_UndoResolve undoCmd;
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdUndoResolve(undoCmd, rc, ges), Response::RespOk);
    EXPECT_TRUE(zone(players[1], ZoneNames::EXILE)->getCards().isEmpty());
    EXPECT_EQ(zone(players[1], ZoneNames::GRAVE)->getCards().size(), 1);
}

TEST_F(T8CarryMariRuntime, GrantedCombatTriggerRemovesHitDrawsAndMakesTreasures)
{
    startGame();
    Server_Card *exiled = put(players[1], "Test Bear", ZoneNames::EXILE);
    ASSERT_NE(exiled, nullptr);
    const int hit = exiled->counterIdForType(QStringLiteral("HIT"));
    ASSERT_TRUE(exiled->setCounterWithType(hit, QStringLiteral("HIT"), 1));
    Server_Card *mari = put(players[0], "Test Mari", ZoneNames::TABLE);
    ASSERT_NE(mari, nullptr);
    game->setActivePhase(5);
    ResponseContainer rc(0);
    {
        Command_DeclareAttacker cmd;
        cmd.set_card_id(mari->getId());
        cmd.set_defender_player_id(players[1]->getPlayerId());
        cmd.set_defender_card_id(-1);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdDeclareAttacker(cmd, rc, ges), Response::RespOk);
    }
    {
        Command_ConfirmCombat confirm;
        confirm.set_step(Command_ConfirmCombat::ATTACKERS);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdConfirmCombat(confirm, rc, ges), Response::RespOk);
        game->setActivePhase(6);
        Command_ConfirmCombat blocks;
        blocks.set_step(Command_ConfirmCombat::BLOCKERS);
        GameEventStorage g2;
        ASSERT_EQ(players[1]->cmdConfirmCombat(blocks, rc, g2), Response::RespOk);
    }
    {
        Command_DealCombatDamage cmd;
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdDealCombatDamage(cmd, rc, ges), Response::RespOk);
        ges.sendToGame(game);
    }
    Server_Card *offer = nullptr;
    for (Server_Card *c : zone(players[0], ZoneNames::STACK)->getCards()) {
        if (c->isOfferedTrigger()) {
            offer = c;
        }
    }
    ASSERT_NE(offer, nullptr) << "the granted trigger is offered";
    const int hand = zone(players[0], ZoneNames::HAND)->getCards().size();
    ASSERT_EQ(resolve(players[0], offer), Response::RespOk);
    EXPECT_EQ(exiled->getCounter(hit), 0);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), hand + 1);
    int treasures = 0;
    for (const Server_Card *c : zone(players[0], ZoneNames::TABLE)->getCards()) {
        treasures += c->getName() == "Treasure Token" ? 1 : 0;
    }
    EXPECT_EQ(treasures, 2);
    Command_UndoResolve undoCmd;
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdUndoResolve(undoCmd, rc, ges), Response::RespOk);
    EXPECT_EQ(exiled->getCounter(hit), 1);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), hand);
    int treasuresAfter = 0;
    for (const Server_Card *c : zone(players[0], ZoneNames::TABLE)->getCards()) {
        treasuresAfter += c->getName() == "Treasure Token" ? 1 : 0;
    }
    EXPECT_EQ(treasuresAfter, 0);
}
