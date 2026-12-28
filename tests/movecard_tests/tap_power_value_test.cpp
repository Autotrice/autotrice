/** @file tap_power_value_test.cpp
 *  @brief `Mode$ TapPowerValue`: a creature crews Vehicles / saddles Mounts as though its power were Value greater, or
 *         as though its toughness were its power. Made-up scripts only.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_abilities.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_rules_support.h"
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

const char *kRover = "Name:Test Rover\nManaCost:2\nTypes:Artifact Vehicle\nPT:4/4\nK:Crew:3\n";
const char *kMount = "Name:Test Mount\nManaCost:2 G\nTypes:Creature Horse Mount\nPT:3/3\nK:Saddle:3\n";
const char *kBear = "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:1/1\n";
const char *kCrewPilot =
    "Name:Test Crew Pilot\nManaCost:1\nTypes:Creature Pilot\nPT:1/1\n"
    "S:Mode$ TapPowerValue | ValidSA$ Activated.Crew+Vehicle | ValidCard$ Card.Self | Value$ 2 | Description$ x\n";
const char *kSaddlePilot =
    "Name:Test Saddle Pilot\nManaCost:1\nTypes:Creature Pilot\nPT:1/1\n"
    "S:Mode$ TapPowerValue | ValidSA$ Activated.Saddle+Mount | ValidCard$ Card.Self | Value$ 2\n";
const char *kBothPilot = "Name:Test Both Pilot\nManaCost:1\nTypes:Creature Pilot\nPT:1/1\n"
                         "S:Mode$ TapPowerValue | ValidSA$ Activated.Saddle+Mount,Activated.Crew+Vehicle | ValidCard$ "
                         "Card.Self | Value$ 2\n";
const char *kOx = "Name:Test Ox\nManaCost:2\nTypes:Creature Ox\nPT:0/4\n"
                  "S:Mode$ TapPowerValue | ValidSA$ Activated.Crew+Vehicle | ValidCard$ Card.Self | Value$ Toughness\n";
const char *kCaptain =
    "Name:Test Captain\nManaCost:1\nTypes:Creature Pilot\nPT:1/1\n"
    "S:Mode$ TapPowerValue | ValidSA$ Activated.Crew+Vehicle | ValidCard$ Creature.YouCtrl | Value$ 2\n";

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Rover", "Test Mount", "Test Bear", "Test Crew Pilot", "Test Saddle Pilot",
                             "Test Both Pilot", "Test Ox", "Test Captain"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

QString supportReasons(const QString &statics)
{
    const auto script =
        rules::CardScript::parse(QStringLiteral("Name:Test Unit\nTypes:Creature Pilot\nPT:1/1\n") + statics);
    return rules::checkSupport(script.faces.first()).vetoReasons.join(QLatin1Char(';'));
}

class TapPowerValueTest : public ::testing::Test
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
        server.library.addScript("mount", kMount);
        server.library.addScript("bear", kBear);
        server.library.addScript("crewpilot", kCrewPilot);
        server.library.addScript("saddlepilot", kSaddlePilot);
        server.library.addScript("bothpilot", kBothPilot);
        server.library.addScript("ox", kOx);
        server.library.addScript("captain", kCaptain);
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
};

int powerOf(const QList<CrewCandidate> &list, const Server_Card *card)
{
    for (const CrewCandidate &c : list) {
        if (c.card == card) {
            return c.power;
        }
    }
    return -1;
}

} // namespace

TEST_F(TapPowerValueTest, IntegerBonusLetsAOnePowerCreatureCrewAlone)
{
    startGame();
    Server_Card *rover = put(players[0], "Test Rover", ZoneNames::TABLE);
    Server_Card *pilot = put(players[0], "Test Crew Pilot", ZoneNames::TABLE);
    ASSERT_TRUE(rover && pilot);
    QList<CrewCandidate> out;
    EXPECT_EQ(crewCandidates(players[0], server.library, rover, 3, out), QString());
    EXPECT_EQ(powerOf(out, pilot), 3);
    // The same crew through the real activation: one 1-power creature pays Crew 3.
    GameEventStorage act;
    ASSERT_EQ(activate(players[0], rover, 0, act), Response::RespOk);
    const Event_PromptRequest prompt = requestOf(act);
    GameEventStorage paid;
    ASSERT_EQ(answer(players[0], prompt.prompt().prompt_id(), {0}, paid), Response::RespOk);
    EXPECT_TRUE(pilot->getTapped());
}

// `ValidCard$ Creature.YouCtrl`: another creature of the same player crews with the bonus, an opponent's does not.
TEST_F(TapPowerValueTest, ACreatureYouControlCrewsWithTheBonusOfAnother)
{
    startGame();
    Server_Card *rover = put(players[0], "Test Rover", ZoneNames::TABLE);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_TRUE(rover && bear && put(players[1], "Test Captain", ZoneNames::TABLE));
    QList<CrewCandidate> out;
    EXPECT_NE(crewCandidates(players[0], server.library, rover, 3, out), QString()) << "the captain is an opponent's";
    ASSERT_TRUE(put(players[0], "Test Captain", ZoneNames::TABLE));
    out.clear();
    EXPECT_EQ(crewCandidates(players[0], server.library, rover, 3, out), QString());
    EXPECT_EQ(powerOf(out, bear), 3);
    int bearOption = -1;
    for (int i = 0; i < out.size(); ++i) {
        if (out[i].card == bear) {
            bearOption = i;
        }
    }
    ASSERT_GE(bearOption, 0);
    GameEventStorage act;
    ASSERT_EQ(activate(players[0], rover, 0, act), Response::RespOk);
    const Event_PromptRequest prompt = requestOf(act);
    GameEventStorage paid;
    ASSERT_EQ(answer(players[0], prompt.prompt().prompt_id(), {unsigned(bearOption)}, paid), Response::RespOk);
    EXPECT_TRUE(bear->getTapped());
}

TEST_F(TapPowerValueTest, ToughnessReplacesPower)
{
    startGame();
    Server_Card *rover = put(players[0], "Test Rover", ZoneNames::TABLE);
    Server_Card *ox = put(players[0], "Test Ox", ZoneNames::TABLE);
    ASSERT_TRUE(rover && ox);
    QList<CrewCandidate> out;
    EXPECT_EQ(crewCandidates(players[0], server.library, rover, 4, out), QString());
    EXPECT_EQ(powerOf(out, ox), 4);
    out.clear();
    EXPECT_NE(crewCandidates(players[0], server.library, rover, 5, out), QString());
}

TEST_F(TapPowerValueTest, ACrewOnlyStaticDoesNotHelpSaddleAndViceVersa)
{
    startGame();
    Server_Card *rover = put(players[0], "Test Rover", ZoneNames::TABLE);
    Server_Card *mount = put(players[0], "Test Mount", ZoneNames::TABLE);
    Server_Card *crewPilot = put(players[0], "Test Crew Pilot", ZoneNames::TABLE);
    Server_Card *saddlePilot = put(players[0], "Test Saddle Pilot", ZoneNames::TABLE);
    Server_Card *both = put(players[0], "Test Both Pilot", ZoneNames::TABLE);
    ASSERT_TRUE(rover && mount && crewPilot && saddlePilot && both);
    QList<CrewCandidate> out;
    EXPECT_EQ(crewCandidates(players[0], server.library, rover, 1, out), QString());
    EXPECT_EQ(powerOf(out, crewPilot), 3);
    EXPECT_EQ(powerOf(out, saddlePilot), 1);
    EXPECT_EQ(powerOf(out, both), 3);
    out.clear();
    EXPECT_EQ(crewCandidates(players[0], server.library, mount, 1, out), QString());
    EXPECT_EQ(powerOf(out, crewPilot), 1);
    EXPECT_EQ(powerOf(out, saddlePilot), 3);
    EXPECT_EQ(powerOf(out, both), 3);
}

TEST_F(TapPowerValueTest, CombatPowerIsUnchanged)
{
    startGame();
    Server_Card *pilot = put(players[0], "Test Crew Pilot", ZoneNames::TABLE);
    Server_Card *ox = put(players[0], "Test Ox", ZoneNames::TABLE);
    ASSERT_TRUE(pilot && ox);
    EXPECT_EQ(serverrules::factsOf(server.library, pilot, true, false).power, 1);
    EXPECT_EQ(serverrules::factsOf(server.library, ox, true, false).power, 0);
}

TEST_F(TapPowerValueTest, OnlyTheReadFormsAreSupported)
{
    const QString head = QStringLiteral("S:Mode$ TapPowerValue | ");
    EXPECT_EQ(
        supportReasons(head + QStringLiteral("ValidSA$ Activated.Crew+Vehicle | ValidCard$ Card.Self | Value$ 2\n")),
        QString());
    EXPECT_EQ(
        supportReasons(
            head +
            QStringLiteral(
                "ValidSA$ Activated.Crew+Vehicle,Activated.Saddle+Mount | ValidCard$ Card.Self | Value$ Toughness\n")),
        QString());
    EXPECT_EQ(supportReasons(
                  head + QStringLiteral(
                             "ValidSA$ Activated.Crew+Vehicle,Activated.Station | ValidCard$ Card.Self | Value$ 2\n")),
              QString());
    EXPECT_EQ(supportReasons(
                  head + QStringLiteral("ValidSA$ Activated.Crew+Vehicle | ValidCard$ Creature.YouCtrl | Value$ 2\n")),
              QString());
    // The Station term is read, but `Value$ X` is not.
    EXPECT_NE(
        supportReasons(
            head +
            QStringLiteral(
                "ValidSA$ Activated.Station+Spacecraft,Activated.Crew+Vehicle | ValidCard$ Card.Self | Value$ X\n")),
        QString());
    EXPECT_NE(supportReasons(
                  head + QStringLiteral("ValidSA$ Activated.Crew+Vehicle | ValidCard$ Creature.OppCtrl | Value$ 2\n")),
              QString());
    EXPECT_NE(
        supportReasons(head +
                       QStringLiteral("ValidSA$ Activated.Crew+Vehicle | ValidCard$ Card.Self | Value$ 2 | Foo$ 1\n")),
        QString());
    EXPECT_NE(supportReasons(head + QStringLiteral("ValidCard$ Card.Self | Value$ 2\n")), QString());
}
