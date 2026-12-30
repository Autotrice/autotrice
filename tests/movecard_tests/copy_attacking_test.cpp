/** @file copy_attacking_test.cpp
 *  @brief COPY-ATTACKING: `CopyPermanent | TokenAttacking$ True` tokens enter tapped and attacking (rule 508.4).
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
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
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
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"copier",
     "Name:Test Copier\nManaCost:2 R\nTypes:Creature Goblin\nPT:3/3\n"
     "T:Mode$ Attacks | ValidCard$ Card.Self | Execute$ TrigCopy | TriggerZones$ Battlefield | TriggerDescription$ x\n"
     "SVar:TrigCopy:DB$ CopyPermanent | Defined$ Self | TokenTapped$ True | TokenAttacking$ True\n"},
    // Copies itself when another creature of its controller attacks (it isn't attacking itself).
    {"scout",
     "Name:Test Scout\nManaCost:2 R\nTypes:Creature Scout\nPT:1/1\n"
     "T:Mode$ Attacks | ValidCard$ Creature.Other+YouCtrl | Execute$ TrigCopy | TriggerZones$ Battlefield | TriggerDescription$ x\n"
     "SVar:TrigCopy:DB$ CopyPermanent | Defined$ Self | TokenTapped$ True | TokenAttacking$ True\n"},
    // Copies itself when an opponent's creature attacks, so its controller resolves it in the opponent's combat.
    {"watcher",
     "Name:Test Watcher\nManaCost:2 R\nTypes:Creature Watcher\nPT:1/1\n"
     "T:Mode$ Attacks | ValidCard$ Creature.OppCtrl | Execute$ TrigCopy | TriggerZones$ Battlefield | TriggerDescription$ x\n"
     "SVar:TrigCopy:DB$ CopyPermanent | Defined$ Self | TokenTapped$ True | TokenAttacking$ True\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Copier", "Test Scout", "Test Watcher"}) {
        deck.addCard(name, "main");
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 4; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class CopyAttackingTest : public ::testing::Test
{
protected:
    LowestRng testRng;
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

    /// Moves the first card called @p name from the library to @p to (a zone name) outside any command.
    static Server_Card *place(Server_Player *player, const QString &name, const char *to)
    {
        for (const char *from : {ZoneNames::DECK, ZoneNames::HAND}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int index = 0; index < cards.size(); ++index) {
                if (cards[index]->getName() != name || qstrcmp(from, to) == 0) {
                    continue;
                }
                const QList<Server_Card *> before = zone(player, to)->getCards();
                CardToMove move;
                move.set_card_id(index); // hidden zones address a card by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0), Response::RespOk);
                for (Server_Card *card : zone(player, to)->getCards()) {
                    if (!before.contains(card)) {
                        return card;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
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

    static constexpr int kDeclareAttackers = 5;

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

    /// Puts @p name on player 0's battlefield and declares it against @p defender.
    Server_Card *attacker(const QString &name, int defender = 1, int defenderCard = -1)
    {
        Server_Card *card = place(players[0], name, ZoneNames::TABLE);
        EXPECT_EQ(declare(players[0], card, defender, defenderCard), Response::RespOk);
        return card;
    }
};


#define RESOLVE_OFFER(player, offer)                                                                                   \
    do {                                                                                                               \
        Command_ResolveCard resolveCmd;                                                                                \
        resolveCmd.set_card_id((offer)->getId());                                                                      \
        GameEventStorage resolveGes;                                                                                   \
        ASSERT_EQ((player)->cmdResolveCard(resolveCmd, rc, resolveGes), Response::RespOk);                             \
        resolveGes.sendToGame(game);                                                                                   \
    } while (0)

TEST_F(CopyAttackingTest, CopyOfSourceEntersAttackingWhatItsSourceAttacksAndUndoes)
{
    startGame();
    game->setActivePhase(kDeclareAttackers);
    Server_Card *copier = attacker("Test Copier", 2);
    ASSERT_EQ(confirm(players[0]), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    RESOLVE_OFFER(players[0], offers(players[0]).first());

    const CombatAttack *tokenAttack = nullptr;
    for (const CombatAttack &attack : game->getCombat().getAttacks()) {
        if (attack.attackerCardId != copier->getId()) {
            tokenAttack = &attack;
        }
    }
    ASSERT_NE(tokenAttack, nullptr);
    EXPECT_TRUE(tokenAttack->enteredAttacking);
    EXPECT_EQ(tokenAttack->defenderPlayerId, players[2]->getPlayerId());
    Server_Card *token = zone(players[0], ZoneNames::TABLE)->getCard(tokenAttack->attackerCardId);
    ASSERT_NE(token, nullptr);
    EXPECT_TRUE(token->getTapped());
    EXPECT_TRUE(token->getAttacking());

    Command_UndoResolve undo;
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdUndoResolve(undo, rc, ges), Response::RespOk);
    ges.sendToGame(game);
    EXPECT_EQ(game->getCombat().getAttacks().size(), 1) << "undo takes the token out of combat";
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 1);
}

TEST_F(CopyAttackingTest, AutomationOffAutomatesNothing)
{
    startGame(false);
    place(players[0], "Test Copier", ZoneNames::TABLE);
    game->setActivePhase(kDeclareAttackers);
    EXPECT_TRUE(offers(players[0]).isEmpty());
    EXPECT_FALSE(game->getCombat().isActive());
}

TEST_F(CopyAttackingTest, SupportCheck)
{
    using rules::ScriptAbility;
    const auto reasons = [](const char *line) {
        return rules::checkAbilityLink(ScriptAbility::parse(line), false, nullptr);
    };
    EXPECT_TRUE(reasons("DB$ CopyPermanent | Defined$ Self | TokenAttacking$ True").isEmpty());
    EXPECT_TRUE(reasons("DB$ CopyPermanent | ValidTgts$ Creature | TokenAttacking$ True | Controller$ You").isEmpty());
    // t8-094: populate, a trigger's batch and remembered / selector-named cards join the combat too.
    EXPECT_TRUE(reasons("DB$ CopyPermanent | Populate$ True | TokenAttacking$ True").isEmpty());
    EXPECT_TRUE(reasons("DB$ CopyPermanent | Defined$ Remembered | TokenAttacking$ True").isEmpty());
    EXPECT_TRUE(reasons("DB$ CopyPermanent | Defined$ Valid Creature.YouCtrl | TokenAttacking$ True").isEmpty());
    // Defined$ TriggeredCards needs a trigger's batch, so it is judged inside the trigger, not standalone.
    EXPECT_FALSE(reasons("DB$ CopyPermanent | Defined$ TriggeredCards | TokenAttacking$ True").isEmpty());
    EXPECT_FALSE(reasons("DB$ CopyPermanent | Defined$ Self | TokenAttacking$ True | Controller$ Opponent").isEmpty());
}

TEST_F(CopyAttackingTest, NonActivePlayerResolvingInOpponentsCombatEntersWithoutAttacking)
{
    startGame();
    place(players[1], "Test Watcher", ZoneNames::TABLE);
    game->setActivePhase(kDeclareAttackers);
    attacker("Test Bear", 2);
    ASSERT_EQ(confirm(players[0]), Response::RespOk);
    ASSERT_EQ(offers(players[1]).size(), 1);
    RESOLVE_OFFER(players[1], offers(players[1]).first());

    EXPECT_EQ(game->getPendingResolve(), nullptr) << "no defender question outside the caster's own combat";
    EXPECT_EQ(game->getCombat().getAttacks().size(), 1) << "only the opponent's bear attacks";
    const QList<Server_Card *> table = zone(players[1], ZoneNames::TABLE)->getCards();
    ASSERT_EQ(table.size(), 2);
    for (const Server_Card *card : table) {
        EXPECT_FALSE(card->getAttacking());
    }
    EXPECT_TRUE(table.last()->getTapped()) << "TokenTapped$ still applies";
}

TEST_F(CopyAttackingTest, ActivePlayerCopyOfNonAttackerAsksWhichOpponentToAttack)
{
    startGame();
    place(players[0], "Test Scout", ZoneNames::TABLE);
    game->setActivePhase(kDeclareAttackers);
    attacker("Test Bear", 1);
    ASSERT_EQ(confirm(players[0]), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    RESOLVE_OFFER(players[0], offers(players[0]).first());

    ASSERT_NE(game->getPendingResolve(), nullptr);
    const PromptSpec &spec = game->getPendingResolve()->spec;
    EXPECT_EQ(spec.kind, PromptSpec::PickPlayer);
    EXPECT_EQ(spec.options.size(), 2);
    int index = -1;
    for (int i = 0; i < spec.options.size(); ++i) {
        if (spec.options[i].playerId == players[2]->getPlayerId()) {
            index = i;
        }
    }
    ASSERT_GE(index, 0);
    Command_PromptResponse pick;
    pick.set_prompt_id(game->getPendingResolve()->promptId);
    pick.add_option(unsigned(index));
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdPromptResponse(pick, rc, ges), Response::RespOk);
    ges.sendToGame(game);

    const CombatAttack *tokenAttack = nullptr;
    for (const CombatAttack &attack : game->getCombat().getAttacks()) {
        if (attack.enteredAttacking) {
            tokenAttack = &attack;
        }
    }
    ASSERT_NE(tokenAttack, nullptr);
    EXPECT_EQ(tokenAttack->defenderPlayerId, players[2]->getPlayerId());
}

TEST_F(CopyAttackingTest, SingleOpponentLeftIsTheDefenderWithoutAsking)
{
    startGame();
    Command_Concede concede;
    GameEventStorage concedeGes;
    ASSERT_EQ(players[2]->cmdConcede(concede, rc, concedeGes), Response::RespOk);
    concedeGes.sendToGame(game);
    place(players[0], "Test Scout", ZoneNames::TABLE);
    game->setActivePhase(kDeclareAttackers);
    attacker("Test Bear", 1);
    ASSERT_EQ(confirm(players[0]), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    RESOLVE_OFFER(players[0], offers(players[0]).first());

    EXPECT_EQ(game->getPendingResolve(), nullptr);
    const CombatAttack *tokenAttack = nullptr;
    for (const CombatAttack &attack : game->getCombat().getAttacks()) {
        if (attack.enteredAttacking) {
            tokenAttack = &attack;
        }
    }
    ASSERT_NE(tokenAttack, nullptr);
    EXPECT_EQ(tokenAttack->defenderPlayerId, players[1]->getPlayerId());
}

} // namespace
