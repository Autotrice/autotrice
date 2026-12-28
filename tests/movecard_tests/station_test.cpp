/** @file station_test.cpp
 *  @brief Tests for the Station keyword (KW-STATION, CR 702.184) through Command_ActivateAbility: `K:Station` is the
 *         synthetic ability `AB$ Station`; resolving it asks which other untapped creature to tap, taps it and puts
 *         charge counters equal to its power on the Spacecraft. `Station$ N | AddStaticAbility$` statics
 *         hold only at their threshold.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_keyword_statics.h"
#include "game/server_play_permissions.h"
#include "game/server_player.h"
#include "game/server_pt_statics.h"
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
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
// A grouped test: the `RNG_Abstract *rng` the server library references is defined once for the whole group in
// movecard_rng.cpp.
#include <libcockatrice/rules/attach_spec.h>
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

const char *kBear = "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n";
const char *kGiant = "Name:Test Giant\nManaCost:3 G\nTypes:Creature Giant\nPT:3/3\n";
const char *kFlagship =
    R"(Name:Test Flagship
ManaCost:2
Types:Artifact Spacecraft
K:Station
S:Mode$ Continuous | AffectedDefined$ Self | Station$ 3 | AddStaticAbility$ Lands
SVar:Lands:Mode$ Continuous | Affected$ You | AdjustLandPlays$ 1
S:Mode$ Continuous | AffectedDefined$ Self | Station$ 5 | AddStaticAbility$ Wings
SVar:Wings:Mode$ Continuous | Affected$ Creature.YouCtrl | AddKeyword$ Flying | AddPower$ 1 | AddToughness$ 1
)";
const char *kShip = "Name:Test Ship\nManaCost:2\nTypes:Artifact Spacecraft\nK:Station\n";
// TAP-POWER-VALUE for the Station payment: a plain Station term, a Spacecraft-only one, and a non-Spacecraft
// permanent with the Station keyword so the qualifier can be told apart.
const char *kStationer = "Name:Test Stationer\nManaCost:1\nTypes:Creature Artificer\nPT:1/2\n"
                         "S:Mode$ TapPowerValue | ValidSA$ Activated.Station | ValidCard$ Card.Self | Value$ 2\n";
const char *kSpaceStationer =
    "Name:Test Space Stationer\nManaCost:1\nTypes:Creature Artificer\nPT:1/2\n"
    "S:Mode$ TapPowerValue | ValidSA$ Activated.Station+Spacecraft | ValidCard$ Card.Self | Value$ 2\n";
// t8-669: TapPowerValue for the creatures its controller controls, and for a computed Value.
const char *kCaptain = "Name:Test Captain\nManaCost:1\nTypes:Creature Pilot\nPT:2/3\n"
                       "S:Mode$ TapPowerValue | ValidSA$ Activated.Crew+Vehicle,Activated.Station | ValidCard$ "
                       "Creature.YouCtrl | Value$ 2\n";
const char *kWarden = "Name:Test Warden\nManaCost:1\nTypes:Creature Robot\nPT:1/4\n"
                      "S:Mode$ TapPowerValue | ValidCard$ Creature.powerLTtoughness+YouCtrl | ValidSA$ "
                      "Activated.Station | Value$ Toughness\n";
const char *kTripler = "Name:Test Tripler\nManaCost:1\nTypes:Creature Pilot\nPT:2/2\n"
                       "S:Mode$ TapPowerValue | ValidSA$ Activated.Station+Spacecraft,Activated.Crew+Vehicle | "
                       "ValidCard$ Card.Self | Value$ X\nSVar:X:Count$CardPower/Twice\n";
const char *kRelic = "Name:Test Relic\nManaCost:2\nTypes:Artifact\nK:Station\n";

QString realScript(const QString &file)
{
    const QString folder = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    QFile f(folder + "/" + file);
    return !folder.isEmpty() && f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
}

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Ship", "Test Flagship", "Galvanizing Sawship", "Test Giant", "Test Bear", "Test Bear", "Test Stationer",
          "Test Space Stationer", "Test Relic", "Test Captain", "Test Warden", "Test Tripler"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class StationTest : public ::testing::Test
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
        server.library.addScript("ship", kShip);
        server.library.addScript("stationer", kStationer);
        server.library.addScript("spacestationer", kSpaceStationer);
        server.library.addScript("relic", kRelic);
        server.library.addScript("captain", kCaptain);
        server.library.addScript("warden", kWarden);
        server.library.addScript("tripler", kTripler);
        server.library.addScript("flagship", kFlagship);
        server.library.addScript("giant", kGiant);
        const QString sawship = realScript("g/galvanizing_sawship.txt");
        if (!sawship.isEmpty()) {
            server.library.addScript("sawship", sawship.toUtf8().constData());
        }
        server.library.addScript("bear", kBear);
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

    static int charge(Server_Card *card)
    {
        return card->getCounters().value(card->counterIdForType(QStringLiteral("charge")), 0);
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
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

#define ASK_STATION(ship, prompt)                                                                                      \
    GameEventStorage act;                                                                                              \
    ASSERT_EQ(activate(players[0], ship, 0, act), Response::RespOk);                                                   \
    Server_Card *token = stackTop(players[0]);                                                                         \
    ASSERT_NE(token, nullptr);                                                                                         \
    GameEventStorage asked;                                                                                            \
    ASSERT_EQ(resolve(players[0], token, asked), Response::RespOk);                                                    \
    const Event_PromptRequest prompt = requestOf(asked)

TEST_F(StationTest, StationIsASyntheticSorceryAbility)
{
    rules::ScriptAbility ability;
    ASSERT_EQ(rules::AttachSpec::activatedAbilityCount(face("Test Ship")), 1);
    ASSERT_TRUE(rules::AttachSpec::activatedAbility(face("Test Ship"), 0, ability));
    EXPECT_EQ(ability.api, QStringLiteral("Station"));
    EXPECT_EQ(ability.param(QStringLiteral("SorcerySpeed")), QStringLiteral("True"));
    EXPECT_TRUE(rules::checkAbilityLink(ability).isEmpty());
    const rules::FaceSupport support = rules::checkSupport(face("Test Ship"));
    ASSERT_EQ(support.keywordLines.size(), 1);
    EXPECT_TRUE(support.keywordLines[0].reasons.isEmpty());
}

TEST_F(StationTest, TapsACreatureAndAddsChargeEqualToItsPower)
{
    startGame();
    Server_Card *ship = put(players[0], "Test Ship", ZoneNames::TABLE);
    Server_Card *giant = put(players[0], "Test Giant", ZoneNames::TABLE);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_TRUE(ship && giant && bear);
    ASK_STATION(ship, prompt);
    EXPECT_EQ(prompt.prompt().kind(), ServerInfo_Prompt::PICK_CARDS);
    ASSERT_EQ(prompt.prompt().options_size(), 2); // the Spacecraft is not its own station
    EXPECT_EQ(charge(ship), 0);
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], prompt.prompt().prompt_id(), {0}, done), Response::RespOk);
    EXPECT_TRUE(giant->getTapped());
    EXPECT_FALSE(bear->getTapped());
    EXPECT_EQ(charge(ship), 3);
}

TEST_F(StationTest, ATappedCreatureCannotStationAndNoCreatureRefuses)
{
    startGame();
    Server_Card *ship = put(players[0], "Test Ship", ZoneNames::TABLE);
    Server_Card *giant = put(players[0], "Test Giant", ZoneNames::TABLE);
    ASSERT_TRUE(ship && giant);
    GameEventStorage ges;
    players[0]->setCardAttrHelper(ges, players[0]->getPlayerId(), ZoneNames::TABLE, giant->getId(), AttrTapped,
                                  QStringLiteral("1"));
    GameEventStorage act;
    ASSERT_EQ(activate(players[0], ship, 0, act), Response::RespOk);
    GameEventStorage asked;
    EXPECT_NE(resolve(players[0], stackTop(players[0]), asked), Response::RespOk);
    EXPECT_EQ(charge(ship), 0);
}

TEST_F(StationTest, TheSpacecraftCannotTapItself)
{
    startGame();
    Server_Card *ship = put(players[0], "Test Ship", ZoneNames::TABLE);
    ASSERT_TRUE(ship);
    GameEventStorage act;
    ASSERT_EQ(activate(players[0], ship, 0, act), Response::RespOk);
    GameEventStorage asked;
    EXPECT_NE(resolve(players[0], stackTop(players[0]), asked), Response::RespOk);
    EXPECT_FALSE(ship->getTapped());
    EXPECT_EQ(charge(ship), 0);
}

TEST_F(StationTest, SorceryTimingIsAdvisoryOnly)
{
    startGame();
    Server_Card *ship = put(players[0], "Test Ship", ZoneNames::TABLE);
    ASSERT_TRUE(ship);
    // Not the active player's main phase: still activates (manual play wins), with the sorcery-speed advisory.
    game->setActivePlayer(1);
    GameEventStorage act;
    ASSERT_EQ(activate(players[0], ship, 0, act), Response::RespOk);
    EXPECT_TRUE(stackTop(players[0]) != nullptr);
}

TEST_F(StationTest, UndoUntapsTheCreatureAndRemovesTheCounters)
{
    startGame();
    Server_Card *ship = put(players[0], "Test Ship", ZoneNames::TABLE);
    Server_Card *giant = put(players[0], "Test Giant", ZoneNames::TABLE);
    ASSERT_TRUE(ship && giant);
    ASK_STATION(ship, prompt);
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], prompt.prompt().prompt_id(), {0}, done), Response::RespOk);
    ASSERT_EQ(charge(ship), 3);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_FALSE(giant->getTapped());
    EXPECT_EQ(charge(ship), 0);
}

TEST_F(StationTest, ManualPlayStillWorks)
{
    startGame();
    Server_Card *ship = put(players[0], "Test Ship", ZoneNames::TABLE);
    Server_Card *giant = put(players[0], "Test Giant", ZoneNames::TABLE);
    ASSERT_TRUE(ship && giant);
    GameEventStorage ges;
    players[0]->setCardAttrHelper(ges, players[0]->getPlayerId(), ZoneNames::TABLE, giant->getId(), AttrTapped,
                                  QStringLiteral("1"));
    EXPECT_TRUE(giant->getTapped());
    EXPECT_EQ(charge(ship), 0); // nothing automated by a hand tap
}

TEST_F(StationTest, RealSpacecraftStationsWithOneCreature)
{
    if (realScript("g/galvanizing_sawship.txt").isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGame();
    Server_Card *ship = put(players[0], "Galvanizing Sawship", ZoneNames::TABLE);
    Server_Card *giant = put(players[0], "Test Giant", ZoneNames::TABLE);
    ASSERT_TRUE(ship && giant);
    ASK_STATION(ship, prompt);
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], prompt.prompt().prompt_id(), {0}, done), Response::RespOk);
    EXPECT_TRUE(giant->getTapped());
    EXPECT_EQ(charge(ship), 3);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_FALSE(giant->getTapped());
    EXPECT_EQ(charge(ship), 0);
}

TEST_F(StationTest, AGrantedStaticHoldsOnlyAtItsChargeThreshold)
{
    startGame();
    Server_Card *ship = put(players[0], "Test Flagship", ZoneNames::TABLE);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_TRUE(ship && bear);
    const int id = players[0]->getPlayerId();
    const auto flies = [&] {
        return grantedKeywordsOf(game, server.library, bear).keywords.contains(QStringLiteral("Flying"));
    };
    EXPECT_EQ(serverrules::maxLandPlays(game, id), 1);
    EXPECT_FALSE(flies());
    ASSERT_TRUE(ship->setCounterByType(QStringLiteral("charge"), 3));
    EXPECT_EQ(serverrules::maxLandPlays(game, id), 2);
    EXPECT_FALSE(flies());
    ASSERT_TRUE(ship->setCounterByType(QStringLiteral("charge"), 5));
    EXPECT_TRUE(flies());
    GameEventStorage sync;
    recomputePtStatics(game, server.library, sync);
    EXPECT_EQ(bear->getPT(), QStringLiteral("3/3"));
    ASSERT_TRUE(ship->setCounterByType(QStringLiteral("charge"), 2));
    EXPECT_EQ(serverrules::maxLandPlays(game, id), 1);
    EXPECT_FALSE(flies());
}

// TAP-POWER-VALUE for Station: a creature stations as though its power were higher.
TEST_F(StationTest, TapPowerValueRaisesThePowerAStationingCreaturePays)
{
    startGame();
    Server_Card *ship = put(players[0], "Test Ship", ZoneNames::TABLE);
    Server_Card *stationer = put(players[0], "Test Stationer", ZoneNames::TABLE);
    ASSERT_TRUE(ship && stationer);
    ASK_STATION(ship, prompt);
    ASSERT_EQ(prompt.prompt().options_size(), 1); // the Spacecraft is not its own station
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], prompt.prompt().prompt_id(), {0}, done), Response::RespOk);
    EXPECT_TRUE(stationer->getTapped());
    EXPECT_EQ(charge(ship), 3); // its 1 power plus 2
}

// `Activated.Station+Spacecraft` is a Station term only for a Spacecraft permanent.
TEST_F(StationTest, ASpacecraftOnlyTapPowerValueAppliesOnlyToAStationingSpacecraft)
{
    startGame();
    Server_Card *ship = put(players[0], "Test Ship", ZoneNames::TABLE);
    Server_Card *stationer = put(players[0], "Test Space Stationer", ZoneNames::TABLE);
    ASSERT_TRUE(ship && stationer);
    ASK_STATION(ship, prompt);
    ASSERT_EQ(prompt.prompt().options_size(), 1);
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], prompt.prompt().prompt_id(), {0}, done), Response::RespOk);
    EXPECT_EQ(charge(ship), 3);
}

TEST_F(StationTest, ASpacecraftOnlyTapPowerValueSkipsANonSpacecraft)
{
    startGame();
    Server_Card *relic = put(players[0], "Test Relic", ZoneNames::TABLE);
    Server_Card *stationer = put(players[0], "Test Space Stationer", ZoneNames::TABLE);
    ASSERT_TRUE(relic && stationer);
    ASK_STATION(relic, prompt);
    ASSERT_EQ(prompt.prompt().options_size(), 1);
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], prompt.prompt().prompt_id(), {0}, done), Response::RespOk);
    EXPECT_EQ(charge(relic), 1); // no bonus: the relic is no Spacecraft
}

} // namespace

// t8-669: `ValidCard$ Creature.YouCtrl` lifts every creature its controller controls, not just the source.
TEST_F(StationTest, ACreatureYouControlTapPowerValueRaisesAnotherCreaturesPayment)
{
    startGame();
    Server_Card *ship = put(players[0], "Test Ship", ZoneNames::TABLE);
    Server_Card *captain = put(players[0], "Test Captain", ZoneNames::TABLE);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_TRUE(ship && captain && bear);
    ASK_STATION(ship, prompt);
    ASSERT_EQ(prompt.prompt().options_size(), 2);
    GameEventStorage done;
    // Options follow the table order: the Captain, then the Bear.
    ASSERT_EQ(answer(players[0], prompt.prompt().prompt_id(), {1}, done), Response::RespOk);
    EXPECT_TRUE(bear->getTapped());
    EXPECT_EQ(charge(ship), 4); // the bear's 2 power plus 2
}

// `Creature.powerLTtoughness+YouCtrl` with `Value$ Toughness`: only a creature with toughness above power pays by it.
TEST_F(StationTest, AToughnessTapPowerValueAppliesOnlyToACreatureWithToughnessAbovePower)
{
    startGame();
    Server_Card *ship = put(players[0], "Test Ship", ZoneNames::TABLE);
    Server_Card *warden = put(players[0], "Test Warden", ZoneNames::TABLE);
    ASSERT_TRUE(ship && warden);
    ASK_STATION(ship, prompt);
    ASSERT_EQ(prompt.prompt().options_size(), 1);
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], prompt.prompt().prompt_id(), {0}, done), Response::RespOk);
    EXPECT_EQ(charge(ship), 4); // its toughness
}

TEST_F(StationTest, AToughnessTapPowerValueSkipsACreatureWithToughnessNotAbovePower)
{
    startGame();
    Server_Card *ship = put(players[0], "Test Ship", ZoneNames::TABLE);
    Server_Card *warden = put(players[0], "Test Warden", ZoneNames::TABLE);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_TRUE(ship && warden && bear);
    ASK_STATION(ship, prompt);
    ASSERT_EQ(prompt.prompt().options_size(), 2);
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], prompt.prompt().prompt_id(), {1}, done), Response::RespOk);
    EXPECT_TRUE(bear->getTapped());
    EXPECT_EQ(charge(ship), 2); // the bear is 2/2: no change
}

// `Value$ X` with `Count$CardPower/Twice`: the creature pays as though its power were tripled.
TEST_F(StationTest, ATripledPowerTapPowerValueAddsTwiceThePower)
{
    startGame();
    Server_Card *ship = put(players[0], "Test Ship", ZoneNames::TABLE);
    Server_Card *tripler = put(players[0], "Test Tripler", ZoneNames::TABLE);
    ASSERT_TRUE(ship && tripler);
    ASK_STATION(ship, prompt);
    ASSERT_EQ(prompt.prompt().options_size(), 1);
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], prompt.prompt().prompt_id(), {0}, done), Response::RespOk);
    EXPECT_EQ(charge(ship), 6);
}
