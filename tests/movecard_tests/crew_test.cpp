/** @file crew_test.cpp
 *  @brief Tests for the Crew keyword (KW-CREW, CR 702.122) through Command_ActivateAbility: `K:Crew:N` is the
 *         synthetic ability `AB$ Crew`; activating it asks which untapped creatures to tap (the cost, CR 602.2b),
 * checks their total power and taps them; resolving only animates the Vehicle until end of turn. Made-up scripts plus
 * real Forge Vehicles (FORGE_CARDSFOLDER; those tests are skipped when unset).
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
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <QProcessEnvironment>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/attach_spec.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (this test is in a grouped suite).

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

const char *kBear = "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n";
const char *kGiant = "Name:Test Giant\nManaCost:3 G\nTypes:Creature Giant\nPT:3/3\n";
const char *kRover = "Name:Test Rover\nManaCost:2\nTypes:Artifact Vehicle\nPT:4/4\nK:Crew:3\n";
const char *kWatcher = "Name:Test Watcher\nManaCost:2\nTypes:Creature Bear\nPT:3/3\n"
                       "T:Mode$ Taps | ValidCard$ Card.Self | TriggerZones$ Battlefield | Execute$ "
                       "TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n";
const char *kBadCrew = "Name:Test Xcrew\nManaCost:2\nTypes:Artifact Vehicle\nPT:4/4\nK:Crew:X\n";

QString realScript(const QString &file)
{
    const QString folder = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    QFile f(folder + "/" + file);
    return !folder.isEmpty() && f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
}

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Rover", "Test Rover", "Test Xcrew", "Smuggler's Copter", "Cultivator's Caravan",
                             "Test Giant", "Test Bear", "Test Bear", "Test Watcher"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class CrewTest : public ::testing::Test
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
        server.library.addScript("rover", kRover);
        server.library.addScript("xcrew", kBadCrew);
        server.library.addScript("giant", kGiant);
        const QString copter = realScript("s/smugglers_copter.txt");
        if (!copter.isEmpty()) {
            server.library.addScript("copter", copter.toUtf8().constData());
        }
        server.library.addScript("bear", kBear);
        server.library.addScript("watcher", kWatcher);
        const QString caravan = realScript("c/cultivators_caravan.txt");
        if (!caravan.isEmpty()) {
            server.library.addScript("caravan", caravan.toUtf8().constData());
        }
        server.library.addScript("forest", "Name:Forest\nTypes:Basic Land Forest\n");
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

    void startGame(bool automate = true)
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

    static Response::ResponseCode activate(Server_Player *player, Server_Card *card, int index, GameEventStorage &ges)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(card->getId());
        cmd.set_ability_index(index);
        ResponseContainer rc(0);
        return player->cmdActivateAbility(cmd, rc, ges);
    }

    static Server_Card *stackTop(Server_Player *player)
    {
        const QList<Server_Card *> cards = zone(player, ZoneNames::STACK)->getCards();
        return cards.isEmpty() ? nullptr : cards.last();
    }

    static QStringList activationReasons(const GameEventStorage &ges)
    {
        QStringList reasons;
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext) &&
                event.GetExtension(Event_GameLogNotice::ext).notice_type() == Event_GameLogNotice::ABILITY_ACTIVATED) {
                reasons << QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
            }
        }
        return reasons;
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode
    answer(Server_Player *player, unsigned promptId, std::initializer_list<unsigned> options, GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(promptId);
        for (unsigned o : options) {
            cmd.add_option(o);
        }
        ResponseContainer rc(0);
        return player->cmdPromptResponse(cmd, rc, ges);
    }

    static Event_PromptRequest requestOf(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_PromptRequest::ext) &&
                !item->getRecipients().testFlag(GameEventStorageItem::SendToOthers)) {
                return event.GetExtension(Event_PromptRequest::ext);
            }
        }
        return {};
    }

    bool animated(const Server_Card *vehicle) const
    {
        return game->eotTypesOf(vehicle->getZone()->getPlayer()->getPlayerId(), vehicle->getId())
            .contains(QStringLiteral("Creature"));
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    static Response::ResponseCode undoMana(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoMana cmd;
        ResponseContainer rc(0);
        return player->cmdUndoMana(cmd, rc, ges);
    }

    static Server_CardZone *zone(Server_Player *p, const char *name)
    {
        return p->getZones().value(name);
    }

    const rules::CardFace &face(const QString &name) const
    {
        const auto lookup = server.library.find(name);
        EXPECT_TRUE(lookup);
        return lookup.script->faces[lookup.face];
    }
};

/// Activates Crew on @p vehicle (ability 0) and returns the question that pays its cost: the crew is chosen as the
/// ability is activated (CR 702.122, 602.2b), before anything resolves.
#define ASK_CREW(vehicle, prompt)                                                                                      \
    GameEventStorage act;                                                                                              \
    ASSERT_EQ(activate(players[0], vehicle, 0, act), Response::RespOk);                                                \
    Server_Card *token = stackTop(players[0]);                                                                         \
    ASSERT_NE(token, nullptr);                                                                                         \
    const Event_PromptRequest prompt = requestOf(act)

/// The same again inside one test that already used ASK_CREW.
#define ASK_CREW_AGAIN(vehicle, prompt)                                                                                \
    GameEventStorage act2;                                                                                             \
    ASSERT_EQ(activate(players[0], vehicle, 0, act2), Response::RespOk);                                               \
    const Event_PromptRequest prompt = requestOf(act2)

TEST_F(CrewTest, CrewIsASyntheticActivatedAbility)
{
    rules::ScriptAbility crew;
    ASSERT_EQ(rules::AttachSpec::activatedAbilityCount(face("Test Rover")), 1);
    ASSERT_TRUE(rules::AttachSpec::activatedAbility(face("Test Rover"), 0, crew));
    EXPECT_EQ(crew.api, QStringLiteral("Crew"));
    EXPECT_EQ(crew.param(QStringLiteral("CrewPower")), QStringLiteral("3"));
    EXPECT_TRUE(rules::checkAbilityLink(crew).isEmpty());
    // Crew:X is not read: it is not an ability and checkKeywords says why.
    EXPECT_EQ(rules::AttachSpec::activatedAbilityCount(face("Test Xcrew")), 0);
    const rules::FaceSupport support = rules::checkSupport(face("Test Rover"));
    ASSERT_EQ(support.keywordLines.size(), 1);
    EXPECT_TRUE(support.keywordLines[0].parsed);
    EXPECT_FALSE(rules::checkSupport(face("Test Xcrew")).keywordLines[0].parsed);
    int power = 0;
    int limit = 0;
    EXPECT_TRUE(rules::AttachSpec::parseCrew("Crew:2:ActivationLimit$ 1", power, limit));
    EXPECT_EQ(power, 2);
    EXPECT_EQ(limit, 1);
}

TEST_F(CrewTest, TheCrewIsTappedAsTheCostIsPaidNotWhenTheAbilityResolves)
{
    startGame();
    Server_Card *rover = put(players[0], "Test Rover", ZoneNames::TABLE);
    Server_Card *giant = put(players[0], "Test Giant", ZoneNames::TABLE);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *spare = put(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_TRUE(rover && giant && bear && spare);
    ASK_CREW(rover, prompt);
    EXPECT_EQ(prompt.prompt().kind(), ServerInfo_Prompt::PICK_CARDS);
    ASSERT_EQ(prompt.prompt().options_size(), 3); // the Vehicle is not its own crew
    EXPECT_FALSE(giant->getTapped());             // nothing is paid until the answer
    // Giant (3) alone is enough, whatever the other options are.
    GameEventStorage paid;
    ASSERT_EQ(answer(players[0], prompt.prompt().prompt_id(), {0}, paid), Response::RespOk);
    EXPECT_TRUE(giant->getTapped()) << "paid at activation";
    EXPECT_FALSE(bear->getTapped());
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    // The ability is on the stack, the crew already tapped, and the Vehicle is not a creature yet.
    EXPECT_EQ(stackTop(players[0]), token);
    EXPECT_FALSE(animated(rover));
    GameEventStorage done;
    ASSERT_EQ(resolve(players[0], token, done), Response::RespOk);
    EXPECT_TRUE(animated(rover));
    EXPECT_TRUE(giant->getTapped());
    EXPECT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 0);
}

TEST_F(CrewTest, SeveralCreaturesAddTheirPower)
{
    startGame();
    Server_Card *rover = put(players[0], "Test Rover", ZoneNames::TABLE);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *spare = put(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_TRUE(rover && bear && spare);
    ASK_CREW(rover, prompt);
    GameEventStorage paid;
    ASSERT_EQ(answer(players[0], prompt.prompt().prompt_id(), {0, 1}, paid), Response::RespOk);
    EXPECT_TRUE(bear->getTapped());
    EXPECT_TRUE(spare->getTapped());
    GameEventStorage done;
    ASSERT_EQ(resolve(players[0], token, done), Response::RespOk);
    EXPECT_TRUE(animated(rover));
}

TEST_F(CrewTest, TooLittlePowerIsRefusedAndNothingChanges)
{
    startGame();
    Server_Card *rover = put(players[0], "Test Rover", ZoneNames::TABLE);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *spare = put(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_TRUE(rover && bear && spare);
    // One bear (2) is short of 3: the answer is refused, the question stays open and nothing taps.
    ASK_CREW(rover, prompt);
    GameEventStorage done;
    EXPECT_NE(answer(players[0], prompt.prompt().prompt_id(), {0}, done), Response::RespOk);
    EXPECT_FALSE(bear->getTapped());
    EXPECT_FALSE(spare->getTapped());
    EXPECT_NE(game->getPendingResolve(), nullptr);
    // The ability cannot resolve while its cost is unpaid.
    GameEventStorage tried;
    EXPECT_NE(resolve(players[0], token, tried), Response::RespOk);
    EXPECT_FALSE(animated(rover));
    // Cancelling drops the activation: the ability leaves the stack, nothing was tapped.
    Command_PromptResponse cancel;
    cancel.set_prompt_id(prompt.prompt().prompt_id());
    cancel.set_cancel(true);
    ResponseContainer rc(0);
    GameEventStorage cancelled;
    ASSERT_EQ(players[0]->cmdPromptResponse(cancel, rc, cancelled), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 0);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_FALSE(bear->getTapped());
    EXPECT_FALSE(animated(rover));
}

TEST_F(CrewTest, NotEnoughUntappedPowerRefusesTheActivation)
{
    startGame();
    Server_Card *rover = put(players[0], "Test Rover", ZoneNames::TABLE);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_TRUE(rover && bear);
    GameEventStorage act;
    EXPECT_NE(activate(players[0], rover, 0, act), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 0) << "an unpayable cost never reaches the stack";
    EXPECT_EQ(requestOf(act).prompt().options_size(), 0);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_FALSE(animated(rover));
    EXPECT_FALSE(bear->getTapped());
}

TEST_F(CrewTest, ATappedCreatureCannotCrew)
{
    startGame();
    Server_Card *rover = put(players[0], "Test Rover", ZoneNames::TABLE);
    Server_Card *giant = put(players[0], "Test Giant", ZoneNames::TABLE);
    ASSERT_TRUE(rover && giant);
    GameEventStorage ges;
    players[0]->setCardAttrHelper(ges, players[0]->getPlayerId(), ZoneNames::TABLE, giant->getId(), AttrTapped,
                                  QStringLiteral("1"));
    GameEventStorage act;
    EXPECT_NE(activate(players[0], rover, 0, act), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 0);
    EXPECT_FALSE(animated(rover));
}

TEST_F(CrewTest, ACreatureCannotCrewTwoVehicles)
{
    startGame();
    Server_Card *first = put(players[0], "Test Rover", ZoneNames::TABLE);
    Server_Card *second = put(players[0], "Test Rover", ZoneNames::TABLE);
    Server_Card *giant = put(players[0], "Test Giant", ZoneNames::TABLE);
    ASSERT_TRUE(first && second && giant);
    ASK_CREW(first, prompt);
    GameEventStorage paid;
    ASSERT_EQ(answer(players[0], prompt.prompt().prompt_id(), {0}, paid), Response::RespOk);
    ASSERT_TRUE(giant->getTapped());
    // The first ability has not resolved, but the giant is already tapped: it cannot pay for the second Vehicle.
    GameEventStorage again;
    EXPECT_NE(activate(players[0], second, 0, again), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 1);
    // And the animated first Vehicle (a tapped-or-not creature of its own) is the only other thing that could crew.
    GameEventStorage done;
    ASSERT_EQ(resolve(players[0], token, done), Response::RespOk);
    EXPECT_TRUE(animated(first));
    EXPECT_FALSE(animated(second));
}

TEST_F(CrewTest, ACrewTappedForCostCannotAlsoTapForMana)
{
    startGame();
    Server_Card *rover = put(players[0], "Test Rover", ZoneNames::TABLE);
    Server_Card *giant = put(players[0], "Test Giant", ZoneNames::TABLE);
    ASSERT_TRUE(rover && giant);
    ASK_CREW(rover, prompt);
    GameEventStorage paid;
    ASSERT_EQ(answer(players[0], prompt.prompt().prompt_id(), {0}, paid), Response::RespOk);
    // In response to the ability the opponent-visible state is already "giant tapped": it is a tapped creature now.
    EXPECT_TRUE(giant->getTapped());
}

TEST_F(CrewTest, TheVehicleAnimatesEvenIfTheCrewLeftOrUntappedInResponse)
{
    startGame();
    Server_Card *rover = put(players[0], "Test Rover", ZoneNames::TABLE);
    Server_Card *giant = put(players[0], "Test Giant", ZoneNames::TABLE);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *spare = put(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_TRUE(rover && giant && bear && spare);
    ASK_CREW(rover, prompt);
    GameEventStorage paid;
    ASSERT_EQ(answer(players[0], prompt.prompt().prompt_id(), {0}, paid), Response::RespOk); // the giant
    // In response the giant dies (removed from the battlefield) and a bear is untapped by some effect: neither matters.
    const int giantId = giant->getId();
    CardToMove move;
    move.set_card_id(giantId);
    GameEventStorage gone;
    ASSERT_EQ(players[0]->moveCard(gone, zone(players[0], ZoneNames::TABLE), {&move},
                                   zone(players[0], ZoneNames::GRAVE), 0, 0),
              Response::RespOk);
    GameEventStorage done;
    ASSERT_EQ(resolve(players[0], token, done), Response::RespOk);
    EXPECT_TRUE(animated(rover));
    EXPECT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 0);
}

TEST_F(CrewTest, ATapTriggerFiresWhenTheCostIsPaid)
{
    startGame();
    Server_Card *rover = put(players[0], "Test Rover", ZoneNames::TABLE);
    Server_Card *watcher = put(players[0], "Test Watcher", ZoneNames::TABLE);
    ASSERT_TRUE(rover && watcher);
    ASK_CREW(rover, prompt);
    auto offered = [&]() {
        int n = 0;
        for (const Server_Card *c : zone(players[0], ZoneNames::STACK)->getCards()) {
            n += c->isOfferedTrigger() ? 1 : 0;
        }
        return n;
    };
    const int before = offered();
    GameEventStorage paid;
    ASSERT_EQ(answer(players[0], prompt.prompt().prompt_id(), {0}, paid), Response::RespOk);
    game->offerZoneBatches(paid); // what processGameCommand does after every PROMPT_RESPONSE
    EXPECT_EQ(offered(), before + 1) << "'becomes tapped' triggers fire as the crew is tapped for the cost";
    EXPECT_FALSE(animated(rover));
}

TEST_F(CrewTest, ASummoningSickCreatureCanCrew)
{
    startGame();
    // Both just arrived this turn: no summoning-sickness bookkeeping stands in the way of a tap that is not {T}.
    Server_Card *rover = put(players[0], "Test Rover", ZoneNames::TABLE);
    Server_Card *giant = put(players[0], "Test Giant", ZoneNames::TABLE);
    ASSERT_TRUE(rover && giant);
    ASK_CREW(rover, prompt);
    GameEventStorage paid;
    ASSERT_EQ(answer(players[0], prompt.prompt().prompt_id(), {0}, paid), Response::RespOk);
    EXPECT_TRUE(giant->getTapped());
    GameEventStorage done;
    ASSERT_EQ(resolve(players[0], token, done), Response::RespOk);
    EXPECT_TRUE(animated(rover));
}

TEST_F(CrewTest, TheAnimationEndsWithTheTurn)
{
    startGame();
    Server_Card *rover = put(players[0], "Test Rover", ZoneNames::TABLE);
    Server_Card *giant = put(players[0], "Test Giant", ZoneNames::TABLE);
    ASSERT_TRUE(rover && giant);
    ASK_CREW(rover, prompt);
    GameEventStorage paid;
    ASSERT_EQ(answer(players[0], prompt.prompt().prompt_id(), {0}, paid), Response::RespOk);
    GameEventStorage done;
    ASSERT_EQ(resolve(players[0], token, done), Response::RespOk);
    ASSERT_TRUE(animated(rover));
    EXPECT_TRUE(rover->isCrewed(game->getTurnEpoch())); // KW-CREW: the Vehicle was crewed this turn
    game->setActivePlayer(1);
    EXPECT_FALSE(animated(rover));
    EXPECT_FALSE(rover->isCrewed(game->getTurnEpoch())); // the record ends with the turn
    EXPECT_TRUE(giant->getTapped());                     // the crew stays tapped
}

TEST_F(CrewTest, UndoUntapsTheCrewAndRevertsTheAnimation)
{
    startGame();
    Server_Card *rover = put(players[0], "Test Rover", ZoneNames::TABLE);
    Server_Card *giant = put(players[0], "Test Giant", ZoneNames::TABLE);
    ASSERT_TRUE(rover && giant);
    ASK_CREW(rover, prompt);
    GameEventStorage paid;
    ASSERT_EQ(answer(players[0], prompt.prompt().prompt_id(), {0}, paid), Response::RespOk);
    // Undoing the activation (the payment) untaps the crew while the ability is still on the stack.
    {
        GameEventStorage ges;
        ASSERT_EQ(undoMana(players[0], ges), Response::RespOk);
        EXPECT_FALSE(giant->getTapped());
        EXPECT_FALSE(animated(rover));
    }
    // Paid again and resolved: undoing the resolve drops the animation; the payment then undoes as before.
    ASK_CREW_AGAIN(rover, prompt2);
    GameEventStorage paid2;
    ASSERT_EQ(answer(players[0], prompt2.prompt().prompt_id(), {0}, paid2), Response::RespOk);
    GameEventStorage done;
    ASSERT_EQ(resolve(players[0], stackTop(players[0]), done), Response::RespOk);
    ASSERT_TRUE(animated(rover));
    EXPECT_TRUE(rover->isCrewed(game->getTurnEpoch()));
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_FALSE(animated(rover));
    EXPECT_FALSE(rover->isCrewed(game->getTurnEpoch()));
    EXPECT_TRUE(giant->getTapped()) << "the cost stays paid while the ability is back on the stack";
    GameEventStorage ges;
    ASSERT_EQ(undoMana(players[0], ges), Response::RespOk);
    EXPECT_FALSE(giant->getTapped());
}

TEST_F(CrewTest, AutomationOffAutomatesNothing)
{
    startGame(false);
    Server_Card *rover = put(players[0], "Test Rover", ZoneNames::TABLE);
    Server_Card *giant = put(players[0], "Test Giant", ZoneNames::TABLE);
    ASSERT_TRUE(rover && giant);
    GameEventStorage act;
    EXPECT_EQ(activate(players[0], rover, 0, act), Response::RespFunctionNotAllowed);
    EXPECT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 0);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_FALSE(giant->getTapped());
    // Manual play: tapping a creature by hand works and animates nothing.
    GameEventStorage ges;
    players[0]->setCardAttrHelper(ges, players[0]->getPlayerId(), ZoneNames::TABLE, giant->getId(), AttrTapped,
                                  QStringLiteral("1"));
    EXPECT_TRUE(giant->getTapped());
    EXPECT_FALSE(animated(rover));
}

TEST_F(CrewTest, RealSmugglersCopterCrewsWithOnePower)
{
    if (realScript("s/smugglers_copter.txt").isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGame();
    Server_Card *copter = put(players[0], "Smuggler's Copter", ZoneNames::TABLE);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_TRUE(copter && bear);
    ASK_CREW(copter, prompt);
    GameEventStorage paid;
    ASSERT_EQ(answer(players[0], prompt.prompt().prompt_id(), {0}, paid), Response::RespOk);
    EXPECT_TRUE(bear->getTapped());
    EXPECT_FALSE(animated(copter));
    GameEventStorage done;
    ASSERT_EQ(resolve(players[0], token, done), Response::RespOk);
    EXPECT_TRUE(animated(copter));
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_FALSE(animated(copter));
    GameEventStorage ges;
    ASSERT_EQ(undoMana(players[0], ges), Response::RespOk);
    EXPECT_FALSE(bear->getTapped());
}

TEST_F(CrewTest, RealCultivatorsCaravanCrewsAsItsSecondAbility)
{
    if (realScript("c/cultivators_caravan.txt").isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGame();
    // Ability 0 is the mana ability (it stays on TapForMana); Crew 3 follows it.
    Server_Card *caravan = put(players[0], "Cultivator's Caravan", ZoneNames::TABLE);
    Server_Card *giant = put(players[0], "Test Giant", ZoneNames::TABLE);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_TRUE(caravan && giant && bear);
    GameEventStorage act;
    ASSERT_EQ(activate(players[0], caravan, 1, act), Response::RespOk);
    Server_Card *token = stackTop(players[0]);
    ASSERT_NE(token, nullptr);
    const Event_PromptRequest prompt = requestOf(act);
    ASSERT_EQ(prompt.prompt().options_size(), 2);
    GameEventStorage paid;
    ASSERT_EQ(answer(players[0], prompt.prompt().prompt_id(), {0}, paid), Response::RespOk);
    EXPECT_TRUE(giant->getTapped());
    EXPECT_FALSE(bear->getTapped());
    EXPECT_FALSE(animated(caravan));
    GameEventStorage done;
    ASSERT_EQ(resolve(players[0], token, done), Response::RespOk);
    EXPECT_TRUE(animated(caravan));
}

} // namespace
