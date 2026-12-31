/** @file stack_convoke_grant_test.cpp
 *  @brief Continuous AffectedZone$ Stack granting Convoke/Improvise: Continuous AffectedZone$ Stack granting
 * Convoke/Improvise Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/effect_support_untap_face_up.h"
#include "game/game_config.h"
#include "game/server_cant_actions.h"
#include "game/server_card.h"
#include "game/server_card_effects.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_mana.h"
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
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_create_token.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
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

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"spell", "Name:Test Spell\nManaCost:2\nTypes:Instant\nA:SP$ Draw | NumCards$ 1\n"},
    {"harmonize", "Name:Test Harmonize\nManaCost:5 G\nTypes:Sorcery\nK:Harmonize:3 G\nA:SP$ Draw | NumCards$ 1\n"},
    {"lock", "Name:Test Lock\nManaCost:2\nTypes:Enchantment\n"
             "S:Mode$ CantSacrifice | ValidCard$ Creature.YouCtrl | ValidCause$ Triggered.YouCtrl | ForCost$ False | "
             "Description$ x\n"},
    {"landlock", "Name:Test Land Lock\nManaCost:2\nTypes:Enchantment\n"
                 "S:Mode$ CantSacrifice | ValidCard$ Land.YouCtrl | ValidCause$ Triggered.YouCtrl | ForCost$ False | "
                 "Description$ x\n"},
    {"valley", "Name:Test Valley\nTypes:Land\n"
               "R:Event$ Moved | Destination$ Battlefield | ValidCard$ Card.Self | ReplaceWith$ SacBeforeETB | "
               "Description$ x\n"
               "SVar:SacBeforeETB:DB$ SacrificeAll | ValidCards$ Permanent.YouCtrl+namedTest Valley | SubAbility$ "
               "MoveToBattlefield\n"
               "SVar:MoveToBattlefield:DB$ ChangeZone | Origin$ All | Destination$ Battlefield | Defined$ "
               "ReplacedCard\n"},
    {"hurtbeholder",
     "Name:Test Hurt Beholder\nManaCost:4 B B\nTypes:Creature Beholder\nPT:6/6\n"
     "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigHurt | "
     "TriggerDescription$ x\n"
     "SVar:TrigHurt:DB$ DealDamage | Defined$ Self | NumDmg$ 3\n"
     "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ Card.Self | ReplaceWith$ Counters | "
     "Description$ x\n"
     "SVar:Counters:DB$ RemoveCounter | Defined$ ReplacedTarget | CounterType$ EYESTALK | CounterNum$ X | "
     "RememberRemoved$ True | SubAbility$ DBSac\n"
     "SVar:DBSac:DB$ Sacrifice | SacValid$ Self | ConditionCheckSVar$ Y | ConditionSVarCompare$ LTX | "
     "SubAbility$ DBCleanup\n"
     "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
     "SVar:X:ReplaceCount$DamageAmount\nSVar:Y:Count$RememberedSize\n"},
    {"watcher", "Name:Test Watcher\nManaCost:2\nTypes:Artifact\n"
                "T:Mode$ LosesGame | ValidPlayer$ Opponent | Execute$ TrigLife | TriggerZones$ Battlefield\n"
                "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"selfwatcher", "Name:Test Self Watcher\nManaCost:2\nTypes:Artifact\n"
                    "T:Mode$ LosesGame | ValidPlayer$ You | Execute$ TrigLife | TriggerZones$ Battlefield\n"
                    "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"lander", "Name:Test Lander\nManaCost:2\nTypes:Artifact\n"
               "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Land.YouCtrl | "
               "Execute$ TrigLife | TriggerZones$ Battlefield\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"ogre", "Name:Test Ogre\nManaCost:3\nTypes:Creature Ogre\nPT:3/3\n"},
    {"snare", "Name:Test Snare\nManaCost:2\nTypes:Enchantment\nR:Event$ Untap | ActiveZones$ Battlefield | "
              "ValidCard$ Creature.Bear | Layer$ CantHappen | IsPresent$ Ogre.YouCtrl\n"},
    {"mire", "Name:Test Mire\nManaCost:2\nTypes:Enchantment\nR:Event$ Untap | ActiveZones$ Battlefield | "
             "ValidCard$ Creature.Bear | Layer$ CantHappen\n"},
    {"mist", "Name:Test Mist\nManaCost:2\nTypes:Enchantment\nR:Event$ TurnFaceUp | ValidCard$ Creature | "
             "Layer$ CantHappen | ActiveZones$ Battlefield | Description$ x\n"},
    {"sweeper", "Name:Test Sweeper\nManaCost:3 W\nTypes:Creature Cleric\nPT:2/2\n"
                "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | "
                "Execute$ TrigSweep | TriggerDescription$ x\n"
                "SVar:TrigSweep:DB$ ChangeZoneAll | ChangeType$ Creature.OppCtrl | Origin$ Battlefield | "
                "Destination$ Exile | Duration$ UntilHostLeavesPlay\n"},
    {"banner", "Name:Test Banner\nManaCost:1\nTypes:Enchantment\n"
               "S:Mode$ Continuous | Affected$ Card.YouCtrl | AffectedZone$ Stack | AddKeyword$ Convoke\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Bear", "Test Spell", "Test Banner", "Test Harmonize", "Test Lock", "Test Land Lock",
                             "Test Valley", "Test Hurt Beholder", "Test Watcher", "Test Self Watcher", "Test Mire",
                             "Test Mist", "Test Sweeper", "Test Lander", "Test Ogre", "Test Snare"}) {
        for (int i = 0; i < 6; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 12; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class LatentFixesTest : public ::testing::Test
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
        game->setActivePhase(3); // first main phase, so a sorcery-speed cast is allowed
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

    /// Moves a card from hand to the battlefield through the command, so enter replacements and triggers run.
    static Server_Card *enter(Server_Player *player, const QString &name)
    {
        Server_Card *card = put(player, name, ZoneNames::HAND);
        if (!card) {
            return nullptr;
        }
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(ZoneNames::HAND);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        cmd->set_x(0);
        cmd->set_y(0);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
        return zone(player, ZoneNames::TABLE)->getCard(card->getId());
    }

    static void concede(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_Concede::ext);
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
    }

    static int life(Server_Player *player)
    {
        return player->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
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

/// Convoke-taps @p creatures toward the {2} of the spell; true when the payment completed.
static bool payWithConvoke(Server_Player *player, Server_Card *spell, const QList<Server_Card *> &creatures)
{
    Command_PayCost cmd;
    cmd.set_card_id(spell->getId());
    for (Server_Card *creature : creatures) {
        auto *source = cmd.add_sources();
        source->set_card_id(creature->getId());
        source->set_ability_index(CostPayRequest::kConvokeAbilityIndex);
    }
    ResponseContainer rc(0);
    GameEventStorage ges;
    const Response::ResponseCode code = player->cmdPayCost(cmd, rc, ges);
    auto *re = dynamic_cast<Response_PayCost *>(rc.getResponseExtension());
    return code == Response::RespOk && re && re->paid();
}

/// Casts "Test Harmonize" from the graveyard and asks for its alternative (Harmonize) payment with nothing paid.
/// Returns the text of the prompt that came back, empty when none did.
static QString harmonizePrompt(Server_Game *game, Server_Player *player, Server_Card *spell)
{
    for (Server_Counter *c : player->getCounters()) {
        if (c->getName() == QLatin1String("g")) {
            c->setCount(2);
        }
    }
    Command_PayCost cmd;
    cmd.set_card_id(spell->getId());
    cmd.set_alt_cost(true);
    ResponseContainer rc(0);
    GameEventStorage ges;
    player->cmdPayCost(cmd, rc, ges);
    const PendingResolve *prompt = game->getPendingResolve();
    return prompt ? prompt->spec.text : QString();
}

// CR 702.180 / 702.51: Harmonize leaves the tap-a-creature pick to Convoke, whether the Convoke is printed or granted
// on the stack (STACK-CONVOKE), so the two picks are never asked as separate prompts.
TEST_F(LatentFixesTest, HarmonizeAsksItsOwnTapPickWithoutConvoke)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Bear"), nullptr);
    Server_Card *spell = put(players[0], "Test Harmonize", ZoneNames::GRAVE);
    ASSERT_NE(spell, nullptr);
    CardToMove move;
    move.set_card_id(spell->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->moveCard(ges, zone(players[0], ZoneNames::GRAVE), {&move}, zone(players[0], ZoneNames::STACK),
                                   0, 0),
              Response::RespOk);
    spell = zone(players[0], ZoneNames::STACK)->getCard(spell->getId());
    EXPECT_TRUE(harmonizePrompt(game, players[0], spell).contains(QStringLiteral("harmonize"), Qt::CaseInsensitive));
}

TEST_F(LatentFixesTest, HarmonizeLeavesThePickToConvokeGrantedOnTheStack)
{
    startGame();
    put(players[0], "Test Banner");
    ASSERT_NE(put(players[0], "Test Bear"), nullptr);
    Server_Card *spell = put(players[0], "Test Harmonize", ZoneNames::GRAVE);
    ASSERT_NE(spell, nullptr);
    CardToMove move;
    move.set_card_id(spell->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->moveCard(ges, zone(players[0], ZoneNames::GRAVE), {&move}, zone(players[0], ZoneNames::STACK),
                                   0, 0),
              Response::RespOk);
    spell = zone(players[0], ZoneNames::STACK)->getCard(spell->getId());
    EXPECT_FALSE(harmonizePrompt(game, players[0], spell).contains(QStringLiteral("harmonize"), Qt::CaseInsensitive));
}

// CR 614.1: a replacement effect is not a triggered ability. A CantSacrifice `ValidCause$ Triggered` still refuses a
// triggered ability's own sacrifice.
TEST_F(LatentFixesTest, ATriggersOwnSacrificeIsRefused)
{
    startGame();
    put(players[0], "Test Lock");
    Server_Card *bear = put(players[0], "Test Bear");
    ASSERT_NE(bear, nullptr);
    EXPECT_TRUE(serverrules::canSacrifice(bear, /*forCost=*/false, players[0]));
    game->setResolvingTriggered(true);
    EXPECT_FALSE(serverrules::canSacrifice(bear, /*forCost=*/false, players[0]));
    game->setResolvingTriggered(false);
}

// planReplacementBody: a trigger resolves and deals damage to a creature whose replacement ("if you can't remove that
// many counters, sacrifice it") sacrifices it. That sacrifice is the replacement's, not the trigger's, so the
// triggered-only CantSacrifice does not stop it.
TEST_F(LatentFixesTest, AReplacementBodysSacrificeInsideATriggerIsNotRefused)
{
    startGame();
    put(players[0], "Test Lock");
    Server_Card *beholder = put(players[0], "Test Hurt Beholder");
    ASSERT_NE(beholder, nullptr);
    ASSERT_TRUE(beholder->setCounterByType(QStringLiteral("eyestalk"), 1));
    game->setActivePlayer(0);
    game->setActivePhase(1); // upkeep: the beholder's trigger is offered
    const QList<Server_Card *> stack = zone(players[0], ZoneNames::STACK)->getCards();
    ASSERT_EQ(stack.size(), 1);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], stack.last(), ges), Response::RespOk);
    EXPECT_FALSE(zone(players[0], ZoneNames::TABLE)->getCards().contains(beholder));
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 1);
    EXPECT_FALSE(game->isResolvingTriggered()) << "the flag is restored after the resolve";
}

// sacrificeAllAsEntering: the "as it enters" sacrifice is the replacement's, not the trigger resolving around it.
TEST_F(LatentFixesTest, AnEnterReplacementsSacrificeAllInsideATriggerIsNotRefused)
{
    startGame();
    put(players[0], "Test Land Lock");
    Server_Card *first = put(players[0], "Test Valley");
    ASSERT_NE(first, nullptr);
    game->setResolvingTriggered(true);
    Server_Card *second = enter(players[0], "Test Valley");
    game->setResolvingTriggered(false);
    ASSERT_NE(second, nullptr);
    EXPECT_FALSE(zone(players[0], ZoneNames::TABLE)->getCards().contains(first)) << "the first Valley is sacrificed";
    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().contains(second));
}

// replacementDepth is game-wide, so a triggered ability that resolved inside a replacement body would lose its
// "triggered" status. It can't: the body is only planned (and sacrificeAllAsEntering only moves cards), neither
// resolves a stack object, and an effect that raises a trigger only offers it. Pin that: entering the second Valley
// (its replacement sacrifices the first) raises landfall offers, which sit unresolved on the stack.
TEST_F(LatentFixesTest, AReplacementScopeEndsBeforeAnOfferedTriggerResolves)
{
    startGame();
    put(players[0], "Test Lander");
    Server_Card *first = enter(players[0], "Test Valley");
    ASSERT_NE(first, nullptr);
    const int before = life(players[0]);
    Server_Card *second = enter(players[0], "Test Valley");
    ASSERT_NE(second, nullptr);
    EXPECT_FALSE(zone(players[0], ZoneNames::TABLE)->getCards().contains(first)) << "the replacement sacrificed it";
    const QList<Server_Card *> stack = zone(players[0], ZoneNames::STACK)->getCards();
    ASSERT_EQ(stack.size(), 2) << "one landfall offer per Valley";
    for (Server_Card *card : stack) {
        EXPECT_TRUE(card->isOfferedTrigger()) << "offered, not resolved inline";
    }
    EXPECT_EQ(life(players[0]), before) << "nothing resolved";
    EXPECT_FALSE(game->isResolvingTriggered());
}

// CR 800.4a: a player who concedes leaves the game with everything they own. The LosesGame offer is made in the
// teardown window (after the conceder is marked, before their zones are cleared): the opponent's watcher is offered,
// the conceder's own permanent, still physically on the battlefield then, is not. Read from the events the concede
// itself produced, since the conceder's zones are gone afterwards.
TEST_F(LatentFixesTest, ConcedeTeardownWindowSeesNoPermanentOfTheConceder)
{
    startGame();
    put(players[0], "Test Watcher");
    put(players[1], "Test Self Watcher");
    ASSERT_EQ(serverrules::permanentsInPlay(game).size(), 2);
    GameCommand command;
    command.MutableExtension(Command_Concede::ext);
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[1]->processGameCommand(command, rc, ges), Response::RespOk);
    int offeredToOpponent = 0;
    int offeredToConceder = 0;
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_CreateToken::ext)) {
            (event.player_id() == players[0]->getPlayerId() ? offeredToOpponent : offeredToConceder) += 1;
        }
    }
    EXPECT_EQ(offeredToOpponent, 1) << "the opponent's watcher sees the loss";
    EXPECT_EQ(offeredToConceder, 0) << "the conceder's own permanent is already gone to the scan";
    for (const auto &[holder, card] : serverrules::permanentsInPlay(game)) {
        EXPECT_NE(holder, players[1]);
    }
}

// tap_untap_handler untapEffectBlocked: a phased-out holder's untap lock does nothing (CR 702.26b).
TEST_F(LatentFixesTest, APhasedOutHoldersUntapLockDoesNothing)
{
    startGame();
    Server_Card *mire = put(players[0], "Test Mire");
    Server_Card *bear = put(players[1], "Test Bear");
    ASSERT_NE(mire, nullptr);
    ASSERT_NE(bear, nullptr);
    bear->setTapped(true);
    EXPECT_TRUE(effectsupport::untapEffectBlocked(game, server.library, bear, players[1]));
    mire->setPhasedOut(true);
    EXPECT_FALSE(effectsupport::untapEffectBlocked(game, server.library, bear, players[1]));
    mire->setPhasedOut(false);
    players[0]->setConceded(true);
    EXPECT_FALSE(effectsupport::untapEffectBlocked(game, server.library, bear, players[1]))
        << "a conceded player's permanents are gone";
}

// tap_untap_handler turnFaceUpBlocked: same for the turn-face-up lock.
TEST_F(LatentFixesTest, APhasedOutHoldersTurnFaceUpLockDoesNothing)
{
    startGame();
    Server_Card *mist = put(players[0], "Test Mist");
    Server_Card *bear = put(players[1], "Test Bear");
    ASSERT_NE(mist, nullptr);
    ASSERT_NE(bear, nullptr);
    EXPECT_TRUE(effectsupport::turnFaceUpBlocked(game, server.library, bear, players[1]));
    mist->setPhasedOut(true);
    EXPECT_FALSE(effectsupport::turnFaceUpBlocked(game, server.library, bear, players[1]));
}

// The IsPresent count of an untap lock skips a phased-out permanent (CR 702.26b): with the Ogre phased out the
// condition no longer holds.
TEST_F(LatentFixesTest, APhasedOutPermanentIsNotCountedByAnUntapLocksPresentCheck)
{
    startGame();
    put(players[0], "Test Snare");
    Server_Card *ogre = put(players[0], "Test Ogre");
    Server_Card *bear = put(players[1], "Test Bear");
    ASSERT_NE(ogre, nullptr);
    ASSERT_NE(bear, nullptr);
    bear->setTapped(true);
    EXPECT_TRUE(effectsupport::untapEffectBlocked(game, server.library, bear, players[1]));
    ogre->setPhasedOut(true);
    EXPECT_FALSE(effectsupport::untapEffectBlocked(game, server.library, bear, players[1]));
}

// A conceded holder's turn-face-up lock does nothing.
TEST_F(LatentFixesTest, AConcededHoldersTurnFaceUpLockDoesNothing)
{
    startGame();
    put(players[0], "Test Mist");
    Server_Card *bear = put(players[1], "Test Bear");
    ASSERT_NE(bear, nullptr);
    EXPECT_TRUE(effectsupport::turnFaceUpBlocked(game, server.library, bear, players[1]));
    players[0]->setConceded(true);
    EXPECT_FALSE(effectsupport::turnFaceUpBlocked(game, server.library, bear, players[1]));
}

// zone_handler returnOrphaned: the exile link of a conceded player's creature has nothing to return, the other
// player's creature still comes back when the host leaves.
TEST_F(LatentFixesTest, ExileLinksOfAConcededPlayerReturnNothingAndOthersStillReturn)
{
    startGame();
    put(players[1], "Test Bear");
    put(players[2], "Test Bear");
    Server_Card *sweeper = enter(players[0], "Test Sweeper");
    ASSERT_NE(sweeper, nullptr);
    Server_Card *offer = nullptr;
    for (Server_Card *card : zone(players[0], ZoneNames::STACK)->getCards()) {
        offer = card->isOfferedTrigger() ? card : offer;
    }
    ASSERT_NE(offer, nullptr);
    GameEventStorage resolved;
    ASSERT_EQ(resolve(players[0], offer, resolved), Response::RespOk);
    ASSERT_EQ(zone(players[1], ZoneNames::EXILE)->getCards().size(), 1);
    ASSERT_EQ(zone(players[2], ZoneNames::EXILE)->getCards().size(), 1);
    concede(players[1]);
    GameCommand command;
    auto *move = command.MutableExtension(Command_MoveCard::ext);
    move->set_start_player_id(0);
    move->set_start_zone(ZoneNames::TABLE);
    move->mutable_cards_to_move()->add_card()->set_card_id(sweeper->getId());
    move->set_target_player_id(0);
    move->set_target_zone(ZoneNames::GRAVE);
    move->set_x(0);
    move->set_y(0);
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->processGameCommand(command, rc, ges), Response::RespOk);
    EXPECT_TRUE(!zone(players[1], ZoneNames::TABLE) || zone(players[1], ZoneNames::TABLE)->getCards().isEmpty());
    EXPECT_EQ(zone(players[2], ZoneNames::TABLE)->getCards().size(), 1) << "the live player's creature is back";
    EXPECT_TRUE(zone(players[2], ZoneNames::EXILE)->getCards().isEmpty());
}

} // namespace
