/** @file t8_1041b_mana_added_non_mana_ability_test.cpp
 *  @brief Note ManaAdded when a non-mana ability adds mana, then accept Caged Sun's second trigger.
 *         Caged Sun is its real script, verbatim; the lands are a basic Forest and a made-up targeting land.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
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
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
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

const char *kSunScript =
    "Name:Caged Sun\nManaCost:6\nTypes:Artifact\n"
    "K:ETBReplacement:Other:ChooseColor\n"
    "SVar:ChooseColor:DB$ ChooseColor | Defined$ You | AILogic$ MostProminentInComputerDeck | SpellDescription$ As "
    "CARDNAME enters, choose a color.\n"
    "S:Mode$ Continuous | Affected$ Creature.ChosenColor+YouCtrl | AddPower$ 1 | AddToughness$ 1 | Description$ "
    "Creatures you control of the chosen color get +1/+1.\n"
    "T:Mode$ ManaAdded | ValidSource$ Land | ValidSA$ SpellAbility.ManaAbility | Produced$ ChosenColor | Player$ You | "
    "Execute$ TrigMana | TriggerZones$ Battlefield | Static$ True | TriggerDescription$ Whenever a land's ability "
    "causes you to add one or more mana of the chosen color, add an additional one mana of that color.\n"
    "T:Mode$ ManaAdded | ValidSource$ Land | ValidSA$ SpellAbility.!ManaAbility | Produced$ ChosenColor | Player$ You "
    "| "
    "Execute$ TrigMana | TriggerZones$ Battlefield | Secondary$ True | TriggerDescription$ Whenever a land's ability "
    "causes you to add one or more mana of the chosen color, add an additional one mana of that color.\n"
    "SVar:TrigMana:DB$ Mana | Produced$ Chosen | Amount$ 1\n"
    "Oracle:As Caged Sun enters, choose a color.\\nCreatures you control of the chosen color get +1/+1.\\nWhenever a "
    "land's ability causes you to add one or more mana of the chosen color, add an additional one mana of that "
    "color.\n";

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"sun", kSunScript},
    // The first leg: a basic land's own mana ability.
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    // Targets, so it is no mana ability (CR 605.1a): it goes on the stack, yet it still adds mana.
    {"seerland", "Name:Test Seer Land\nTypes:Land\nA:AB$ Mana | Cost$ T | ValidTgts$ Player | Produced$ G\n"},
    // The same shape on a non-land: Caged Sun's trigger is about lands only.
    {"seer", "Name:Test Seer\nManaCost:1\nTypes:Artifact\nA:AB$ Mana | Cost$ T | ValidTgts$ Player | Produced$ G\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 25; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (const char *name : {"Caged Sun", "Forest", "Test Seer Land", "Test Seer"}) {
        deck.addCard(name, "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T81041bManaAddedNonManaAbilityTest : public ::testing::Test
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
        // Through the command dispatcher: it is what offers the triggers the resolve noted.
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card ? card->getId() : 12345);
        ResponseContainer rc(0);
        return player->processGameCommand(command, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    static Response::ResponseCode activate(Server_Player *player, Server_Card *source, GameEventStorage &ges)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_ActivateAbility::ext);
        cmd->set_card_id(source->getId());
        cmd->set_ability_index(0);
        cmd->set_pay_cost(true);
        ResponseContainer rc(0);
        return player->processGameCommand(command, rc, ges);
    }

    static Server_Card *offered(Server_Player *player, bool trigger)
    {
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (trigger ? card->isOfferedTrigger() : card->isOfferedAbility()) {
                return card;
            }
        }
        return nullptr;
    }

    static void aim(Server_Player *caster, Server_Card *ability, Server_Player *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(caster->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(ability->getId());
        cmd.set_target_player_id(target->getPlayerId());
        cmd.set_target_card_id(-1);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(caster->cmdCreateArrow(cmd, rc, ges), Response::RespOk);
    }

    static int pool(Server_Player *player, const QString &counterName)
    {
        for (const Server_Counter *c : player->getCounters()) {
            if (c->getName() == counterName) {
                return c->getCount();
            }
        }
        return 0;
    }

    /// Activates @p source's targeting mana ability at @p target and resolves it; returns the ability's resolve code.
    Response::ResponseCode runTargetingAbility(Server_Card *source, Server_Player *target)
    {
        GameEventStorage ges;
        EXPECT_EQ(activate(players[0], source, ges), Response::RespOk);
        Server_Card *ability = offered(players[0], false);
        EXPECT_NE(ability, nullptr);
        if (!ability) {
            return Response::RespContextError;
        }
        aim(players[0], ability, target);
        GameEventStorage resolveGes;
        return resolve(players[0], ability, resolveGes);
    }
};

TEST_F(T81041bManaAddedNonManaAbilityTest, CagedSunFaceIsFullySupported)
{
    const rules::FaceSupport s = rules::checkSupport(rules::CardScript::parse(QString::fromUtf8(kSunScript)).faces[0]);
    EXPECT_FALSE(s.vetoed) << s.vetoReasons.join(", ").toStdString();
    ASSERT_FALSE(s.abilities.isEmpty());
    for (const rules::AbilitySupport &ability : s.abilities) {
        EXPECT_TRUE(ability.supported) << ability.reasons.join(", ").toStdString();
    }
}

TEST_F(T81041bManaAddedNonManaAbilityTest, NonManaAbilityOfALandAddsOneMoreOfTheChosenColourThroughAnOfferedTrigger)
{
    startGame();
    Server_Card *sun = put(players[0], "Caged Sun");
    ASSERT_NE(sun, nullptr);
    sun->setChosenColor(QStringLiteral("Green"));
    Server_Card *land = put(players[0], "Test Seer Land");
    ASSERT_NE(land, nullptr);
    ASSERT_EQ(runTargetingAbility(land, players[0]), Response::RespOk);
    EXPECT_EQ(pool(players[0], "g"), 1) << "the ability's own mana";
    Server_Card *trigger = offered(players[0], true);
    ASSERT_NE(trigger, nullptr) << "a normal triggered ability, so it goes on the stack";
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], trigger, ges), Response::RespOk);
    EXPECT_EQ(pool(players[0], "g"), 2) << "Caged Sun adds one more";
}

TEST_F(T81041bManaAddedNonManaAbilityTest, ResolveUndoTakesTheAbilitysManaBack)
{
    startGame();
    Server_Card *sun = put(players[0], "Caged Sun");
    sun->setChosenColor(QStringLiteral("Green"));
    Server_Card *land = put(players[0], "Test Seer Land");
    ASSERT_EQ(runTargetingAbility(land, players[0]), Response::RespOk);
    ASSERT_EQ(pool(players[0], "g"), 1);
    GameEventStorage ges;
    ASSERT_EQ(undoResolve(players[0], ges), Response::RespOk);
    EXPECT_EQ(pool(players[0], "g"), 0);
}

TEST_F(T81041bManaAddedNonManaAbilityTest, OtherColourOpponentTargetAndNonLandOfferNothing)
{
    startGame();
    Server_Card *sun = put(players[0], "Caged Sun");
    sun->setChosenColor(QStringLiteral("Red"));
    Server_Card *land = put(players[0], "Test Seer Land");
    ASSERT_EQ(runTargetingAbility(land, players[0]), Response::RespOk);
    EXPECT_EQ(pool(players[0], "g"), 1);
    EXPECT_EQ(offered(players[0], true), nullptr) << "green is not the chosen colour";

    sun->setChosenColor(QStringLiteral("Green"));
    Server_Card *seer = put(players[0], "Test Seer");
    ASSERT_EQ(runTargetingAbility(seer, players[0]), Response::RespOk);
    EXPECT_EQ(offered(players[0], true), nullptr) << "ValidSource$ Land: an artifact's ability does not count";

    Server_Card *land2 = put(players[1], "Test Seer Land");
    GameEventStorage ges;
    ASSERT_EQ(activate(players[1], land2, ges), Response::RespOk);
    Server_Card *ability = offered(players[1], false);
    ASSERT_NE(ability, nullptr);
    aim(players[1], ability, players[1]);
    GameEventStorage resolveGes;
    ASSERT_EQ(resolve(players[1], ability, resolveGes), Response::RespOk);
    EXPECT_EQ(offered(players[0], true), nullptr) << "Player$ You: the opponent's land is not mine";
}

TEST_F(T81041bManaAddedNonManaAbilityTest, ManaAbilityLegStillAddsAtOnceAndOffersNoSecondTrigger)
{
    startGame();
    Server_Card *sun = put(players[0], "Caged Sun");
    sun->setChosenColor(QStringLiteral("Green"));
    Server_Card *forest = put(players[0], "Forest");
    ASSERT_NE(forest, nullptr);
    GameCommand command;
    auto *cmd = command.MutableExtension(Command_TapForMana::ext);
    cmd->set_card_id(forest->getId());
    cmd->set_ability_index(0);
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->processGameCommand(command, rc, ges), Response::RespOk);
    EXPECT_EQ(pool(players[0], "g"), 2) << "the static first trigger adds its mana in the mana path";
    EXPECT_EQ(offered(players[0], true), nullptr) << "the !ManaAbility twin does not fire for a mana ability";
}

} // namespace
