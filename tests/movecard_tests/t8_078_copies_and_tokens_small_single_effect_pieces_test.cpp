/** @file t8_078_copies_and_tokens_small_single_effect_pieces_test.cpp
 *  @brief TRAIN-T8-078: Token options (TokenPower / TokenToughness read alone or from a count, TokenBlocking
 *         $ TriggeredAttacker) and the counts they read (TriggeredDevoured, greatest cast mana value). Uses made-up
 *         scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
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
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_declare_blocker.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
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

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    // Brimaz's block trigger: the blocker makes a token that blocks the same attacker.
    {"brimaz", "Name:Test Brimaz\nManaCost:1 W W\nTypes:Creature Cat\nPT:3/4\n"
               "T:Mode$ AttackerBlocked | ValidCard$ Creature | ValidBlocker$ Card.Self | Execute$ TrigTokenBlocking\n"
               "SVar:TrigTokenBlocking:DB$ Token | TokenScript$ w_1_1_cat | TokenOwner$ You | "
               "TokenBlocking$ TriggeredAttacker\n"},
    // Purphoros's Intervention's shape: only the power is given, the token script prints `*/1`.
    {"flare", "Name:Test Flare\nManaCost:R\nTypes:Sorcery\n"
              "A:SP$ Token | TokenScript$ r_x_1_elemental | TokenOwner$ You | TokenPower$ X\n"
              "SVar:X:Count$Valid Creature.YouCtrl\n"},
    // Inscription of Insight's token mode: the size is the targeted player's hand.
    {"insight", "Name:Test Insight\nManaCost:U\nTypes:Sorcery\n"
                "A:SP$ Token | ValidTgts$ Player | TokenScript$ u_x_x_illusion | TokenOwner$ TargetedPlayer | "
                "TokenPower$ Z | TokenToughness$ Z\n"
                "SVar:Z:TargetedPlayer$CardsInHand\n"},
};

QString scriptText(const char *path)
{
    for (const auto &[p, text] : kScripts) {
        if (qstrcmp(p, path) == 0) {
            return QString::fromLatin1(text);
        }
    }
    return {};
}

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 5; ++i) {
        deck.addCard("Test Brimaz", "main");
        deck.addCard("Test Flare", "main");
        deck.addCard("Test Insight", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T8078CopiesAndTokensTest : public ::testing::Test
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
        server.library.addTokenScript("w_1_1_cat", "Name:Cat Token\nManaCost:no cost\nColors:white\n"
                                                   "Types:Creature Cat\nPT:1/1\nOracle:\n");
        server.library.addTokenScript("r_x_1_elemental", "Name:Elemental Token\nManaCost:no cost\nColors:red\n"
                                                         "Types:Creature Elemental\nPT:*/1\nOracle:\n");
        server.library.addTokenScript("u_x_x_illusion", "Name:Illusion Token\nManaCost:no cost\nColors:blue\n"
                                                        "Types:Creature Illusion\nPT:*/*\nOracle:\n");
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

    static Server_Card *findIn(Server_Player *player, const char *zoneName, const QString &name)
    {
        for (Server_Card *card : zone(player, zoneName)->getCards()) {
            if (card->getName() == name) {
                return card;
            }
        }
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
    static constexpr int kDeclareBlockers = 6;

    Response::ResponseCode declare(Server_Player *player, const Server_Card *card, int defender)
    {
        Command_DeclareAttacker cmd;
        cmd.set_card_id(card->getId());
        cmd.set_defender_player_id(defender);
        cmd.set_defender_card_id(-1);
        GameEventStorage ges;
        const Response::ResponseCode response = player->cmdDeclareAttacker(cmd, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode confirm(Server_Player *player, bool blockers, bool unconfirm = false)
    {
        Command_ConfirmCombat cmd;
        cmd.set_step(blockers ? Command_ConfirmCombat::BLOCKERS : Command_ConfirmCombat::ATTACKERS);
        cmd.set_unconfirm(unconfirm);
        GameEventStorage ges;
        const Response::ResponseCode response = player->cmdConfirmCombat(cmd, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode block(Server_Player *player, const Server_Card *blocker, const Server_Card *attacked)
    {
        Command_DeclareBlocker cmd;
        cmd.set_card_id(blocker->getId());
        cmd.set_attacker_player_id(attacked->getZone()->getPlayer()->getPlayerId());
        cmd.set_attacker_card_id(attacked->getId());
        GameEventStorage ges;
        const Response::ResponseCode response = player->cmdDeclareBlocker(cmd, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    ResponseContainer rc{0};

    static QString noticeText(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                const Event_GameLogNotice notice = event.GetExtension(Event_GameLogNotice::ext);
                return notice.reason().empty() ? QString::fromStdString(notice.card_name())
                                               : QString::fromStdString(notice.reason());
            }
        }
        return {};
    }
};

/// Whether every ability and trigger of a made-up one-face script is automated by the support check.
bool scriptSupported(const QString &body)
{
    const rules::CardScript script = rules::CardScript::parse(QStringLiteral("Name:Test\nManaCost:1\n") + body);
    if (script.faces.isEmpty()) {
        return false;
    }
    const rules::FaceSupport support = rules::checkSupport(script.faces[0]);
    if (support.abilities.isEmpty()) {
        return false;
    }
    for (const rules::AbilitySupport &ability : support.abilities) {
        if (!ability.supported) {
            return false;
        }
    }
    return true;
}

// Brimaz: the token enters blocking the attacker the trigger named, and one undo puts the combat back.
TEST_F(T8078CopiesAndTokensTest, TokenBlockingTriggeredAttackerBlocksTheAttacker)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *brimaz = put(players[1], "Test Brimaz");
    ASSERT_TRUE(bear && brimaz);
    game->setActivePhase(kDeclareAttackers);
    ASSERT_EQ(declare(players[0], bear, players[1]->getPlayerId()), Response::RespOk);
    ASSERT_EQ(confirm(players[0], false), Response::RespOk);
    game->setActivePhase(kDeclareBlockers);
    ASSERT_EQ(block(players[1], brimaz, bear), Response::RespOk);
    ASSERT_EQ(confirm(players[1], true), Response::RespOk);
    const QList<Server_Card *> offered = offers(players[1]);
    ASSERT_EQ(offered.size(), 1);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[1], offered.first(), ges), Response::RespOk);
    ges.sendToGame(game);
    Server_Card *cat = findIn(players[1], ZoneNames::TABLE, QStringLiteral("Cat Token"));
    ASSERT_NE(cat, nullptr);
    const int catId = cat->getId(); // the undo destroys the token
    const CombatAttack *attack = game->getCombat().findBlockedAttack(players[1]->getPlayerId(), cat->getId());
    ASSERT_NE(attack, nullptr);
    EXPECT_EQ(attack->attackerCardId, bear->getId());
    // Brimaz still blocks too.
    EXPECT_NE(game->getCombat().findBlockedAttack(players[1]->getPlayerId(), brimaz->getId()), nullptr);

    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[1], undoGes), Response::RespOk);
    undoGes.sendToGame(game);
    EXPECT_EQ(findIn(players[1], ZoneNames::TABLE, QStringLiteral("Cat Token")), nullptr);
    EXPECT_NE(game->getCombat().findBlockedAttack(players[1]->getPlayerId(), brimaz->getId()), nullptr);
    EXPECT_EQ(game->getCombat().blockedAttackCount(players[1]->getPlayerId(), catId), 0);
}

// Purphoros's Intervention / Urabrask's Forge: `TokenPower$ X` alone makes an X/1 (the script prints `*/1`).
TEST_F(T8078CopiesAndTokensTest, TokenPowerAloneKeepsTheScriptsToughness)
{
    startGame();
    ASSERT_TRUE(put(players[0], "Test Bear"));
    ASSERT_TRUE(put(players[0], "Test Bear"));
    ASSERT_TRUE(put(players[0], "Test Bear"));
    Server_Card *spell = put(players[0], "Test Flare", ZoneNames::STACK);
    ASSERT_TRUE(spell);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ges.sendToGame(game);
    Server_Card *token = findIn(players[0], ZoneNames::TABLE, QStringLiteral("Elemental Token"));
    ASSERT_NE(token, nullptr);
    EXPECT_EQ(token->getPT(), QString("3/1"));
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    undoGes.sendToGame(game);
    EXPECT_EQ(findIn(players[0], ZoneNames::TABLE, QStringLiteral("Elemental Token")), nullptr);
}

// Inscription of Insight: the opponent targeted gets the token, as big as their hand, not the caster's.
TEST_F(T8078CopiesAndTokensTest, TokenSizeIsTheTargetedPlayersHand)
{
    startGame();
    for (int i = 0; i < 2; ++i) {
        CardToMove top;
        top.set_card_id(0);
        GameEventStorage drawGes;
        ASSERT_EQ(players[1]->moveCard(drawGes, zone(players[1], ZoneNames::DECK), {&top},
                                       zone(players[1], ZoneNames::HAND), 0, 0),
                  Response::RespOk);
    }
    Server_Card *spell = put(players[0], "Test Insight", ZoneNames::STACK);
    ASSERT_TRUE(spell);
    const int hand = zone(players[1], ZoneNames::HAND)->getCards().size();
    ASSERT_NE(hand, zone(players[0], ZoneNames::HAND)->getCards().size());
    Command_CreateArrow cmd;
    cmd.set_start_player_id(players[0]->getPlayerId());
    cmd.set_start_zone(ZoneNames::STACK);
    cmd.set_start_card_id(spell->getId());
    cmd.set_target_player_id(players[1]->getPlayerId());
    GameEventStorage arrowGes;
    ASSERT_EQ(players[0]->cmdCreateArrow(cmd, rc, arrowGes), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ges.sendToGame(game);
    EXPECT_EQ(findIn(players[0], ZoneNames::TABLE, QStringLiteral("Illusion Token")), nullptr);
    Server_Card *token = findIn(players[1], ZoneNames::TABLE, QStringLiteral("Illusion Token"));
    ASSERT_NE(token, nullptr);
    EXPECT_EQ(token->getPT(), QStringLiteral("%1/%1").arg(hand));
}

TEST(ScriptSupportT8078, PowerOnlyAndToughnessOnlyTokensAreRead)
{
    EXPECT_TRUE(scriptSupported("A:AB$ Token | Cost$ T | TokenScript$ r_x_1_elemental | TokenPower$ X\n"
                                "SVar:X:Count$xPaid\n"));
    EXPECT_TRUE(scriptSupported("A:AB$ Token | Cost$ T | TokenScript$ r_1_x_elemental | TokenToughness$ 3\n"));
}

// Inscription of Insight: the token's own ValidTgts$ player is the one whose hand the size counts.
TEST(ScriptSupportT8078, TokenSizeCountsItsOwnTargetedPlayer)
{
    EXPECT_TRUE(
        scriptSupported("A:SP$ Token | ValidTgts$ Player | TokenScript$ u_x_x_illusion | TokenOwner$ TargetedPlayer | "
                        "TokenPower$ Z | TokenToughness$ Z\nSVar:Z:TargetedPlayer$CardsInHand\n"));
}

// Kresh the Bloodbraided Avatar: the devoured creature's power, as it was.
TEST(ScriptSupportT8078, DevouredCreaturePowerSizesTheToken)
{
    EXPECT_TRUE(scriptSupported(
        "T:Mode$ Devoured | ValidDevoured$ Creature.YouCtrl | TriggerZones$ Command | Execute$ TrigToken\n"
        "SVar:TrigToken:DB$ Token | TokenScript$ g_x_x_ooze | TokenOwner$ You | TokenPower$ X | TokenToughness$ X\n"
        "SVar:X:TriggeredDevoured$CardPower\n"));
}

// Rootha, Mastering the Moment: the greatest mana value among the instants and sorceries cast this turn.
TEST(ScriptSupportT8078, GreatestCastManaValueSizesTheToken)
{
    EXPECT_TRUE(scriptSupported(
        "T:Mode$ Phase | Phase$ BeginCombat | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigToken | "
        "CheckSVar$ X\n"
        "SVar:TrigToken:DB$ Token | TokenScript$ ur_x_x_elemental | TokenOwner$ You | TokenPower$ Y | "
        "TokenToughness$ Y\n"
        "SVar:X:Count$ThisTurnCast_Instant.YouCtrl,Sorcery.YouCtrl\n"
        "SVar:Y:Count$ThisTurnCast_Instant.YouCtrl,Sorcery.YouCtrl$GreatestCardManaCost\n"));
}

// TokenBlocking names the trigger's attacker only: a target or an imprinted card stays manual, and so does a
// trigger with no attacker.
TEST(ScriptSupportT8078, TokenBlockingOtherFormsStayManual)
{
    EXPECT_FALSE(scriptSupported("A:SP$ Token | ValidTgts$ Creature.attackingYou | TokenScript$ g_1_1_saproling | "
                                 "TokenOwner$ You | TokenBlocking$ Targeted\n"));
    EXPECT_FALSE(scriptSupported("A:AB$ Token | Cost$ T | TokenScript$ g_1_1_saproling | TokenOwner$ You | "
                                 "TokenBlocking$ TriggeredAttacker\n"));
}

} // namespace
