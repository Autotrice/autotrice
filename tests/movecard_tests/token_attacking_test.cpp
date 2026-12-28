/** @file token_attacking_test.cpp
 *  @brief TOKEN-ATTACKING: tokens created "tapped and attacking" (TokenAttacking$) join the combat without being
 *         declared. Uses real Forge scripts read from FORGE_CARDSFOLDER (skipped when unset).
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_combat.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <QList>
#include <QProcessEnvironment>
#include <iostream>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_draw_cards.pb.h>
#include <libcockatrice/protocol/pb/command_flip_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_declare_blocker.pb.h>
#include <libcockatrice/protocol/pb/command_deal_combat_damage.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_set_phase_stops.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/rules/script_support.h>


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
    void sendProtocolItem(const GameEventContainer &container) override
    {
        for (const GameEvent &event : container.event_list()) {
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                notices.append(event.GetExtension(Event_GameLogNotice::ext).notice_type());
            }
        }
    }
    QList<int> notices;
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
};

/// The real script of @p file ("a/adeline_resplendent_cathar.txt"), or an empty string.
QString realScript(const QString &file)
{
    const QString folder = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    QFile f(folder + "/" + file);
    return !folder.isEmpty() && f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
}


std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Adeline, Resplendent Cathar", "Ainok Strike Leader", "Falconer Adept"}) {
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

class TokenAttackingTest : public ::testing::Test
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
        if (!realScript("a/adeline_resplendent_cathar.txt").isEmpty()) {
            for (const char *file : {"a/adeline_resplendent_cathar.txt", "a/ainok_strike_leader.txt",
                                     "f/falconer_adept.txt"}) {
                server.library.addScript(file, realScript(file));
            }
            for (const char *token : {"w_1_1_human", "r_1_1_goblin", "w_1_1_bird_flying"}) {
                server.library.addTokenScript(token, realScript(QStringLiteral("../tokenscripts/%1.txt").arg(token)));
            }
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

    /// A client's Command_MoveCard of @p card from @p from to the same player's @p to.
    Response::ResponseCode moveCmd(Server_Player *player, Server_Card *card, const char *from, const char *to,
                                   int faceDown = -1)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(from);
        CardToMove *item = cmd->mutable_cards_to_move()->add_card();
        item->set_card_id(card->getId());
        if (faceDown >= 0) {
            item->set_face_down(faceDown != 0);
        }
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(to);
        cmd->set_x(0);
        cmd->set_y(0);
        GameEventStorage ges;
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    /// Draws @p name into @p player's hand and casts it.
    Response::ResponseCode cast(Server_Player *player, const QString &name, int faceDown = -1)
    {
        Server_Card *card = place(player, name, ZoneNames::HAND);
        return card ? moveCmd(player, card, ZoneNames::HAND, ZoneNames::STACK, faceDown) : Response::RespNameNotFound;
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

    int noticeCount(Event_GameLogNotice::NoticeType type) const
    {
        return int(uis[0]->notices.count(int(type)));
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

    static constexpr int kDeclareBlockers = 6;

    Response::ResponseCode block(Server_Player *player, const Server_Card *blocker, const Server_Card *attacked)
    {
        Command_DeclareBlocker cmd;
        cmd.set_card_id(blocker->getId());
        cmd.set_attacker_player_id(players[0]->getPlayerId());
        cmd.set_attacker_card_id(attacked->getId());
        GameEventStorage ges;
        const Response::ResponseCode response = player->cmdDeclareBlocker(cmd, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode confirmBlockers(Server_Player *player, bool unconfirm = false)
    {
        Command_ConfirmCombat cmd;
        cmd.set_step(Command_ConfirmCombat::BLOCKERS);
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


#define NEED_FORGE()                                                                                                   \
    if (realScript("a/adeline_resplendent_cathar.txt").isEmpty()) {                                                    \
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";                                                                   \
    }

#define RESOLVE_OFFER(player, offer)                                                                                   \
    do {                                                                                                               \
        Command_ResolveCard resolveCmd;                                                                                \
        resolveCmd.set_card_id((offer)->getId());                                                                      \
        GameEventStorage resolveGes;                                                                                   \
        ASSERT_EQ((player)->cmdResolveCard(resolveCmd, rc, resolveGes), Response::RespOk);                             \
        resolveGes.sendToGame(game);                                                                                   \
    } while (0)

TEST_F(TokenAttackingTest, WheneverYouAttackMakesOneAttackingTokenPerOpponent)
{
    NEED_FORGE();
    startGame();
    place(players[0], "Adeline, Resplendent Cathar", ZoneNames::TABLE);
    game->setActivePhase(kDeclareAttackers);
    attacker("Test Bear", 1);
    ASSERT_EQ(confirm(players[0]), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    RESOLVE_OFFER(players[0], offers(players[0]).first());

    const QList<CombatAttack> &attacks = game->getCombat().getAttacks();
    ASSERT_EQ(attacks.size(), 3) << "the bear and one token for each opponent";
    QSet<int> attacked;
    int entered = 0;
    for (const CombatAttack &attack : attacks) {
        if (!attack.enteredAttacking) {
            continue;
        }
        ++entered;
        attacked.insert(attack.defenderPlayerId);
        Server_Card *token = zone(players[0], ZoneNames::TABLE)->getCard(attack.attackerCardId);
        ASSERT_NE(token, nullptr);
        EXPECT_TRUE(token->getTapped());
        EXPECT_TRUE(token->getAttacking());
        EXPECT_EQ(token->getName(), QString("Human Token"));
    }
    EXPECT_EQ(entered, 2);
    EXPECT_EQ(attacked, (QSet<int>{players[1]->getPlayerId(), players[2]->getPlayerId()}));
    EXPECT_GT(noticeCount(Event_GameLogNotice::ENTERED_ATTACKING), 1);
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "tokens never attacked as declared attackers";
}

TEST_F(TokenAttackingTest, WhenYouAttackWithThisCreatureMakesAGoblinPerOpponent)
{
    NEED_FORGE();
    startGame();
    game->setActivePhase(kDeclareAttackers);
    attacker("Ainok Strike Leader", 2);
    ASSERT_EQ(confirm(players[0]), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    RESOLVE_OFFER(players[0], offers(players[0]).first());
    int defendedBy1 = 0;
    int defendedBy2 = 0;
    for (const CombatAttack &attack : game->getCombat().getAttacks()) {
        if (attack.enteredAttacking) {
            (attack.defenderPlayerId == players[1]->getPlayerId() ? defendedBy1 : defendedBy2) += 1;
        }
    }
    EXPECT_EQ(defendedBy1, 1);
    EXPECT_EQ(defendedBy2, 1);
}

TEST_F(TokenAttackingTest, TrueFormAttacksWhatItsSourceAttacksAndDealsDamageAndUndoes)
{
    NEED_FORGE();
    startGame();
    game->setActivePhase(kDeclareAttackers);
    Server_Card *adept = attacker("Falconer Adept", 2);
    adept->setPT(QStringLiteral("2/3")); // a client sends the printed values; the server does not read them from the script
    ASSERT_EQ(confirm(players[0]), Response::RespOk);
    const QList<Server_Card *> mine = offers(players[0]);
    ASSERT_EQ(mine.size(), 1);
    RESOLVE_OFFER(players[0], mine.first());
    ASSERT_EQ(game->getCombat().getAttacks().size(), 2);
    const CombatAttack *tokenAttack = nullptr;
    for (const CombatAttack &attack : game->getCombat().getAttacks()) {
        if (attack.attackerCardId != adept->getId()) {
            tokenAttack = &attack;
        }
    }
    ASSERT_NE(tokenAttack, nullptr);
    EXPECT_TRUE(tokenAttack->enteredAttacking);
    EXPECT_EQ(tokenAttack->defenderPlayerId, players[2]->getPlayerId()) << "the player its source attacks";

    // It deals combat damage like a declared attacker.
    game->setActivePhase(kDeclareBlockers);
    ASSERT_EQ(confirmBlockers(players[2]), Response::RespOk);
    const int lifeBefore = players[2]->getLifeTotal();
    {
        Command_DealCombatDamage cmd;
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdDealCombatDamage(cmd, rc, ges), Response::RespOk);
        ges.sendToGame(game);
    }
    EXPECT_EQ(players[2]->getLifeTotal(), lifeBefore - 2 - 1);
}

TEST_F(TokenAttackingTest, OutsideCombatTheTokenJustEnters)
{
    NEED_FORGE();
    startGame();
    place(players[0], "Adeline, Resplendent Cathar", ZoneNames::TABLE);
    // No combat: the attack trigger never fires, and no combat state is made up.
    EXPECT_FALSE(game->getCombat().isActive());
    EXPECT_TRUE(offers(players[0]).isEmpty());
}

TEST_F(TokenAttackingTest, AutomationOffAutomatesNothing)
{
    NEED_FORGE();
    startGame(false);
    place(players[0], "Adeline, Resplendent Cathar", ZoneNames::TABLE);
    game->setActivePhase(kDeclareAttackers);
    EXPECT_TRUE(offers(players[0]).isEmpty());
    EXPECT_FALSE(game->getCombat().isActive());
}

} // namespace
