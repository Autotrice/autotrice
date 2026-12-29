/** @file redo_token_ids_test.cpp
 *  @brief #4500: undoing a resolve that created tokens hands their ids back so the redo makes the same objects, the
 *         same token ids and the same combat records. Synthetic scripts cover Token, TokenBlocking and CopyPermanent
 *         links; with FORGE_CARDSFOLDER set, the real Hero of Bladehold and Brimaz scripts are checked too.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_card_effects.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <QList>
#include <QProcessEnvironment>
#include <QSet>
#include <QString>
#include <QStringList>
#include <algorithm>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_declare_blocker.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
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

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    // Hero of Bladehold's shape: attack trigger makes two tapped attacking Soldier tokens.
    {"hero", "Name:Test Hero\nManaCost:2 W W\nTypes:Creature Human Knight\nPT:3/4\n"
             "T:Mode$ Attacks | ValidCard$ Card.Self | Execute$ TrigToken | TriggerZones$ Battlefield\n"
             "SVar:TrigToken:DB$ Token | TokenAmount$ 2 | TokenScript$ w_1_1_soldier | TokenOwner$ You | "
             "TokenTapped$ True | TokenAttacking$ True\n"},
    // Brimaz's block trigger: the blocker makes a token blocking the attacker.
    {"brimaz", "Name:Test Brimaz\nManaCost:1 W W\nTypes:Creature Cat\nPT:3/4\n"
               "T:Mode$ AttackerBlocked | ValidCard$ Creature | ValidBlocker$ Card.Self | Execute$ TrigTokenBlocking\n"
               "SVar:TrigTokenBlocking:DB$ Token | TokenScript$ w_1_1_cat | TokenOwner$ You | "
               "TokenBlocking$ TriggeredAttacker\n"},
    // Sauron's shape: a CopyPermanent link makes a tapped attacking token copy.
    {"copycat", "Name:Test Copycat\nManaCost:2 U\nTypes:Creature Shapeshifter\nPT:2/2\n"
                "T:Mode$ Attacks | ValidCard$ Card.Self | Execute$ TrigCopy | TriggerZones$ Battlefield\n"
                "SVar:TrigCopy:DB$ CopyPermanent | Defined$ TriggeredAttackerLKICopy | TokenTapped$ True | "
                "TokenAttacking$ True\n"},
    // An entering spell's shape: resolving it offers a trigger that makes a Soldier token.
    {"watcher", "Name:Test Watcher\nManaCost:1 G\nTypes:Creature Elf\nPT:1/1\n"
                "T:Mode$ Drawn | ValidCard$ Card.YouCtrl | TriggerZones$ Battlefield | Execute$ TrigToken\n"
                "SVar:TrigToken:DB$ Token | TokenScript$ w_1_1_soldier | TokenOwner$ You\n"},
    {"insight", "Name:Test Insight\nManaCost:1 U\nTypes:Instant\nA:SP$ Draw | NumCards$ 1\n"},
};

QString realScript(const QString &file)
{
    const QString folder = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    QFile f(folder + "/" + file);
    return !folder.isEmpty() && f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
}

std::string makeDeck(const QStringList &cards)
{
    DeckList deck;
    for (const QString &card : cards) {
        deck.addCard(card, "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

constexpr int kDeclareAttackers = 5;
constexpr int kDeclareBlockers = 6;

class RedoTokenIdsTest : public ::testing::Test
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
        server.library.addTokenScript("w_1_1_soldier", "Name:Soldier Token\nManaCost:no cost\nColors:white\n"
                                                        "Types:Creature Soldier\nPT:1/1\nOracle:\n");
        server.library.addTokenScript("w_1_1_cat", "Name:Cat Token\nManaCost:no cost\nColors:white\n"
                                                    "Types:Creature Cat\nPT:1/1\nOracle:\n");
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

    void loadForgeCard(const char *file)
    {
        const QString text = realScript(QString::fromLatin1(file));
        if (!text.isEmpty()) {
            server.library.addScript(QString::fromLatin1(file), text);
        }
    }

    void loadForgeToken(const char *key)
    {
        const QString text = realScript(QStringLiteral("../tokenscripts/%1.txt").arg(QString::fromLatin1(key)));
        if (!text.isEmpty()) {
            server.library.addTokenScript(QString::fromLatin1(key), text);
        }
    }

    bool forgeAvailable() const
    {
        return !realScript(QStringLiteral("h/hero_of_bladehold.txt")).isEmpty();
    }

    void startGame(const QStringList &cards)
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
        for (auto *ui : uis) {
            game->addPlayer(ui, rc, GameRoleInfo{}, false);
        }
        const auto all = game->getPlayers();
        for (int i = 0; i < 3; ++i) {
            players[i] = qobject_cast<Server_Player *>(all.value(i));
            ASSERT_NE(players[i], nullptr);
            Command_DeckSelect cmd;
            cmd.set_deck(makeDeck(cards));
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

    static Server_Card *put(Server_Player *player, const QString &name, const char *to = ZoneNames::TABLE)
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
                EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0),
                          Response::RespOk);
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

    static Server_Card *findIn(Server_Player *player, const char *zoneName, const QString &name)
    {
        for (Server_Card *card : zone(player, zoneName)->getCards()) {
            if (card->getName() == name) {
                return card;
            }
        }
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

    Response::ResponseCode resolveCmd(Server_Player *player, Server_Card *card)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card->getId());
        GameEventStorage ges;
        ResponseContainer commandRc(0);
        const Response::ResponseCode response = player->processGameCommand(command, commandRc, ges);
        ges.sendToGame(game);
        return response;
    }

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

    Response::ResponseCode confirm(Server_Player *player, bool blockers)
    {
        Command_ConfirmCombat cmd;
        cmd.set_step(blockers ? Command_ConfirmCombat::BLOCKERS : Command_ConfirmCombat::ATTACKERS);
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

    /// Ids of the tokens the last resolve's CreateTokens steps made, in the order they were created.
    QList<int> createdTokenIds() const
    {
        QList<int> ids;
        for (const ResolveUndoStep &step : game->lastResolveRecord().steps) {
            if (step.kind == ResolveUndoStep::CreateTokens) {
                ids.append(step.createdTokenIds);
            }
        }
        return ids;
    }

    /// Every attacker on the current combat, sorted for order-independent comparison.
    QList<int> attackIds() const
    {
        QList<int> ids;
        for (const CombatAttack &attack : game->getCombat().getAttacks()) {
            ids.append(attack.attackerCardId);
        }
        std::sort(ids.begin(), ids.end());
        return ids;
    }

    QList<int> tableIds(Server_Player *player) const
    {
        QList<int> ids;
        for (const Server_Card *card : zone(player, ZoneNames::TABLE)->getCards()) {
            ids.append(card->getId());
        }
        std::sort(ids.begin(), ids.end());
        return ids;
    }
};

// Hero of Bladehold's shape: attack, resolve the attack trigger making two attacking Soldier tokens, undo that
// resolve and redo it. The tokens get the same ids and combat.attack names the same attackers as the first run.
TEST_F(RedoTokenIdsTest, AttackTriggerTokensKeepIdsAndAttacksOnRedo)
{
    startGame({"Test Hero"});
    Server_Card *hero = put(players[0], "Test Hero");
    ASSERT_NE(hero, nullptr);
    game->setActivePhase(kDeclareAttackers);
    ASSERT_EQ(declare(players[0], hero, players[1]->getPlayerId()), Response::RespOk);
    ASSERT_EQ(confirm(players[0], false), Response::RespOk);
    const QList<Server_Card *> offered = offers(players[0]);
    ASSERT_EQ(offered.size(), 1);

    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offered.first(), ges), Response::RespOk);
    ges.sendToGame(game);
    const QList<int> firstTokenIds = createdTokenIds();
    ASSERT_EQ(firstTokenIds.size(), 2);
    const QList<int> firstAttacks = attackIds();
    ASSERT_EQ(firstAttacks.size(), 3) << "the Hero and its two Soldier tokens";
    const QList<int> firstTable = tableIds(players[0]);
    for (int id : firstTokenIds) {
        ASSERT_NE(zone(players[0], ZoneNames::TABLE)->getCard(id), nullptr);
    }

    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    undoGes.sendToGame(game);
    for (int id : firstTokenIds) {
        EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCard(id), nullptr);
    }
    ASSERT_EQ(offers(players[0]).size(), 1) << "the undo puts the trigger offer back";

    GameEventStorage redoGes;
    ASSERT_EQ(resolve(players[0], offers(players[0]).first(), redoGes), Response::RespOk);
    redoGes.sendToGame(game);
    EXPECT_EQ(createdTokenIds(), firstTokenIds) << "the redone resolve makes its tokens in the same order, with ids";
    EXPECT_EQ(attackIds(), firstAttacks) << "combat.attack names the same attackers as the first run";
    EXPECT_EQ(tableIds(players[0]), firstTable);
}

// Brimaz's block trigger: the token enters blocking the attacker, then its resolve is undone and redone.
TEST_F(RedoTokenIdsTest, TokenBlockingAttackRecordsKeepIdsOnRedo)
{
    startGame({"Test Brimaz"});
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
    QList<int> firstTokenIds;
    CombatAttack firstBlock;
    {
        ASSERT_EQ(resolve(players[1], offered.first(), ges), Response::RespOk);
        ges.sendToGame(game);
        firstTokenIds = createdTokenIds();
        ASSERT_EQ(firstTokenIds.size(), 1);
        const CombatAttack *found =
            game->getCombat().findBlockedAttack(players[1]->getPlayerId(), firstTokenIds.first());
        ASSERT_NE(found, nullptr);
        firstBlock = *found;
        EXPECT_EQ(firstBlock.attackerCardId, bear->getId());
    }

    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[1], undoGes), Response::RespOk);
    undoGes.sendToGame(game);
    for (int id : firstTokenIds) {
        EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCard(id), nullptr);
    }
    ASSERT_EQ(offers(players[1]).size(), 1);

    GameEventStorage redoGes;
    ASSERT_EQ(resolve(players[1], offers(players[1]).first(), redoGes), Response::RespOk);
    redoGes.sendToGame(game);
    const QList<int> secondTokenIds = createdTokenIds();
    ASSERT_EQ(secondTokenIds.size(), 1);
    const CombatAttack *found =
        game->getCombat().findBlockedAttack(players[1]->getPlayerId(), secondTokenIds.first());
    ASSERT_NE(found, nullptr);
    const CombatAttack secondBlock = *found;
    EXPECT_EQ(secondTokenIds, firstTokenIds) << "the blocking token gets its old id back";
    EXPECT_EQ(secondBlock.attackerCardId, bear->getId());
    EXPECT_EQ(secondBlock.blockers.size(), firstBlock.blockers.size());
}

// Sauron's CopyPermanent shape: attack, the trigger makes an attacking token copy, undo and redo it.
TEST_F(RedoTokenIdsTest, CopyPermanentTokenKeepsIdsAndAttackOnRedo)
{
    startGame({"Test Copycat"});
    Server_Card *copycat = put(players[0], "Test Copycat");
    ASSERT_NE(copycat, nullptr);
    game->setActivePhase(kDeclareAttackers);
    ASSERT_EQ(declare(players[0], copycat, players[1]->getPlayerId()), Response::RespOk);
    ASSERT_EQ(confirm(players[0], false), Response::RespOk);
    const QList<Server_Card *> offered = offers(players[0]);
    ASSERT_EQ(offered.size(), 1);

    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offered.first(), ges), Response::RespOk);
    ges.sendToGame(game);
    const QList<int> firstTokenIds = createdTokenIds();
    ASSERT_EQ(firstTokenIds.size(), 1);
    const QList<int> firstAttacks = attackIds();
    ASSERT_EQ(firstAttacks.size(), 2) << "the original and its token copy";
    const QList<int> firstTable = tableIds(players[0]);

    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    undoGes.sendToGame(game);
    for (int id : firstTokenIds) {
        EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCard(id), nullptr);
    }
    ASSERT_EQ(offers(players[0]).size(), 1);

    GameEventStorage redoGes;
    ASSERT_EQ(resolve(players[0], offers(players[0]).first(), redoGes), Response::RespOk);
    redoGes.sendToGame(game);
    EXPECT_EQ(createdTokenIds(), firstTokenIds) << "the copy token gets the same id back";
    EXPECT_EQ(attackIds(), firstAttacks);
    EXPECT_EQ(tableIds(players[0]), firstTable);
    EXPECT_NE(zone(players[0], ZoneNames::TABLE)->getCard(firstTokenIds.first()), nullptr);
}

// The shared token id queue: released ids come back in creation order; a taken id is refused (the token gets a new
// id) and does not shift the later tokens onto each other's ids.
TEST_F(RedoTokenIdsTest, ReleasedTokenIdsAreUsedInOrderAndSkipTaken)
{
    startGame({"Test Bear"});
    Server_CardZone *table = zone(players[0], ZoneNames::TABLE);
    Server_Card *bear = put(players[0], "Test Bear");
    ASSERT_NE(bear, nullptr);
    const int takenId = bear->getId();
    const int reserve1 = players[0]->newCardId();
    const int reserve2 = players[0]->newCardId();
    players[0]->releaseTokenIdsInCreationOrder({takenId, reserve1, reserve2});

    GameEventStorage ges;
    Server_Card *first = players[0]->createTokenCard(table, {"Test Bear", QString()}, 0, 0, QString(), true, ges);
    Server_Card *second = players[0]->createTokenCard(table, {"Test Bear", QString()}, 1, 0, QString(), true, ges);
    Server_Card *third = players[0]->createTokenCard(table, {"Test Bear", QString()}, 2, 0, QString(), true, ges);
    ASSERT_TRUE(first && second && third);
    EXPECT_NE(first->getId(), takenId) << "a taken id is refused";
    EXPECT_GT(first->getId(), reserve2) << "the token whose id was taken gets a fresh id";
    EXPECT_EQ(second->getId(), reserve1) << "the next token still gets its own old id";
    EXPECT_EQ(third->getId(), reserve2);
}

// Two undone resolves redone in order: the first resolve's trigger offer keeps its id and then its Soldier token
// keeps its id (the same shape as an enters trigger offer followed by its token).
TEST_F(RedoTokenIdsTest, TwoUndoneResolvesRestoreOfferThenTokenIdsInOrder)
{
    startGame({"Test Watcher", "Test Insight"});
    ASSERT_NE(put(players[0], "Test Watcher"), nullptr);
    Server_Card *spell = put(players[0], "Test Insight", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    const int firstTriggerId = offers(players[0]).first()->getId();
    Server_Card *firstTrigger = offers(players[0]).first();

    ASSERT_EQ(resolveCmd(players[0], firstTrigger), Response::RespOk);
    const QList<int> firstTokenIds = createdTokenIds();
    ASSERT_EQ(firstTokenIds.size(), 1);

    // Undo the trigger resolve: the trigger offer comes back and the token's id waits for the redo.
    GameEventStorage undoTriggerGes;
    ASSERT_EQ(undoResolve(players[0], undoTriggerGes), Response::RespOk);
    undoTriggerGes.sendToGame(game);
    ASSERT_EQ(offers(players[0]).size(), 1);
    EXPECT_EQ(offers(players[0]).first()->getId(), firstTriggerId);
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCard(firstTokenIds.first()), nullptr);

    // Undo the first resolve: its offer's id goes in front of the token's id, because this redo comes first.
    GameEventStorage undoFirstGes;
    ASSERT_EQ(undoResolve(players[0], undoFirstGes), Response::RespOk);
    undoFirstGes.sendToGame(game);
    EXPECT_TRUE(offers(players[0]).isEmpty());
    Server_Card *returnedSpell = nullptr;
    for (Server_Card *c : zone(players[0], ZoneNames::STACK)->getCards()) {
        if (c->getName() == "Test Insight") {
            returnedSpell = c;
        }
    }
    ASSERT_NE(returnedSpell, nullptr);

    // Redo the first resolve: the trigger offer gets its old id, not the Soldier's id.
    ASSERT_EQ(resolveCmd(players[0], returnedSpell), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    EXPECT_EQ(offers(players[0]).first()->getId(), firstTriggerId);
    Server_Card *redoneTrigger = offers(players[0]).first();

    // Redo the trigger resolve: the Soldier token gets its old id.
    ASSERT_EQ(resolveCmd(players[0], redoneTrigger), Response::RespOk);
    EXPECT_EQ(createdTokenIds(), firstTokenIds);
}

// Tokens released by a CreateTokens undo go in front of ids an offered token released first, so the redo makes the
// resolve's tokens before its offers.
TEST_F(RedoTokenIdsTest, TokenIdsReleasedByStepsComeBeforeOfferIds)
{
    startGame({"Test Bear"});
    Server_CardZone *table = zone(players[0], ZoneNames::TABLE);
    const int tokenA = players[0]->newCardId();
    const int tokenB = players[0]->newCardId();
    const int offer = players[0]->newCardId();
    players[0]->releaseTokenId(offer);
    players[0]->releaseTokenIdsInCreationOrder({tokenA, tokenB});

    GameEventStorage ges;
    Server_Card *first = players[0]->createTokenCard(table, {"Test Bear", QString()}, 0, 0, QString(), true, ges);
    Server_Card *second = players[0]->createTokenCard(table, {"Test Bear", QString()}, 1, 0, QString(), true, ges);
    Server_Card *third = players[0]->createTokenCard(table, {"Test Bear", QString()}, 2, 0, QString(), true, ges);
    ASSERT_TRUE(first && second && third);
    EXPECT_EQ(first->getId(), tokenA);
    EXPECT_EQ(second->getId(), tokenB);
    EXPECT_EQ(third->getId(), offer);
}

// The real Hero of Bladehold script: attack, undo the trigger resolve, redo; token ids and attackers match.
TEST_F(RedoTokenIdsTest, ForgeHeroOfBladeholdKeepsTokenIdsAndAttacksOnRedo)
{
    if (!forgeAvailable()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    loadForgeCard("h/hero_of_bladehold.txt");
    loadForgeToken("w_1_1_soldier");
    startGame({"Hero of Bladehold"});
    Server_Card *hero = put(players[0], "Hero of Bladehold");
    ASSERT_NE(hero, nullptr);
    game->setActivePhase(kDeclareAttackers);
    ASSERT_EQ(declare(players[0], hero, players[1]->getPlayerId()), Response::RespOk);
    ASSERT_EQ(confirm(players[0], false), Response::RespOk);
    const QList<Server_Card *> offered = offers(players[0]);
    ASSERT_FALSE(offered.isEmpty()) << "Hero of Bladehold's attack trigger (and Battle cry) are offered";

    auto resolveUntilTokens = [&]() -> QList<int> {
        for (int guard = 0; guard < 4 && !offers(players[0]).isEmpty(); ++guard) {
            GameEventStorage resolveGes;
            EXPECT_EQ(resolve(players[0], offers(players[0]).first(), resolveGes), Response::RespOk);
            resolveGes.sendToGame(game);
            const QList<int> ids = createdTokenIds();
            if (!ids.isEmpty()) {
                return ids;
            }
        }
        return {};
    };
    const QList<int> firstTokenIds = resolveUntilTokens();
    ASSERT_EQ(firstTokenIds.size(), 2);
    const QList<int> firstAttacks = attackIds();
    ASSERT_EQ(firstAttacks.size(), 3);
    const QList<int> firstTable = tableIds(players[0]);

    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    undoGes.sendToGame(game);
    ASSERT_FALSE(offers(players[0]).isEmpty()) << "the token trigger offer is back";

    const QList<int> secondTokenIds = resolveUntilTokens();
    EXPECT_EQ(secondTokenIds, firstTokenIds);
    EXPECT_EQ(attackIds(), firstAttacks);
    EXPECT_EQ(tableIds(players[0]), firstTable);
}

// The real Brimaz, King of Oreskos script: block trigger token keeps its id and block record across undo/redo.
TEST_F(RedoTokenIdsTest, ForgeBrimazBlockTokenKeepsIdsAndBlockOnRedo)
{
    if (!forgeAvailable()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    loadForgeCard("b/brimaz_king_of_oreskos.txt");
    loadForgeToken("w_1_1_cat_soldier_vigilance");
    startGame({"Brimaz, King of Oreskos"});
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *brimaz = put(players[1], "Brimaz, King of Oreskos");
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
    const QList<int> firstTokenIds = createdTokenIds();
    ASSERT_EQ(firstTokenIds.size(), 1);
    const CombatAttack *found =
        game->getCombat().findBlockedAttack(players[1]->getPlayerId(), firstTokenIds.first());
    ASSERT_NE(found, nullptr);
    const CombatAttack firstBlock = *found;

    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[1], undoGes), Response::RespOk);
    undoGes.sendToGame(game);
    ASSERT_EQ(offers(players[1]).size(), 1);

    GameEventStorage redoGes;
    ASSERT_EQ(resolve(players[1], offers(players[1]).first(), redoGes), Response::RespOk);
    redoGes.sendToGame(game);
    EXPECT_EQ(createdTokenIds(), firstTokenIds);
    const CombatAttack *secondFound =
        game->getCombat().findBlockedAttack(players[1]->getPlayerId(), firstTokenIds.first());
    ASSERT_NE(secondFound, nullptr);
    const CombatAttack secondBlock = *secondFound;
    EXPECT_EQ(secondBlock.attackerCardId, firstBlock.attackerCardId);
    EXPECT_EQ(secondBlock.blockers.size(), firstBlock.blockers.size());
}

} // namespace
