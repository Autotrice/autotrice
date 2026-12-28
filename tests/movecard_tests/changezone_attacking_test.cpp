/** @file changezone_attacking_test.cpp
 *  @brief param:ChangeZone.Attacking (non-KW-NINJUTSU): a ChangeZone move onto the battlefield with `Attacking$
 *         True` from the hand or a Remembered$ move (rule 508.4). The defender is the only opponent, or asked when
 *         there is more than one (as fixed_tokens_handler's TOKEN-ATTACKING picks).
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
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
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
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

// Strefan, Maurer Progenitor's shape: a forced single pick (Mandatory$ True) so there is no PICK_CARDS prompt in the
// way of the Attacking$ ask.
const char *kDropAttacker = "Name:Test Drop Attacker\nManaCost:2 B\nTypes:Sorcery\n"
                            "A:SP$ ChangeZone | Origin$ Hand | Destination$ Battlefield | ChangeType$ Creature | "
                            "Tapped$ True | Attacking$ True | Mandatory$ True\n";
// FLOW-R1: a Remembered$ move onto the battlefield with Attacking$ True (the planCards path, not planChosen).
const char *kExileAttacker = "Name:Test Exile Attacker\nManaCost:2 B\nTypes:Sorcery\n"
                             "A:SP$ ChangeZone | Hidden$ True | Origin$ Graveyard | Destination$ Exile | "
                             "ChangeType$ Creature | Mandatory$ True | RememberChanged$ True | SubAbility$ DBReturn\n"
                             "SVar:DBReturn:DB$ ChangeZone | Defined$ Remembered | Origin$ Exile | Destination$ "
                             "Battlefield | Tapped$ True | Attacking$ True\n";
const char *kBear = "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n";

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Drop Attacker", "Test Exile Attacker", "Test Bear", "Test Bear"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ChangeZoneAttackingTest : public ::testing::Test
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
        server.library.addScript("dropattacker", kDropAttacker);
        server.library.addScript("exileattacker", kExileAttacker);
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

    /// Starts a game with @p playerCount players (2 or 3).
    void startGame(int playerCount)
    {
        GameConfig config{.creatorInfo = users[0],
                          .gameId = 1,
                          .description = QString(),
                          .password = QString(),
                          .maxPlayers = playerCount,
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
        for (int i = 0; i < playerCount; ++i) {
            game->addPlayer(uis[i], rc, GameRoleInfo{}, false);
        }
        const auto all = game->getPlayers();
        for (int i = 0; i < playerCount; ++i) {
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

    /// Moves the first card called @p name from hand or the library to @p to and returns it.
    static Server_Card *put(Server_Player *player, const QString &name, const char *to)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            Server_CardZone *source = zone(player, from);
            Server_CardZone *dest = zone(player, to);
            const QList<Server_Card *> cards = source->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() == name) {
                    const QList<Server_Card *> before = dest->getCards();
                    CardToMove move;
                    // the library addresses cards by position, the hand by id
                    move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, source, {&move}, dest, 0, 0), Response::RespOk);
                    for (Server_Card *moved : dest->getCards()) {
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

    /// Sends everything in the player's hand to exile, so a test controls what the hand holds.
    static void emptyHand(Server_Player *player)
    {
        Server_CardZone *hand = zone(player, ZoneNames::HAND);
        while (!hand->getCards().isEmpty()) {
            CardToMove move;
            move.set_card_id(hand->getCards().first()->getId());
            GameEventStorage ges;
            ASSERT_EQ(player->moveCard(ges, hand, {&move}, zone(player, ZoneNames::EXILE), 0, 0), Response::RespOk);
        }
    }

    static Response::ResponseCode resolveWith(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode
    answer(Server_Player *player, unsigned promptId, unsigned option, GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(promptId);
        cmd.add_option(option);
        ResponseContainer rc(0);
        return player->cmdPromptResponse(cmd, rc, ges);
    }

    static Event_PromptRequest requestOf(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_PromptRequest::ext)) {
                return event.GetExtension(Event_PromptRequest::ext);
            }
        }
        return {};
    }

    Response::ResponseCode combatStep(Server_Player *p, Command_ConfirmCombat::Step step)
    {
        Command_ConfirmCombat cmd;
        cmd.set_step(step);
        cmd.set_force(true);
        ResponseContainer rc(0);
        GameEventStorage ges;
        return p->cmdConfirmCombat(cmd, rc, ges);
    }

    /// Makes combat active: @p bear (already on the battlefield) declared against @p defenderId, attackers confirmed.
    void makeCombatActive(Server_Player *attacker, Server_Card *bear, int defenderId)
    {
        ASSERT_NE(bear, nullptr);
        game->setActivePhase(5); // DECLARE_ATTACKERS
        Command_DeclareAttacker decl;
        decl.set_card_id(bear->getId());
        decl.set_defender_player_id(defenderId);
        decl.set_defender_card_id(-1);
        decl.set_force(true);
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(attacker->cmdDeclareAttacker(decl, rc, ges), Response::RespOk);
        ASSERT_EQ(combatStep(attacker, Command_ConfirmCombat::ATTACKERS), Response::RespOk);
        ASSERT_TRUE(game->getCombat().isActive());
    }
};

TEST_F(ChangeZoneAttackingTest, HandPickEntersAttackingTheOnlyOpponentAutomatically)
{
    startGame(2);
    Server_Card *attackerBear = put(players[0], "Test Bear", ZoneNames::TABLE);
    makeCombatActive(players[0], attackerBear, players[1]->getPlayerId());
    emptyHand(players[0]); // exactly one creature match: no PICK_CARDS detour before the Attacking$ ask
    put(players[0], "Test Bear", ZoneNames::HAND);
    const QList<Server_Card *> before = zone(players[0], ZoneNames::TABLE)->getCards();
    Server_Card *spell = put(players[0], "Test Drop Attacker", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolveWith(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(requestOf(ges).prompt().prompt_id(), 0u) << "the only match, and the only opponent: nothing to ask";
    Server_Card *entered = nullptr;
    for (Server_Card *card : zone(players[0], ZoneNames::TABLE)->getCards()) {
        if (!before.contains(card)) {
            entered = card;
        }
    }
    ASSERT_NE(entered, nullptr);
    EXPECT_EQ(entered->getName(), QStringLiteral("Test Bear"));
    EXPECT_TRUE(entered->getTapped());
    EXPECT_TRUE(entered->getAttacking());
    const CombatAttack *attack = game->getCombat().findAttack(0, entered->getId());
    ASSERT_NE(attack, nullptr);
    EXPECT_EQ(attack->defenderPlayerId, players[1]->getPlayerId());
    EXPECT_TRUE(attack->enteredAttacking);
}

TEST_F(ChangeZoneAttackingTest, HandPickAsksWhichOpponentWithMoreThanOne)
{
    startGame(3);
    Server_Card *attackerBear = put(players[0], "Test Bear", ZoneNames::TABLE);
    makeCombatActive(players[0], attackerBear, players[1]->getPlayerId());
    emptyHand(players[0]); // exactly one creature match: no PICK_CARDS detour before the Attacking$ ask
    put(players[0], "Test Bear", ZoneNames::HAND);
    const QList<Server_Card *> before = zone(players[0], ZoneNames::TABLE)->getCards();
    Server_Card *spell = put(players[0], "Test Drop Attacker", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolveWith(players[0], spell, ges), Response::RespOk);
    const Event_PromptRequest req = requestOf(ges);
    ASSERT_EQ(req.prompt().kind(), ServerInfo_Prompt::PICK_PLAYER);
    ASSERT_EQ(req.prompt().options_size(), 2);

    GameEventStorage done;
    ASSERT_EQ(answer(players[0], req.prompt().prompt_id(), 1, done), Response::RespOk);
    Server_Card *entered = nullptr;
    for (Server_Card *card : zone(players[0], ZoneNames::TABLE)->getCards()) {
        if (!before.contains(card)) {
            entered = card;
        }
    }
    ASSERT_NE(entered, nullptr);
    const CombatAttack *attack = game->getCombat().findAttack(0, entered->getId());
    ASSERT_NE(attack, nullptr);
    EXPECT_EQ(attack->defenderPlayerId, players[2]->getPlayerId()) << "the second option offered";
    EXPECT_TRUE(attack->enteredAttacking);
}

TEST_F(ChangeZoneAttackingTest, RememberedMoveEntersAttackingTheOnlyOpponentAutomatically)
{
    startGame(2);
    Server_Card *attackerBear = put(players[0], "Test Bear", ZoneNames::TABLE);
    makeCombatActive(players[0], attackerBear, players[1]->getPlayerId());
    Server_Card *victim = put(players[0], "Test Bear", ZoneNames::GRAVE);
    ASSERT_NE(victim, nullptr);
    const QList<Server_Card *> before = zone(players[0], ZoneNames::TABLE)->getCards();
    Server_Card *spell = put(players[0], "Test Exile Attacker", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolveWith(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(requestOf(ges).prompt().prompt_id(), 0u);
    Server_Card *entered = nullptr;
    for (Server_Card *card : zone(players[0], ZoneNames::TABLE)->getCards()) {
        if (!before.contains(card)) {
            entered = card;
        }
    }
    ASSERT_NE(entered, nullptr);
    EXPECT_EQ(entered->getName(), QStringLiteral("Test Bear"));
    EXPECT_TRUE(entered->getTapped());
    EXPECT_TRUE(entered->getAttacking());
    const CombatAttack *attack = game->getCombat().findAttack(0, entered->getId());
    ASSERT_NE(attack, nullptr);
    EXPECT_EQ(attack->defenderPlayerId, players[1]->getPlayerId());
    EXPECT_TRUE(attack->enteredAttacking);
}

static QString refusalOf(const GameEventStorage &ges)
{
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_GameLogNotice::ext)) {
            return QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
        }
    }
    return {};
}

TEST_F(ChangeZoneAttackingTest, OutsideCombatStaysManual)
{
    startGame(2);
    emptyHand(players[0]); // exactly one creature match: no PICK_CARDS detour before the Attacking$ refusal
    put(players[0], "Test Bear", ZoneNames::HAND);
    Server_Card *spell = put(players[0], "Test Drop Attacker", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolveWith(players[0], spell, ges), Response::RespContextError);
    EXPECT_FALSE(refusalOf(ges).isEmpty()) << "no combat to attack in";
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 0) << "a refusal moves nothing";
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), 1);
}

} // namespace
