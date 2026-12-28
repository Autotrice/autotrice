/** @file object_identity_rest_test.cpp
 *  @brief OBJECT-IDENTITY-REST: a part of a resolve sees what an earlier part put onto the battlefield the way it
 *         entered (its counters), the cards of one part still enter as one batch, and a delayed trigger or an "until it
 *         leaves the battlefield" exile acts only on the object it named (CR 400.7). Scripts are made-up cards.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_exile_links.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (this test is in grouped-tests.cmake).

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
    {"lift", "Name:Test Lift\nManaCost:B\nTypes:Sorcery\nA:SP$ ChangeZone | Origin$ Graveyard | Destination$ "
             "Battlefield | ValidTgts$ Creature | RememberChanged$ True | SubAbility$ DBGain\n"
             "SVar:DBGain:DB$ GainLife | Defined$ You | LifeAmount$ X | SubAbility$ DBCleanup\n"
             "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\nSVar:X:Remembered$CardToughness\n"},
    {"liftmaker", "Name:Test Lift Maker\nManaCost:B\nTypes:Sorcery\nA:SP$ ChangeZone | Origin$ Graveyard | "
                  "Destination$ Battlefield | ValidTgts$ Creature | SubAbility$ DBToken\n"
                  "SVar:DBToken:DB$ Token | TokenScript$ g_1_1_testcounter | TokenAmount$ 1\n"},
    {"twomaker", "Name:Test Two Maker\nManaCost:G\nTypes:Sorcery\nA:SP$ Token | TokenScript$ g_1_1_testooze | "
                 "TokenAmount$ 1 | SubAbility$ DBToken\n"
                 "SVar:DBToken:DB$ Token | TokenScript$ g_1_1_testcounter | TokenAmount$ 2\n"},
    {"eachmaker", "Name:Test Each Maker\nManaCost:G\nTypes:Sorcery\nA:SP$ RepeatEach | RepeatPlayers$ Player | "
                  "RepeatSubAbility$ DBToken\n"
                  "SVar:DBToken:DB$ Token | TokenScript$ g_1_1_testcounter | TokenAmount$ 1\n"},
    {"fixed", "Name:Test Fixed\nManaCost:2\nTypes:Creature Golem\nPT:2/2\nK:etbCounter:P1P1:2\n"},
    {"watcher", "Name:Test Watcher\nManaCost:2\nTypes:Enchantment\n"
                "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Creature.powerGE4 | "
                "TriggerZones$ Battlefield | Execute$ TrigGain | TriggerDescription$ big\n"
                "SVar:TrigGain:DB$ GainLife | Defined$ You | LifeAmount$ 1\n"},
    {"clone", "Name:Test Clone\nManaCost:3 U\nTypes:Creature Shapeshifter\nPT:0/0\n"
              "K:ETBReplacement:Copy:DBCopy:Optional\nSVar:DBCopy:DB$ Clone | Choices$ Creature.Other\n"},
    {"doom", "Name:Test Doom\nManaCost:1 B\nTypes:Sorcery\nA:SP$ Tap | ValidTgts$ Creature | SubAbility$ Delay\n"
             "SVar:Delay:DB$ DelayedTrigger | Mode$ Phase | Phase$ End of Turn | RememberObjects$ Targeted | Execute$ "
             "Kill | TriggerDescription$ Destroy it at end of turn.\n"
             "SVar:Kill:DB$ Destroy | Defined$ DelayTriggerRememberedLKI\n"},
    {"rise", "Name:Test Rise\nManaCost:B\nTypes:Instant\nA:SP$ Pump | ValidTgts$ Creature | NumAtt$ +1 | "
             "SubAbility$ Delay\n"
             "SVar:Delay:DB$ DelayedTrigger | Mode$ ChangesZone | RememberObjects$ Targeted | ValidCard$ "
             "Card.IsTriggerRemembered | Origin$ Battlefield | Destination$ Graveyard | ThisTurn$ True | Execute$ "
             "Return | TriggerDescription$ When it dies, return it.\n"
             "SVar:Return:DB$ ChangeZone | Defined$ DelayTriggerRememberedLKI | Origin$ Graveyard | Destination$ "
             "Battlefield\n"},
    {"jailer", "Name:Test Jailer\nManaCost:W\nTypes:Creature Human\nPT:2/2\n"
               "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ "
               "TrigExile | TriggerDescription$ jail\n"
               "SVar:TrigExile:DB$ ChangeZone | Origin$ Battlefield | Destination$ Exile | ValidTgts$ "
               "Creature.OppCtrl | Duration$ UntilHostLeavesPlay\n"},
    {"raise", "Name:Test Raise\nManaCost:B\nTypes:Sorcery\nA:SP$ ChangeZone | Origin$ Graveyard | Destination$ "
              "Battlefield | ValidTgts$ Creature\n"},
    {"steal", "Name:Test Steal\nManaCost:2 U\nTypes:Sorcery\nA:SP$ GainControl | ValidTgts$ Creature | "
              "NewController$ You\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
};

const char *kOozeToken = "Name:Test Ooze Token\nManaCost:no cost\nColors:green\nTypes:Creature Ooze\nPT:1/1\n"
                         "K:etbCounter:P1P1:3\nOracle:\n";
const char *kCounterToken = "Name:Test Counter Token\nManaCost:no cost\nColors:green\nTypes:Creature Plant\n"
                            "PT:1/1\nK:etbCounter:P1P1:X\nSVar:X:Count$Valid Creature\nOracle:\n";

std::string makeDeck()
{
    DeckList deck;
    for (const auto &script : kScripts) {
        const QString name = QString(script[1]).section('\n', 0, 0).mid(5);
        deck.addCard(name, "main");
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ObjectIdentityRestTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
        }
        server.library.addTokenScript("g_1_1_testooze", kOozeToken);
        server.library.addTokenScript("g_1_1_testcounter", kCounterToken);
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

    static QList<Server_Card *> cards(Server_Player *player, const char *zone)
    {
        return player->getZones().value(zone)->getCards();
    }

    /// Moves the first card called @p name from the library to @p zone.
    static Server_Card *put(Server_Player *player, const QString &name, const char *zone)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        const QList<Server_Card *> library = deck->getCards();
        for (int i = 0; i < library.size(); ++i) {
            if (library[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, player->getZones().value(zone), 0, 0), Response::RespOk);
                return library[i];
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    /// Puts players[0]'s @p spellName on the stack and targets @p targets where they are.
    Server_Card *aim(const char *spellName, const QList<Server_Card *> &targets)
    {
        Server_Card *spell = put(players[0], spellName, ZoneNames::STACK);
        point(spell, targets);
        return spell;
    }

    void point(const Server_Card *spell, const QList<Server_Card *> &targets)
    {
        for (const Server_Card *target : targets) {
            Command_CreateArrow arrow;
            arrow.set_start_player_id(players[0]->getPlayerId());
            arrow.set_start_zone(ZoneNames::STACK);
            arrow.set_start_card_id(spell->getId());
            arrow.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
            arrow.set_target_zone(target->getZone()->getName().toStdString());
            arrow.set_target_card_id(target->getId());
            ResponseContainer rc(0);
            GameEventStorage ges;
            EXPECT_EQ(players[0]->cmdCreateArrow(arrow, rc, ges), Response::RespOk);
        }
    }

    Response::ResponseCode send(const GameCommand &command)
    {
        ResponseContainer rc(0);
        GameEventStorage ges;
        return players[0]->processGameCommand(command, rc, ges);
    }

    void resolve(const Server_Card *card)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card->getId());
        ASSERT_EQ(send(command), Response::RespOk);
    }

    /// Answers the open question with the options labelled @p labels (none: decline).
    void answer(const QStringList &labels)
    {
        const PendingResolve *pending = game->getPendingResolve();
        ASSERT_NE(pending, nullptr);
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_PromptResponse::ext);
        cmd->set_prompt_id(pending->promptId);
        QSet<int> used;
        for (const QString &label : labels) {
            bool found = false;
            for (int i = 0; i < pending->spec.options.size() && !found; ++i) {
                if (pending->spec.options[i].label == label && !used.contains(i)) {
                    cmd->add_option(i);
                    used.insert(i);
                    found = true;
                }
            }
            EXPECT_TRUE(found) << label.toStdString();
        }
        ASSERT_EQ(send(command), Response::RespOk);
    }

    QStringList optionLabels() const
    {
        QStringList labels;
        if (const PendingResolve *pending = game->getPendingResolve()) {
            for (const PromptOption &option : pending->spec.options) {
                labels.append(option.label);
            }
        }
        labels.sort();
        return labels;
    }

    void undo()
    {
        GameCommand command;
        command.MutableExtension(Command_UndoResolve::ext);
        ASSERT_EQ(send(command), Response::RespOk);
    }

    static QList<Server_Card *> offers(Server_Player *player)
    {
        QList<Server_Card *> found;
        for (Server_Card *card : cards(player, ZoneNames::STACK)) {
            if (card->isOfferedTrigger()) {
                found.append(card);
            }
        }
        return found;
    }

    static int plusCounters(const Server_Card *card)
    {
        return card->getCounters().value(card->counterIdForType(QStringLiteral("P1P1")), 0);
    }

    static QList<Server_Card *> tokens(Server_Player *player, const char *name)
    {
        QList<Server_Card *> found;
        for (Server_Card *card : cards(player, ZoneNames::TABLE)) {
            if (card->getDestroyOnZoneChange() && card->getName() == QLatin1String(name)) {
                found.append(card);
            }
        }
        return found;
    }

    /// Moves @p card to its holder's zone @p to, without what ends a command.
    static void shift(Server_Card *card, const char *to)
    {
        auto *holder = qobject_cast<Server_Player *>(card->getZone()->getPlayer());
        CardToMove move;
        move.set_card_id(card->getId());
        GameEventStorage ges;
        ASSERT_EQ(holder->moveCard(ges, card->getZone(), {&move}, holder->getZones().value(to), 0, 0),
                  Response::RespOk);
    }

    /// Moves players[1]'s @p card to zone @p to as its own command.
    void command(Server_Card *card, const char *to)
    {
        GameCommand command;
        auto *move = command.MutableExtension(Command_MoveCard::ext);
        move->set_start_player_id(1);
        move->set_start_zone(card->getZone()->getName().toStdString());
        move->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        move->set_target_player_id(1);
        move->set_target_zone(to);
        move->set_x(0);
        move->set_y(0);
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(players[1]->processGameCommand(command, rc, ges), Response::RespOk);
    }

    void returnOrphaned()
    {
        GameEventStorage ges;
        exilelinks::returnOrphaned(game, ges);
    }

    /// players[0]'s Jailer enters and its trigger exiles players[1]'s @p bear until it leaves.
    Server_Card *jail(Server_Card *bear)
    {
        Server_Card *jailer = put(players[0], "Test Jailer", ZoneNames::GRAVE);
        resolve(aim("Test Raise", {jailer}));
        const QList<Server_Card *> made = offers(players[0]);
        EXPECT_EQ(made.size(), 1);
        if (!made.isEmpty()) {
            point(made.first(), {bear});
            resolve(made.first());
        }
        EXPECT_EQ(cards(players[1], ZoneNames::EXILE).count(bear), 1);
        return jailer;
    }
};

} // namespace

TEST_F(ObjectIdentityRestTest, ALaterPartReadsTheCountersTheReturnedCreatureEnteredWith)
{
    startGame();
    put(players[2], "Test Watcher", ZoneNames::TABLE);
    Server_Card *fixed = put(players[0], "Test Fixed", ZoneNames::GRAVE);
    resolve(aim("Test Lift", {fixed}));
    ASSERT_TRUE(cards(players[0], ZoneNames::TABLE).contains(fixed));
    EXPECT_EQ(plusCounters(fixed), 2);
    EXPECT_EQ(players[0]->getLifeTotal(), 44) << "it is a 4/4";
    EXPECT_EQ(offers(players[2]).size(), 1) << "offered once";

    undo();
    EXPECT_TRUE(cards(players[0], ZoneNames::GRAVE).contains(fixed));
    EXPECT_EQ(plusCounters(fixed), 0);
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
    EXPECT_TRUE(offers(players[2]).isEmpty());
    EXPECT_FALSE(game->hasResolveHistory()) << "one step";
}

TEST_F(ObjectIdentityRestTest, ATokenMadeAfterACreatureReturnedCountsThatCreature)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::GRAVE);
    resolve(aim("Test Lift Maker", {bear}));
    ASSERT_EQ(tokens(players[0], "Test Counter Token").size(), 1);
    EXPECT_EQ(plusCounters(tokens(players[0], "Test Counter Token").first()), 1) << "the Bear was there before it";
    undo();
    EXPECT_TRUE(cards(players[0], ZoneNames::TABLE).isEmpty());
    EXPECT_TRUE(cards(players[0], ZoneNames::GRAVE).contains(bear));
    EXPECT_FALSE(game->hasResolveHistory());
}

TEST_F(ObjectIdentityRestTest, TokensOfALaterPartCountTheEarlierOnesButNotEachOther)
{
    startGame();
    put(players[1], "Test Watcher", ZoneNames::TABLE);
    resolve(aim("Test Two Maker", {}));
    ASSERT_EQ(tokens(players[0], "Test Ooze Token").size(), 1);
    EXPECT_EQ(plusCounters(tokens(players[0], "Test Ooze Token").first()), 3);
    const QList<Server_Card *> later = tokens(players[0], "Test Counter Token");
    ASSERT_EQ(later.size(), 2);
    EXPECT_EQ(plusCounters(later[0]), 1);
    EXPECT_EQ(plusCounters(later[1]), 1);
    EXPECT_EQ(offers(players[1]).size(), 1) << "only the Ooze entered with power 4, and it is offered once";
    undo();
    EXPECT_TRUE(cards(players[0], ZoneNames::TABLE).isEmpty());
    EXPECT_TRUE(offers(players[1]).isEmpty());
}

TEST_F(ObjectIdentityRestTest, TokensMadeForEachPlayerAreOneBatch)
{
    startGame();
    put(players[1], "Test Bear", ZoneNames::TABLE);
    resolve(aim("Test Each Maker", {}));
    const QList<Server_Card *> made = tokens(players[0], "Test Counter Token");
    ASSERT_EQ(made.size(), 3) << "one for each player";
    for (const Server_Card *token : made) {
        EXPECT_EQ(plusCounters(token), 1) << "the Bear only";
    }
}

TEST_F(ObjectIdentityRestTest, ACloneReturnedByAnEarlierPartIsStillAskedAboutOnce)
{
    startGame();
    put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *clone = put(players[0], "Test Clone", ZoneNames::GRAVE);
    resolve(aim("Test Lift Maker", {clone}));
    ASSERT_NE(game->getPendingResolve(), nullptr);
    answer({"Test Bear"});
    EXPECT_EQ(clone->getCopyOf(), QString("Test Bear"));
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    ASSERT_EQ(tokens(players[0], "Test Counter Token").size(), 1);
}

TEST_F(ObjectIdentityRestTest, ADelayedTriggerLeavesACreatureThatCameBackAlone)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *stays = put(players[1], "Test Bear", ZoneNames::TABLE);
    resolve(aim("Test Doom", {bear}));
    resolve(aim("Test Doom", {stays}));
    command(bear, ZoneNames::EXILE);
    command(bear, ZoneNames::TABLE);
    game->setActivePhase(10);
    const QList<Server_Card *> made = offers(players[0]);
    ASSERT_EQ(made.size(), 2);
    for (Server_Card *offer : made) {
        GameCommand resolveIt;
        resolveIt.MutableExtension(Command_ResolveCard::ext)->set_card_id(offer->getId());
        send(resolveIt); // the one whose creature is gone may have nothing to do
    }
    EXPECT_TRUE(cards(players[1], ZoneNames::TABLE).contains(bear)) << "it is a new object";
    EXPECT_TRUE(cards(players[1], ZoneNames::GRAVE).contains(stays));
}

TEST_F(ObjectIdentityRestTest, WhenItDiesReturnItStillFindsTheCardThatDied)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    resolve(aim("Test Rise", {bear}));
    command(bear, ZoneNames::GRAVE);
    ASSERT_EQ(offers(players[0]).size(), 1);
    resolve(offers(players[0]).first());
    EXPECT_TRUE(cards(players[1], ZoneNames::TABLE).contains(bear));
    undo();
    EXPECT_TRUE(cards(players[1], ZoneNames::GRAVE).contains(bear));
}

TEST_F(ObjectIdentityRestTest, WhenItDiesReturnItLeavesACardThatMovedOnAlone)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    resolve(aim("Test Rise", {bear}));
    command(bear, ZoneNames::GRAVE);
    ASSERT_EQ(offers(players[0]).size(), 1);
    command(bear, ZoneNames::EXILE);
    command(bear, ZoneNames::GRAVE);
    GameCommand resolveIt;
    resolveIt.MutableExtension(Command_ResolveCard::ext)->set_card_id(offers(players[0]).first()->getId());
    send(resolveIt);
    EXPECT_TRUE(cards(players[1], ZoneNames::GRAVE).contains(bear)) << "it is a new object in the graveyard";
}

TEST_F(ObjectIdentityRestTest, AnExiledCardReturnsWhenTheHostLeavesAndUndoExilesItAgain)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *jailer = jail(bear);
    shift(jailer, ZoneNames::GRAVE);
    returnOrphaned();
    EXPECT_TRUE(cards(players[1], ZoneNames::TABLE).contains(bear));
    undo();
    EXPECT_TRUE(cards(players[1], ZoneNames::EXILE).contains(bear));
}

TEST_F(ObjectIdentityRestTest, AnExiledCardThatMovedAndCameBackToExileStaysThere)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *jailer = jail(bear);
    shift(bear, ZoneNames::GRAVE);
    shift(bear, ZoneNames::EXILE);
    shift(jailer, ZoneNames::GRAVE);
    returnOrphaned();
    EXPECT_TRUE(cards(players[1], ZoneNames::EXILE).contains(bear)) << "another effect exiled this object";
}

TEST_F(ObjectIdentityRestTest, AHostThatLeftAndCameBackAtOnceReturnsTheCardItExiled)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *jailer = jail(bear);
    returnOrphaned();
    ASSERT_TRUE(cards(players[1], ZoneNames::EXILE).contains(bear)) << "the host is still there";
    shift(jailer, ZoneNames::EXILE);
    shift(jailer, ZoneNames::TABLE);
    returnOrphaned();
    EXPECT_TRUE(cards(players[1], ZoneNames::TABLE).contains(bear)) << "the Jailer is a new object";
}

TEST_F(ObjectIdentityRestTest, UndoOfAControlChangeTakesBackTheCreatureAndNotOneThatCameBack)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    resolve(aim("Test Steal", {bear}));
    ASSERT_TRUE(cards(players[0], ZoneNames::TABLE).contains(bear));
    undo();
    EXPECT_TRUE(cards(players[1], ZoneNames::TABLE).contains(bear)) << "undo gives it back";
    resolve(aim("Test Steal", {bear}));
    ASSERT_TRUE(cards(players[0], ZoneNames::TABLE).contains(bear));
    shift(bear, ZoneNames::GRAVE);
    shift(bear, ZoneNames::TABLE);
    GameCommand command;
    command.MutableExtension(Command_UndoResolve::ext);
    EXPECT_NE(send(command), Response::RespOk) << "a new object is not the one that was taken";
    // CR 400.3: the stolen bear died into its owner's graveyard, so it came back on its owner's side as a new object.
    EXPECT_TRUE(cards(players[1], ZoneNames::TABLE).contains(bear));
    EXPECT_FALSE(cards(players[0], ZoneNames::TABLE).contains(bear));
}
