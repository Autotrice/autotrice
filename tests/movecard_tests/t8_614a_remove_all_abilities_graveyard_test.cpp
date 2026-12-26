/** @file t8_614a_remove_all_abilities_graveyard_test.cpp
 *  @brief TRAIN-T8-614A-REMOVE-ALL-ABILITIES-GRAVEYARD-V2: Focused slice tests
 *         Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_abilities.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_keyword_statics.h"
#include "game/server_lost_abilities.h"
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
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/commands.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/statics/static_checks.h>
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
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"jailer", "Name:Test Jailer\nManaCost:1 B\nTypes:Creature Wizard\nPT:2/1\n"
               "S:Mode$ Continuous | Affected$ Card | AffectedZone$ Graveyard | RemoveAllAbilities$ True\n"},
    {"healer", "Name:Test Healer\nManaCost:1 W\nTypes:Creature Cleric\nPT:1/1\n"
               "A:AB$ GainLife | Cost$ 0 | ActivationZone$ Graveyard | LifeAmount$ 3\n"},
    {"phoenix", "Name:Test Phoenix\nManaCost:1 R\nTypes:Creature Bird\nPT:2/2\nK:Unearth:R\nK:Dredge:2\n"},
    {"unearther", "Name:Test Unearther\nManaCost:2\nTypes:Artifact\n"
                  "S:Mode$ Continuous | Affected$ Creature.YouOwn | AffectedZone$ Graveyard | AddKeyword$ Unearth:R\n"},
    {"retracer", "Name:Test Retracer\nManaCost:R\nTypes:Instant\nK:Retrace\n"},
    {"land", "Name:Test Land\nManaCost:no cost\nTypes:Land\n"},
    {"jumper", "Name:Test Jumper\nManaCost:R\nTypes:Instant\nK:Jump-start\n"},
    {"harmonizer", "Name:Test Harmonizer\nManaCost:5 G\nTypes:Sorcery\nK:Harmonize:3 G\n"},
    {"watcher", "Name:Test Watcher\nManaCost:W\nTypes:Enchantment\n"
                "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Creature | "
                "TriggerZones$ Graveyard | Execute$ TrigGain\n"
                "SVar:TrigGain:DB$ GainLife | Defined$ You | LifeAmount$ 1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    deck.addCard("Test Jailer", "main");
    deck.addCard("Test Healer", "main");
    deck.addCard("Test Phoenix", "main");
    deck.addCard("Test Unearther", "main");
    deck.addCard("Test Watcher", "main");
    deck.addCard("Test Retracer", "main");
    deck.addCard("Test Jumper", "main");
    deck.addCard("Test Land", "main");
    deck.addCard("Test Harmonizer", "main");
    return deck.writeToString_Native().toStdString();
}

class T8614aRemoveAllAbilitiesGraveyardTest : public ::testing::Test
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

    int watcherOffersAfterBearEnters()
    {
        put(players[0], "Test Watcher", ZoneNames::GRAVE);
        Server_Card *bear = put(players[0], "Test Bear", ZoneNames::HAND);
        if (!bear) {
            return -1;
        }
        CommandContainer container;
        container.set_game_id(1);
        Command_MoveCard *cmd = container.add_game_command()->MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(players[0]->getPlayerId());
        cmd->set_start_zone(ZoneNames::HAND);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(bear->getId());
        cmd->set_target_player_id(players[0]->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(players[0]->processGameCommand(container.game_command(0), rc, ges), Response::RespOk);
        ges.sendToGame(game);
        int offers = 0;
        for (const Server_Card *offer : zone(players[0], ZoneNames::STACK)->getCards()) {
            offers += offer->isOfferedTrigger() && offer->getName() == QLatin1String("Test Watcher");
        }
        return offers;
    }

    Server_Card *castFromGrave(const QString &name)
    {
        Server_Card *card = put(players[0], name, ZoneNames::GRAVE);
        if (!card) {
            return nullptr;
        }
        CardToMove move;
        move.set_card_id(card->getId());
        GameEventStorage ges;
        EXPECT_EQ(players[0]->moveCard(ges, zone(players[0], ZoneNames::GRAVE), {&move},
                                       zone(players[0], ZoneNames::STACK), 0, 0),
                  Response::RespOk);
        return zone(players[0], ZoneNames::STACK)->getCards().last();
    }

    void addPool(const char *counter, int n)
    {
        for (Server_Counter *c : players[0]->getCounters()) {
            if (c->getName() == QString::fromLatin1(counter)) {
                (void)c->setCount(c->getCount() + n);
            }
        }
    }

    Response::ResponseCode pay(Server_Card *spell, bool altCost, const char *color, int n)
    {
        Command_PayCost cmd;
        cmd.set_card_id(spell->getId());
        if (altCost) {
            cmd.set_alt_cost(true);
        }
        if (qstrcmp(color, "r") == 0) {
            cmd.mutable_payment()->set_r(n);
        } else {
            cmd.mutable_payment()->set_g(n);
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        return players[0]->cmdPayCost(cmd, rc, ges);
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

TEST_F(T8614aRemoveAllAbilitiesGraveyardTest, GraveyardRemovalLine)
{
    using namespace rules;
    auto reasons = [](const QString &line) {
        CardFace face;
        QStringList out;
        statics::checkContinuous(face, ScriptAbility::parse(line), out);
        return out;
    };
    const QString base =
        QStringLiteral("Mode$ Continuous | Affected$ Card | RemoveAllAbilities$ True | AffectedZone$ ");
    EXPECT_TRUE(reasons(base + "Graveyard").isEmpty()) << reasons(base + "Graveyard").join(',').toStdString();
    EXPECT_FALSE(reasons(base + "Hand").isEmpty());
    EXPECT_FALSE(reasons(base + "Graveyard,Hand").isEmpty());
    EXPECT_FALSE(
        checkSupport(CardScript::parse(QStringLiteral("Name:Test Jailer\nManaCost:1 B\nTypes:Creature Wizard\nPT:2/1\n"
                                                      "S:Mode$ Continuous | Affected$ Card | AffectedZone$ Graveyard "
                                                      "| RemoveAllAbilities$ True\n"))
                         .faces[0])
            .vetoed);
}

TEST_F(T8614aRemoveAllAbilitiesGraveyardTest, GraveyardCardsLoseAbilitiesWhileJailerStands)
{
    startGame();
    const rules::CardScriptLibrary &library = server.library;
    Server_Card *healer = put(players[1], "Test Healer", ZoneNames::GRAVE);
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(healer, nullptr);
    ASSERT_NE(bear, nullptr);
    EXPECT_EQ(abilityLossOf(game, library, healer).kind, AbilityLossKind::None);

    Server_Card *jailer = put(players[0], "Test Jailer");
    ASSERT_NE(jailer, nullptr);
    EXPECT_EQ(abilityLossOf(game, library, healer).kind, AbilityLossKind::Lost);
    // The battlefield is not touched by a graveyard line.
    EXPECT_EQ(abilityLossOf(game, library, bear).kind, AbilityLossKind::None);
    // The jailer leaves the battlefield: the loss ends with it (and the jailer itself, now in a graveyard, has none
    // left to apply).
    CardToMove move;
    move.set_card_id(jailer->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->moveCard(ges, zone(players[0], ZoneNames::TABLE), {&move}, zone(players[0], ZoneNames::GRAVE),
                                   0, 0),
              Response::RespOk);
    EXPECT_EQ(abilityLossOf(game, library, healer).kind, AbilityLossKind::None);
}

TEST_F(T8614aRemoveAllAbilitiesGraveyardTest, AutomationOffLeavesGraveyardAlone)
{
    startGame(false, false);
    Server_Card *healer = put(players[1], "Test Healer", ZoneNames::GRAVE);
    put(players[0], "Test Jailer");
    EXPECT_EQ(abilityLossOf(game, server.library, healer).kind, AbilityLossKind::None);
}

TEST_F(T8614aRemoveAllAbilitiesGraveyardTest, GraveyardActivationIsRefusedWhileJailerStands)
{
    startGame();
    Server_Card *healer = put(players[1], "Test Healer", ZoneNames::GRAVE);
    ASSERT_NE(healer, nullptr);
    GameEventStorage ges;
    EXPECT_NE(serverrules::faceOf(server.library, healer), nullptr);
    Server_Card *jailer = put(players[0], "Test Jailer");
    ASSERT_NE(jailer, nullptr);
    const AbilityActivation refused = activateAbility(players[1], server.library, healer, 0, ges);
    EXPECT_EQ(refused.token, nullptr);
    EXPECT_TRUE(refused.reason.contains("lost all abilities")) << refused.reason.toStdString();
}

TEST_F(T8614aRemoveAllAbilitiesGraveyardTest, FaceOfIsStrippedInTheGraveyardAndRestoredWhenJailerLeaves)
{
    startGame();
    Server_Card *phoenix = put(players[1], "Test Phoenix", ZoneNames::GRAVE);
    ASSERT_NE(phoenix, nullptr);
    ASSERT_FALSE(serverrules::faceOf(server.library, phoenix)->keywords.isEmpty());
    Server_Card *jailer = put(players[0], "Test Jailer");
    EXPECT_TRUE(serverrules::faceOf(server.library, phoenix)->keywords.isEmpty());
    CardToMove move;
    move.set_card_id(jailer->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->moveCard(ges, zone(players[0], ZoneNames::TABLE), {&move}, zone(players[0], ZoneNames::GRAVE),
                                   0, 0),
              Response::RespOk);
    EXPECT_FALSE(serverrules::faceOf(server.library, phoenix)->keywords.isEmpty());
}

TEST_F(T8614aRemoveAllAbilitiesGraveyardTest, UnearthIsRefusedWhileJailerStands)
{
    startGame();
    Server_Card *phoenix = put(players[1], "Test Phoenix", ZoneNames::GRAVE);
    ASSERT_NE(phoenix, nullptr);
    for (Server_Counter *c : players[1]->getCounters()) {
        if (c->getName() == QLatin1String("r")) {
            (void)c->setCount(1);
        }
    }
    put(players[0], "Test Jailer");
    Command_ActivateAbility cmd;
    cmd.set_card_id(phoenix->getId());
    cmd.set_zone("grave");
    cmd.set_unearth(true);
    cmd.set_pay_cost(true);
    ResponseContainer rc(0);
    GameEventStorage ges;
    EXPECT_NE(players[1]->cmdActivateAbility(cmd, rc, ges), Response::RespOk);
    EXPECT_EQ(zone(players[1], ZoneNames::GRAVE)->getCards().size(), 1);
}

TEST_F(T8614aRemoveAllAbilitiesGraveyardTest, UnearthGrantedAfterJailerIsAllowed)
{
    startGame();
    Server_Card *phoenix = put(players[0], "Test Phoenix", ZoneNames::GRAVE);
    ASSERT_NE(phoenix, nullptr);
    for (Server_Counter *c : players[0]->getCounters()) {
        if (c->getName() == QLatin1String("r")) {
            (void)c->setCount(1);
        }
    }
    put(players[0], "Test Jailer");
    put(players[0], "Test Unearther"); // newer than the jailer: its grant survives (CR 613.7)
    Command_ActivateAbility cmd;
    cmd.set_card_id(phoenix->getId());
    cmd.set_zone("grave");
    cmd.set_unearth(true);
    cmd.set_pay_cost(true);
    ResponseContainer rc(0);
    GameEventStorage ges;
    EXPECT_EQ(players[0]->cmdActivateAbility(cmd, rc, ges), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 0);
}

TEST_F(T8614aRemoveAllAbilitiesGraveyardTest, GraveyardCardCastFromThereKeepsTheLoss)
{
    startGame();
    Server_Card *phoenix = put(players[0], "Test Phoenix", ZoneNames::GRAVE);
    ASSERT_NE(phoenix, nullptr);
    put(players[0], "Test Unearther");
    Server_Card *jailer = put(players[0], "Test Jailer");
    CardToMove move;
    move.set_card_id(phoenix->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->moveCard(ges, zone(players[0], ZoneNames::GRAVE), {&move}, zone(players[0], ZoneNames::STACK),
                                   0, 0),
              Response::RespOk);
    Server_Card *spell = zone(players[0], ZoneNames::STACK)->getCards().last();
    spell->setCastInfo(ZoneNames::GRAVE, 0);
    EXPECT_EQ(graveyardCastLossOf(game, server.library, spell).kind, AbilityLossKind::Lost);
    // The spell is no longer the graveyard card, but the grant the jailer outlasts stays gone from it.
    EXPECT_TRUE(grantedGraveyardKeywordsOf(game, server.library, spell).keywords.isEmpty());
    // With the jailer gone the same spell has no loss, and the grant comes back.
    CardToMove away;
    away.set_card_id(jailer->getId());
    ASSERT_EQ(
        players[0]->moveCard(ges, zone(players[0], ZoneNames::TABLE), {&away}, zone(players[0], ZoneNames::HAND), 0, 0),
        Response::RespOk);
    EXPECT_EQ(graveyardCastLossOf(game, server.library, spell).kind, AbilityLossKind::None);
    EXPECT_TRUE(grantedGraveyardKeywordsOf(game, server.library, spell).keywords.contains("Unearth:R"));
    // A spell that was not cast from a graveyard has no such loss.
    spell->setCastInfo(ZoneNames::HAND, 0);
    EXPECT_EQ(graveyardCastLossOf(game, server.library, spell).kind, AbilityLossKind::None);
}

TEST_F(T8614aRemoveAllAbilitiesGraveyardTest, GrantedGraveyardKeywordFollowsTimestamps)
{
    startGame();
    Server_Card *phoenix = put(players[0], "Test Phoenix", ZoneNames::GRAVE);
    ASSERT_NE(phoenix, nullptr);
    // The grant is older than the jailer: it is removed (CR 613.7).
    put(players[0], "Test Unearther");
    Server_Card *jailer = put(players[0], "Test Jailer");
    EXPECT_FALSE(grantedGraveyardKeywordsOf(game, server.library, phoenix).keywords.contains("Unearth:R"));
    // Once the jailer leaves, the grant is no longer outlasted by it.
    CardToMove move;
    move.set_card_id(jailer->getId());
    GameEventStorage ges;
    ASSERT_EQ(
        players[0]->moveCard(ges, zone(players[0], ZoneNames::TABLE), {&move}, zone(players[0], ZoneNames::HAND), 0, 0),
        Response::RespOk);
    EXPECT_TRUE(grantedGraveyardKeywordsOf(game, server.library, phoenix).keywords.contains("Unearth:R"));
}

TEST_F(T8614aRemoveAllAbilitiesGraveyardTest, GraveyardTriggerWatcherOffersWithoutJailer)
{
    startGame();
    EXPECT_EQ(watcherOffersAfterBearEnters(), 1);
}

TEST_F(T8614aRemoveAllAbilitiesGraveyardTest, GraveyardTriggerWatcherIsSilencedByJailer)
{
    startGame();
    put(players[0], "Test Jailer");
    EXPECT_EQ(watcherOffersAfterBearEnters(), 0);
}

TEST_F(T8614aRemoveAllAbilitiesGraveyardTest, GraveyardZoneIsClaimedByTheRemovalReader)
{
    using namespace rules;
    CardFace face;
    QStringList out;
    statics::checkContinuous(
        face,
        ScriptAbility::parse(QStringLiteral("Mode$ Continuous | Affected$ Card | "
                                            "AffectedZone$ Graveyard | RemoveAllAbilities$ False")),
        out);
    EXPECT_FALSE(out.isEmpty());
    for (const QString &why : out) {
        EXPECT_FALSE(why.startsWith(QLatin1String("zone:Continuous.AffectedZone"))) << why.toStdString();
    }
}

} // namespace

// CostPayer::pay: a printed Retrace/Jump-start/Harmonize on a graveyard-cast spell is lost with the card's abilities.
TEST_F(T8614aRemoveAllAbilitiesGraveyardTest, PayCostIgnoresPrintedGraveyardKeywordsWhileJailerStands)
{
    startGame();
    game->setActivePhase(3);
    put(players[0], "Test Jailer");
    put(players[0], "Test Land", ZoneNames::HAND);
    Server_Card *retracer = castFromGrave("Test Retracer");
    ASSERT_NE(retracer, nullptr);
    retracer->setCastInfo(ZoneNames::GRAVE, 0);
    addPool("r", 1);
    // Without the jailer Retrace owes a discard (a prompt); with it the card is cast for its mana cost alone.
    ASSERT_EQ(pay(retracer, false, "r", 1), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr) << "Retrace is lost: no discard is asked for";

    Server_Card *jumper = castFromGrave("Test Jumper");
    ASSERT_NE(jumper, nullptr);
    jumper->setCastInfo(ZoneNames::GRAVE, 0);
    addPool("r", 1);
    ASSERT_EQ(pay(jumper, false, "r", 1), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr) << "Jump-start is lost: no discard is asked for";

    Server_Card *harmonizer = castFromGrave("Test Harmonizer");
    ASSERT_NE(harmonizer, nullptr);
    harmonizer->setCastInfo(ZoneNames::GRAVE, 0);
    addPool("g", 4);
    EXPECT_NE(pay(harmonizer, true, "g", 4), Response::RespOk) << "Harmonize is lost: no alternative cost to pay";
}

TEST_F(T8614aRemoveAllAbilitiesGraveyardTest, PayCostKeepsPrintedGraveyardKeywordsWithoutJailer)
{
    startGame();
    game->setActivePhase(3);
    put(players[0], "Test Land", ZoneNames::HAND);
    Server_Card *retracer = castFromGrave("Test Retracer");
    ASSERT_NE(retracer, nullptr);
    retracer->setCastInfo(ZoneNames::GRAVE, 0);
    addPool("r", 1);
    pay(retracer, false, "r", 1);
    EXPECT_NE(game->getPendingResolve(), nullptr) << "control: Retrace asks for its discard";
}
