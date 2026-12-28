/** @file train_t5b_trig_combat_params_attacks_test.cpp
 *  @brief Attacks declaration facts (FirstAttack$, AttackDifferentPlayers$, DefendingPlayerPoisoned$) offered by the
 *         server. Has its own scripts and deck; scripts are made-up cards in Forge syntax.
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
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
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

/// A server with a card script library, as Servatrice has when game/forge_cardsfolder is set.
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
    // FirstAttack$: offered only the first time this attacker attacks this turn.
    {"aurelia", "Name:Test Aurelia\nManaCost:2 W\nTypes:Creature Angel\nPT:2/2\n"
                "T:Mode$ Attacks | ValidCard$ Card.Self | FirstAttack$ True | TriggerZones$ Battlefield | Execute$ "
                "TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    // AttackDifferentPlayers$: another attacker is attacking another player.
    {"courier", "Name:Test Courier\nManaCost:1 U\nTypes:Creature Human\nPT:1/1\n"
                "T:Mode$ Attacks | ValidCard$ Card.Self | AttackDifferentPlayers$ True | TriggerZones$ Battlefield | "
                "Execute$ TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    // DefendingPlayerPoisoned$: the attacked player has poison counters.
    {"rat", "Name:Test Rat\nManaCost:1 B\nTypes:Creature Rat\nPT:1/1\n"
            "T:Mode$ Attacks | ValidCard$ Card.Self | DefendingPlayerPoisoned$ True | TriggerZones$ Battlefield | "
            "Execute$ TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"walker", "Name:Test Walker\nManaCost:2 U\nTypes:Planeswalker Jace\nLoyalty:3\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Aurelia", "Test Courier", "Test Rat"}) {
        for (int i = 0; i < 3; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 9; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 3; ++i) {
        deck.addCard("Test Walker", "main");
    }
    for (int i = 0; i < 12; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class TrigCombatParamsAttacksTest : public ::testing::Test
{
protected:
    QuietRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};
    ResponseContainer rc{0};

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

    void startGame(bool commander = false)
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
                          .automateCardEffects = true};
        game = new Server_Game(config, &room);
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
        ASSERT_EQ(game->getActivePlayer(), players[0]->getPlayerId());
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from the library or hand to @p to (a zone name) outside any command.
    static Server_Card *place(Server_Player *player, const QString &name, const char *to)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() != name) {
                    continue;
                }
                const QList<Server_Card *> before = zone(player, to)->getCards();
                CardToMove move;
                move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0), Response::RespOk);
                for (Server_Card *moved : zone(player, to)->getCards()) {
                    if (!before.contains(moved)) {
                        return moved;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static constexpr int kDeclareAttackers = 5;
    static constexpr int kMain2 = 9;

    Response::ResponseCode declare(Server_Player *player, const Server_Card *card, int defender, int defenderCard = -1)
    {
        Command_DeclareAttacker cmd;
        cmd.set_card_id(card->getId());
        cmd.set_defender_player_id(defender);
        cmd.set_defender_card_id(defenderCard);
        GameEventStorage ges;
        const Response::ResponseCode response = player->cmdDeclareAttacker(cmd, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode confirm(Server_Player *player, bool unconfirm = false)
    {
        Command_ConfirmCombat cmd;
        cmd.set_step(Command_ConfirmCombat::ATTACKERS);
        cmd.set_unconfirm(unconfirm);
        GameEventStorage ges;
        const Response::ResponseCode response = player->cmdConfirmCombat(cmd, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    static QList<Server_Card *> offers(Server_Player *player)
    {
        QList<Server_Card *> result;
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                result.append(card);
            }
        }
        return result;
    }

    static int offeredNamed(const QList<Server_Card *> &list, const char *name)
    {
        int n = 0;
        for (const Server_Card *card : list) {
            n += card->getName() == name ? 1 : 0;
        }
        return n;
    }

    void addPoison(Server_Player *player, int amount = 1)
    {
        GameEventStorage ges;
        ASSERT_TRUE(player->changeCounter(player->getPoisonCounterId(), amount, ges));
    }
};

TEST_F(TrigCombatParamsAttacksTest, FirstAttackIsOfferedOnlyOnTheFirstDeclaration)
{
    startGame();
    game->setActivePhase(kDeclareAttackers);
    Server_Card *angel = place(players[0], "Test Aurelia", ZoneNames::TABLE);
    ASSERT_EQ(declare(players[0], angel, 1), Response::RespOk);
    ASSERT_EQ(confirm(players[0]), Response::RespOk);
    EXPECT_EQ(offeredNamed(offers(players[0]), "Test Aurelia"), 1) << "the first attack this turn";

    // Unconfirming and declaring it again only edits this combat's declaration (CR 508.1: attackers are declared once
    // per combat). #1963's own follow-up stands the old entry down first, so it is still the first attack: the
    // offer is made again for the declaration that stands, and only once.
    ASSERT_EQ(confirm(players[0], true), Response::RespOk);
    ASSERT_EQ(declare(players[0], angel, 1), Response::RespOk);
    ASSERT_EQ(confirm(players[0]), Response::RespOk);
    const QList<Server_Card *> afterFirstCombat = offers(players[0]);
    EXPECT_EQ(offeredNamed(afterFirstCombat, "Test Aurelia"), 1)
        << "a re-declaration in the same combat is still the first attack";

    // An additional combat phase this turn makes it attack a second time: no new offer.
    game->setActivePhase(kMain2);
    game->setActivePhase(kDeclareAttackers);
    angel->setTapped(false);
    ASSERT_EQ(declare(players[0], angel, 1), Response::RespOk);
    ASSERT_EQ(confirm(players[0]), Response::RespOk);
    QList<Server_Card *> added = offers(players[0]);
    for (Server_Card *offer : afterFirstCombat) {
        added.removeAll(offer);
    }
    EXPECT_EQ(offeredNamed(added, "Test Aurelia"), 0) << "the second combat's attack";
}

TEST_F(TrigCombatParamsAttacksTest, RedeclaringAgainstTheSamePlayerIsStillOneAttack)
{
    startGame();
    game->setActivePhase(kDeclareAttackers);
    Server_Card *angel = place(players[0], "Test Aurelia", ZoneNames::TABLE);
    Server_Card *walker = place(players[1], "Test Walker", ZoneNames::TABLE);
    // Clicking the same defender again replaces the declaration; it is not a second attack.
    ASSERT_EQ(declare(players[0], angel, 1), Response::RespOk);
    ASSERT_EQ(declare(players[0], angel, 1), Response::RespOk);
    // Retargeting to a permanent of that same player replaces it too.
    ASSERT_EQ(declare(players[0], angel, 1, walker->getId()), Response::RespOk);
    ASSERT_EQ(confirm(players[0]), Response::RespOk);
    EXPECT_EQ(offeredNamed(offers(players[0]), "Test Aurelia"), 1) << "it still attacked only once";
}

TEST_F(TrigCombatParamsAttacksTest, AttackDifferentPlayersNeedsAnotherAttackerOnAnotherPlayer)
{
    startGame();
    game->setActivePhase(kDeclareAttackers);
    Server_Card *courier = place(players[0], "Test Courier", ZoneNames::TABLE);
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_EQ(declare(players[0], courier, 1), Response::RespOk);
    ASSERT_EQ(declare(players[0], bear, 1), Response::RespOk);
    ASSERT_EQ(confirm(players[0]), Response::RespOk);
    EXPECT_EQ(offeredNamed(offers(players[0]), "Test Courier"), 0) << "both attack player 1";

    ASSERT_EQ(confirm(players[0], true), Response::RespOk);
    ASSERT_EQ(declare(players[0], bear, 2), Response::RespOk);
    ASSERT_EQ(confirm(players[0]), Response::RespOk);
    EXPECT_EQ(offeredNamed(offers(players[0]), "Test Courier"), 1) << "the bear attacks player 2 now";
}

TEST_F(TrigCombatParamsAttacksTest, DefendingPlayerPoisonedNeedsPoisonOnTheDefender)
{
    // The server keeps a poison counter only under Commander rules (Server_Player::setupZones), as the other poison
    // tests (combat_toxic_test) assume; without one addPoison has nothing to raise.
    startGame(true);
    game->setActivePhase(kDeclareAttackers);
    Server_Card *rat = place(players[0], "Test Rat", ZoneNames::TABLE);
    ASSERT_EQ(declare(players[0], rat, 1), Response::RespOk);
    ASSERT_EQ(confirm(players[0]), Response::RespOk);
    EXPECT_EQ(offeredNamed(offers(players[0]), "Test Rat"), 0) << "player 1 is not poisoned";

    ASSERT_EQ(confirm(players[0], true), Response::RespOk);
    addPoison(players[1]);
    ASSERT_EQ(confirm(players[0]), Response::RespOk);
    EXPECT_EQ(offeredNamed(offers(players[0]), "Test Rat"), 1) << "player 1 has a poison counter now";
}

} // namespace
