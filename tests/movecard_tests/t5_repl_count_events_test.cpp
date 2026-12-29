/** @file t5_repl_count_events_test.cpp
 *  @brief T5b-REPL-COUNT-EVENTS: amount-modifier replacement lines applied by the server: opponents' tokens
 *         (ValidPlayer$ Opponent), a prevented life gain, a life-total gate, and a LifeReduced IsPresent gate.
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
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_designation.pb.h>
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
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
    // Creates a Clue token.
    {"cluemaker",
     "Name:Test Clue Maker\nManaCost:1 U\nTypes:Sorcery\nA:SP$ Token | TokenScript$ c_a_clue_draw | TokenOwner$ You\n"},
    // Bloodspatter Vampire: an opponent's Clue becomes a Blood.
    {"tokenThief", "Name:Test Token Thief\nManaCost:2 B\nTypes:Enchantment\n"
                   "R:Event$ CreateToken | ActiveZones$ Battlefield | ValidPlayer$ Opponent | ValidToken$ Clue | "
                   "ReplaceWith$ TokenReplace | Description$ x\n"
                   "SVar:TokenReplace:DB$ ReplaceToken | Type$ ReplaceToken | TokenScript$ c_a_blood_draw\n"},
    // Sulfuric Vortex: no player gains life.
    {"noGain", "Name:Test No Gain\nManaCost:2 R\nTypes:Enchantment\n"
               "R:Event$ GainLife | ActiveZones$ Battlefield | Prevent$ True | Description$ x\n"},
    // Phial of Galadriel: twice the life while at 5 or less.
    {"phial", "Name:Test Phial\nManaCost:2 W\nTypes:Enchantment\n"
              "R:Event$ GainLife | ActiveZones$ Battlefield | CheckSVar$ Y | SVarCompare$ LE5 | ValidPlayer$ You | "
              "ReplaceWith$ GainDouble | Description$ x\n"
              "SVar:GainDouble:DB$ ReplaceEffect | VarName$ LifeGained | VarValue$ X\n"
              "SVar:X:ReplaceCount$LifeGained/Twice\nSVar:Y:Count$YourLifeTotal\n"},
    // Worship: the damage floor only while its controller has a creature.
    {"worshipCreature",
     "Name:Test Worship Creature\nManaCost:2 W\nTypes:Enchantment\n"
     "R:Event$ LifeReduced | ActiveZones$ Battlefield | ValidPlayer$ You.lifeGE1 | Result$ LT1 | IsDamage$ True | "
     "IsPresent$ Creature.YouCtrl | ReplaceWith$ ReduceLoss | Description$ x\n"
     "SVar:ReduceLoss:DB$ ReplaceEffect | VarName$ Amount | VarValue$ X\n"
     "SVar:X:ReplaceCount$Amount/LimitMax.Difference\nSVar:Difference:Count$YourLifeTotal/Minus.1\n"},
    // Bloodletter of Aclazotz: an opponent's life loss doubles during the holder's turn.
    {"bloodletter", "Name:Test Bloodletter\nManaCost:2 B\nTypes:Enchantment\n"
                    "R:Event$ LifeReduced | ValidPlayer$ Opponent | PlayerTurn$ True | ReplaceWith$ LoseTwice | "
                    "ActiveZones$ Battlefield | Description$ x\n"
                    "SVar:LoseTwice:DB$ ReplaceEffect | VarName$ Amount | VarValue$ ReplaceCount$Amount/Twice\n"},
    // A made-up doubler gated on its controller having a creature (#1976: the gate is now read).
    {"gatedLetter", "Name:Test Gated Letter\nManaCost:2 B\nTypes:Enchantment\n"
                    "R:Event$ LifeReduced | ValidPlayer$ Opponent | PlayerTurn$ True | IsPresent$ Creature.YouCtrl | "
                    "ReplaceWith$ "
                    "LoseTwice | ActiveZones$ Battlefield | Description$ x\n"
                    "SVar:LoseTwice:DB$ ReplaceEffect | VarName$ Amount | VarValue$ ReplaceCount$Amount/Twice\n"},
    {"selfDrain", "Name:Test Self Drain\nManaCost:B\nTypes:Sorcery\nA:SP$ LoseLife | Defined$ You | LifeAmount$ 3\n"},
    {"drain",
     "Name:Test Drain\nManaCost:B\nTypes:Sorcery\nA:SP$ LoseLife | Defined$ Player.Opponent | LifeAmount$ 5\n"},
    // Archon of Coronation: while its controller is the monarch, damage doesn't cause them to lose life.
    {"archon", "Name:Test Archon\nManaCost:3 W\nTypes:Creature Angel\nPT:3/3\n"
               "R:Event$ LifeReduced | ValidPlayer$ You | IsDamage$ True | Monarch$ True | Layer$ CantHappen | "
               "ActiveZones$ Battlefield | Description$ x\n"},
    // The same prevention, gated on its controller having a creature (#1976: the prevent branch reads the gate).
    {"gatedGuard", "Name:Test Gated Guard\nManaCost:1 W\nTypes:Enchantment\n"
                   "R:Event$ LifeReduced | ValidPlayer$ You | IsDamage$ True | Monarch$ True | IsPresent$ "
                   "Creature.YouCtrl | Layer$ CantHappen | ActiveZones$ Battlefield | Description$ x\n"},
    // A mana ability paid with life (#1976: Bloodletter doubles the payment, and undo gives back what it cost).
    {"lifeWell", "Name:Test Life Well\nManaCost:2\nTypes:Artifact\nA:AB$ Mana | Cost$ PayLife<2> | Produced$ B\n"},
    {"lifeSpell", "Name:Test Life Spell\nManaCost:no cost\nTypes:Instant\n"
                  "A:SP$ Draw | Cost$ PayLife<2> | NumCards$ 1\n"},
    {"gainThree", "Name:Test Gain Three\nManaCost:1 W\nTypes:Sorcery\nA:SP$ GainLife | Defined$ You | LifeAmount$ 3\n"},
    {"bolt", "Name:Test Bolt\nManaCost:R\nTypes:Instant\nA:SP$ DealDamage | Defined$ Player.Opponent | NumDmg$ 5\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
};

const char *kTokenScripts[][2] = {
    {"c_a_clue_draw", "Name:Clue\nTypes:Artifact Clue\n"},
    {"c_a_blood_draw", "Name:Blood\nTypes:Artifact Blood\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Clue Maker", "Test Token Thief", "Test No Gain", "Test Phial", "Test Worship Creature",
          "Test Bloodletter", "Test Drain", "Test Archon", "Test Gain Three", "Test Bolt", "Test Life Well",
          "Test Gated Letter", "Test Gated Guard", "Test Self Drain", "Test Life Spell"}) {
        for (int i = 0; i < 3; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T5ReplCountEventsTest : public ::testing::Test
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
        for (const auto &[path, text] : kTokenScripts) {
            server.library.addTokenScript(path, text);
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

    void startGame()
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
                          .commanderRules = false,
                          .automateCardEffects = true};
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

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    static int countNamed(Server_Player *player, const char *zoneName, const QString &name)
    {
        int n = 0;
        for (const Server_Card *card : zone(player, zoneName)->getCards()) {
            n += card->getName() == name ? 1 : 0;
        }
        return n;
    }

    static int life(const Server_Player *player)
    {
        return player->getLifeTotal();
    }

    void setLife(Server_Player *player, int value)
    {
        GameEventStorage ges;
        player->changeLife(value - life(player), ges);
    }

    void table(Server_Player *player, const char *name, int copies = 1)
    {
        for (int i = 0; i < copies; ++i) {
            put(player, name, ZoneNames::TABLE);
        }
    }

    Response::ResponseCode run(Server_Player *caster, const char *name, GameEventStorage &ges)
    {
        return resolve(caster, put(caster, name, ZoneNames::STACK), ges);
    }
};

TEST_F(T5ReplCountEventsTest, OpponentsClueBecomesBlood)
{
    startGame();
    table(players[0], "Test Token Thief");
    GameEventStorage ges;
    ASSERT_EQ(run(players[1], "Test Clue Maker", ges), Response::RespOk);
    EXPECT_EQ(countNamed(players[1], ZoneNames::TABLE, "Blood"), 1);
    EXPECT_EQ(countNamed(players[1], ZoneNames::TABLE, "Clue"), 0);
    // The holder's own token is not an opponent's: it stays a Clue.
    GameEventStorage own;
    ASSERT_EQ(run(players[0], "Test Clue Maker", own), Response::RespOk);
    EXPECT_EQ(countNamed(players[0], ZoneNames::TABLE, "Clue"), 1);
    EXPECT_EQ(countNamed(players[0], ZoneNames::TABLE, "Blood"), 0);
}

TEST_F(T5ReplCountEventsTest, GainIsPreventedForEveryPlayer)
{
    startGame();
    table(players[0], "Test No Gain");
    GameEventStorage ges;
    ASSERT_EQ(run(players[0], "Test Gain Three", ges), Response::RespOk);
    EXPECT_EQ(life(players[0]), 40);
    GameEventStorage other;
    ASSERT_EQ(run(players[1], "Test Gain Three", other), Response::RespOk);
    EXPECT_EQ(life(players[1]), 40); // "if a player would gain life" names no player
}

TEST_F(T5ReplCountEventsTest, GainDoublesOnlyAtFiveOrLessAndUndoes)
{
    startGame();
    table(players[0], "Test Phial");
    GameEventStorage high;
    ASSERT_EQ(run(players[0], "Test Gain Three", high), Response::RespOk);
    EXPECT_EQ(life(players[0]), 43); // 40: the gate is false
    setLife(players[0], 4);
    GameEventStorage low;
    ASSERT_EQ(run(players[0], "Test Gain Three", low), Response::RespOk);
    EXPECT_EQ(life(players[0]), 10); // 4 + 3 * 2
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(life(players[0]), 4);
}

TEST_F(T5ReplCountEventsTest, DamageIsADoubledLossToo)
{
    startGame();
    table(players[0], "Test Bloodletter");
    game->setActivePlayer(players[0]->getPlayerId());
    GameEventStorage ges;
    ASSERT_EQ(run(players[0], "Test Bolt", ges), Response::RespOk);
    EXPECT_EQ(life(players[1]), 30); // damage is life loss: 5 becomes 10 on the holder's turn
}

TEST_F(T5ReplCountEventsTest, PhialLeavesAnOpponentsGainAlone)
{
    startGame();
    table(players[0], "Test Phial");
    setLife(players[0], 4);
    setLife(players[1], 4);
    GameEventStorage ges;
    ASSERT_EQ(run(players[1], "Test Gain Three", ges), Response::RespOk);
    EXPECT_EQ(life(players[1]), 7); // its You line is not about an opponent's gain, even with the gate true
}

TEST_F(T5ReplCountEventsTest, OpponentLossDoublesOnlyOnTheHoldersTurn)
{
    startGame();
    table(players[0], "Test Bloodletter");
    game->setActivePlayer(players[0]->getPlayerId());
    GameEventStorage own;
    ASSERT_EQ(run(players[0], "Test Drain", own), Response::RespOk);
    EXPECT_EQ(life(players[1]), 30); // 40 - 5 * 2

    game->setActivePlayer(players[1]->getPlayerId());
    GameEventStorage other;
    ASSERT_EQ(run(players[0], "Test Drain", other), Response::RespOk);
    EXPECT_EQ(life(players[1]), 25); // not the holder's turn: no doubling
}

TEST_F(T5ReplCountEventsTest, ADoubledLifePaymentIsUndoneInFull)
{
    // #1976: an opponent pays 2 life on the Bloodletter holder's turn and loses 4; undo gives back all 4.
    startGame();
    table(players[0], "Test Bloodletter");
    table(players[1], "Test Life Well");
    game->setActivePlayer(players[0]->getPlayerId());
    Server_Card *well = nullptr;
    for (Server_Card *card : zone(players[1], ZoneNames::TABLE)->getCards()) {
        if (card->getName() == QLatin1String("Test Life Well")) {
            well = card;
        }
    }
    ASSERT_NE(well, nullptr);
    GameCommand command;
    auto *tap = command.MutableExtension(Command_TapForMana::ext);
    tap->set_card_id(well->getId());
    tap->set_ability_index(0);
    ResponseContainer rc(0);
    GameEventStorage paid;
    ASSERT_EQ(players[1]->processGameCommand(command, rc, paid), Response::RespOk);
    EXPECT_EQ(life(players[1]), 36);
    Command_UndoMana undo;
    GameEventStorage undone;
    ASSERT_EQ(players[1]->cmdUndoMana(undo, rc, undone), Response::RespOk);
    EXPECT_EQ(life(players[1]), 40);

    // Off the holder's turn the payment is 2, and undo gives back 2.
    game->setActivePlayer(players[1]->getPlayerId());
    GameEventStorage paid2;
    ASSERT_EQ(players[1]->processGameCommand(command, rc, paid2), Response::RespOk);
    EXPECT_EQ(life(players[1]), 38);
    GameEventStorage undone2;
    ASSERT_EQ(players[1]->cmdUndoMana(undo, rc, undone2), Response::RespOk);
    EXPECT_EQ(life(players[1]), 40);
}

TEST_F(T5ReplCountEventsTest, ADoubledLifeCostOnASpellIsUndoneInFull)
{
    // #1976: the pay step's life cost doubles on the Bloodletter holder's turn; undo gives back what it cost.
    startGame();
    table(players[0], "Test Bloodletter");
    game->setActivePlayer(players[0]->getPlayerId());
    Server_Card *spell = put(players[1], "Test Life Spell", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    Command_PayCost pay;
    pay.set_card_id(spell->getId());
    ResponseContainer rc(0);
    GameEventStorage paid;
    ASSERT_EQ(players[1]->cmdPayCost(pay, rc, paid), Response::RespOk);
    EXPECT_EQ(life(players[1]), 36);
    Command_UndoMana undo;
    GameEventStorage undone;
    ASSERT_EQ(players[1]->cmdUndoMana(undo, rc, undone), Response::RespOk);
    EXPECT_EQ(life(players[1]), 40);
}

TEST_F(T5ReplCountEventsTest, MonarchPreventsDamageLoss)
{
    startGame();
    table(players[1], "Test Archon");
    setLife(players[1], 10);
    GameEventStorage notMonarch;
    ASSERT_EQ(run(players[0], "Test Bolt", notMonarch), Response::RespOk);
    EXPECT_EQ(life(players[1]), 5); // not the monarch: the damage is taken

    GameEventStorage setup;
    game->setDesignationHolder(Command_SetDesignation::MONARCH, players[1]->getPlayerId(), setup);
    setLife(players[1], 10);
    GameEventStorage monarch;
    ASSERT_EQ(run(players[0], "Test Bolt", monarch), Response::RespOk);
    EXPECT_EQ(life(players[1]), 10); // the monarch's Archon prevents the loss

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(life(players[1]), 10); // nothing was lost, so undo gives nothing back
}

TEST_F(T5ReplCountEventsTest, AGatedPreventAppliesOnlyWhileItsGateHolds)
{
    // #1976: the prevent branch reads the line's gate, as the floor does.
    startGame();
    table(players[1], "Test Gated Guard");
    GameEventStorage setup;
    game->setDesignationHolder(Command_SetDesignation::MONARCH, players[1]->getPlayerId(), setup);
    setLife(players[1], 10);
    GameEventStorage without;
    ASSERT_EQ(run(players[0], "Test Bolt", without), Response::RespOk);
    EXPECT_EQ(life(players[1]), 5); // no creature: the gate is false, so the damage lands

    table(players[1], "Test Bear");
    setLife(players[1], 10);
    GameEventStorage with;
    ASSERT_EQ(run(players[0], "Test Bolt", with), Response::RespOk);
    EXPECT_EQ(life(players[1]), 10); // the creature holds the gate
}

TEST_F(T5ReplCountEventsTest, WorshipFloorNeedsAControlledCreature)
{
    startGame();
    table(players[1], "Test Worship Creature");
    setLife(players[1], 1);
    GameEventStorage without;
    ASSERT_EQ(run(players[0], "Test Bolt", without), Response::RespOk);
    EXPECT_EQ(life(players[1]), -4); // no creature: the floor does not apply

    setLife(players[1], 1);
    table(players[1], "Test Bear");
    GameEventStorage with;
    ASSERT_EQ(run(players[0], "Test Bolt", with), Response::RespOk);
    EXPECT_EQ(life(players[1]), 1); // the creature holds the floor
}

TEST_F(T5ReplCountEventsTest, BloodletterLeavesItsHoldersOwnLossAlone)
{
    startGame();
    table(players[0], "Test Bloodletter");
    game->setActivePlayer(players[0]->getPlayerId());
    GameEventStorage ges;
    ASSERT_EQ(run(players[0], "Test Self Drain", ges), Response::RespOk);
    EXPECT_EQ(life(players[0]), 37); // only opponents' losses double
}

TEST_F(T5ReplCountEventsTest, ArchonLeavesLossThatIsNotDamage)
{
    startGame();
    table(players[1], "Test Archon");
    GameEventStorage setup;
    game->setDesignationHolder(Command_SetDesignation::MONARCH, players[1]->getPlayerId(), setup);
    GameEventStorage ges;
    ASSERT_EQ(run(players[0], "Test Drain", ges), Response::RespOk);
    EXPECT_EQ(life(players[1]), 35); // "damage doesn't cause you to lose life": a plain loss still happens
}

TEST_F(T5ReplCountEventsTest, AGatedDoublerAppliesOnlyWhileItsGateHolds)
{
    // #1976: the prevent and doubling branches read the line's gate, as the floor does.
    startGame();
    table(players[0], "Test Gated Letter");
    game->setActivePlayer(players[0]->getPlayerId());
    GameEventStorage without;
    ASSERT_EQ(run(players[0], "Test Drain", without), Response::RespOk);
    EXPECT_EQ(life(players[1]), 35); // no creature: no doubling

    table(players[0], "Test Bear");
    GameEventStorage with;
    ASSERT_EQ(run(players[0], "Test Drain", with), Response::RespOk);
    EXPECT_EQ(life(players[1]), 25); // 35 - 5 * 2
}

TEST_F(T5ReplCountEventsTest, DoublingComesBeforeTheFloor)
{
    // CR 616.1: the losing player orders the replacements; doubling first, then Worship's floor, keeps them at 1.
    startGame();
    table(players[0], "Test Bloodletter");
    table(players[1], "Test Worship Creature");
    table(players[1], "Test Bear");
    game->setActivePlayer(players[0]->getPlayerId());
    setLife(players[1], 6);
    GameEventStorage ges;
    ASSERT_EQ(run(players[0], "Test Bolt", ges), Response::RespOk);
    EXPECT_EQ(life(players[1]), 1);
}

} // namespace
