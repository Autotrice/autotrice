/** @file stack_convoke_grant_test.cpp
 *  @brief Continuous AffectedZone$ Stack granting Convoke/Improvise: Continuous AffectedZone$ Stack granting
 * Convoke/Improvise Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/server_counter.h"
#include "game/game_config.h"
#include "game/server_cant_actions.h"
#include "game/server_card.h"
#include "game/server_card_effects.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_mana.h"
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
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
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
    {"banner", "Name:Test Banner\nManaCost:1\nTypes:Enchantment\n"
               "S:Mode$ Continuous | Affected$ Card.YouCtrl | AffectedZone$ Stack | AddKeyword$ Convoke\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Bear", "Test Spell", "Test Banner", "Test Harmonize", "Test Lock"}) {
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

// CR 614.1: a replacement effect is not a triggered ability. A sacrifice it makes while a trigger resolves is not
// "by a triggered ability" for a CantSacrifice `ValidCause$ Triggered`.
TEST_F(LatentFixesTest, ATriggersSacrificeIsRefusedButAReplacementsInsideItIsNot)
{
    startGame();
    put(players[0], "Test Lock");
    Server_Card *bear = put(players[0], "Test Bear");
    ASSERT_NE(bear, nullptr);
    EXPECT_TRUE(serverrules::canSacrifice(bear, /*forCost=*/false, players[0]));
    game->setResolvingTriggered(true);
    EXPECT_FALSE(serverrules::canSacrifice(bear, /*forCost=*/false, players[0])) << "a triggered ability's sacrifice";
    {
        Server_Game::ReplacementScope replacement(game);
        EXPECT_TRUE(serverrules::canSacrifice(bear, /*forCost=*/false, players[0])) << "a replacement's sacrifice";
    }
    EXPECT_FALSE(serverrules::canSacrifice(bear, /*forCost=*/false, players[0])) << "the scope ends with the body";
    game->setResolvingTriggered(false);
}

} // namespace
