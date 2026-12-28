/** @file t8_1046_changezone_attacking_defending_or_pw_test.cpp
 *  @brief t8-1046: ChangeZone Attacking$ naming the defending player or a planeswalker they control (Zara, Renegade
 * Recruiter + 2). Uses made-up scripts only.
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
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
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
    {"walker", "Name:Test Walker\nManaCost:2 U\nTypes:Planeswalker Test\nLoyalty:3\n"},
    // Attacking$ <player word> & <planeswalker selector>: enters attacking the defender or one of their walkers.
    {"zara", "Name:Test Zara\nManaCost:3 U R\nTypes:Creature Human Pirate\nPT:4/3\n"
             "T:Mode$ Attacks | ValidCard$ Card.Self | TriggerZones$ Battlefield | Execute$ TrigBorrow\n"
             "SVar:TrigBorrow:DB$ ChangeZone | ChangeNum$ 1 | DefinedPlayer$ TriggeredDefendingPlayer | Chooser$ You | "
             "ChangeType$ Creature | Origin$ Hand | Destination$ Battlefield | GainControl$ True | Tapped$ True | "
             "Attacking$ DefendingPlayer & Valid Planeswalker.ControlledBy DefendingPlayer | RememberChanged$ True | "
             "SubAbility$ DBDelayTrig\n"
             "SVar:DBDelayTrig:DB$ DelayedTrigger | Mode$ Phase | Phase$ End of Turn | ValidPlayer$ Player | "
             "RememberObjects$ RememberedLKI | Execute$ DBChange | StackDescription$ None | SubAbility$ DBCleanup\n"
             "SVar:DBChange:DB$ ChangeZone | Defined$ DelayTriggerRememberedLKI | Origin$ Battlefield | "
             "Destination$ Hand\n"
             "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 26; ++i) {
        deck.addCard("Test Bear", "main");
    }
    deck.addCard("Test Walker", "main");
    deck.addCard("Test Zara", "main");
    return deck.writeToString_Native().toStdString();
}

class T81046ChangezoneAttackingDefendingOrPwTest : public ::testing::Test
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

    static QString noticeText(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                return QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
            }
        }
        return {};
    }
};

class AttackingDefendingOrPwTest : public T81046ChangezoneAttackingDefendingOrPwTest
{
protected:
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

    static Server_Card *offerOf(Server_Player *player)
    {
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                return card;
            }
        }
        return nullptr;
    }

    static bool onTable(Server_Player *player, Server_Card *card)
    {
        return zone(player, ZoneNames::TABLE)->getCards().contains(card);
    }

    /// Zara (on the battlefield) attacks player 1; the trigger is on the stack afterwards.
    void declareZara(Server_Card *zara)
    {
        game->setActivePhase(5); // DECLARE_ATTACKERS
        Command_DeclareAttacker decl;
        decl.set_card_id(zara->getId());
        decl.set_defender_player_id(players[1]->getPlayerId());
        decl.set_defender_card_id(-1);
        decl.set_force(true);
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdDeclareAttacker(decl, rc, ges), Response::RespOk);
        Command_ConfirmCombat confirm;
        confirm.set_step(Command_ConfirmCombat::ATTACKERS);
        confirm.set_force(true);
        ResponseContainer rc2(0);
        GameEventStorage ges2;
        ASSERT_EQ(players[0]->cmdConfirmCombat(confirm, rc2, ges2), Response::RespOk);
        ASSERT_TRUE(game->getCombat().isActive());
    }

    Server_Player *activePlayer() const
    {
        return players[0];
    }

    /// Answers the pending prompt of @p ges with its first option and returns the events of the answer.
    Response::ResponseCode answerFirst(const GameEventStorage &ges, GameEventStorage &done);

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
};

Response::ResponseCode AttackingDefendingOrPwTest::answerFirst(const GameEventStorage &ges, GameEventStorage &done)
{
    const Event_PromptRequest req = requestOf(ges);
    Command_PromptResponse cmd;
    cmd.set_prompt_id(req.prompt().prompt_id());
    cmd.add_option(0);
    ResponseContainer rc(0);
    return activePlayer()->cmdPromptResponse(cmd, rc, done);
}

TEST_F(AttackingDefendingOrPwTest, TheBorrowedCreatureEntersTappedAttackingTheDefendingPlayerAndUndoes)
{
    startGame();
    Server_Card *zara = put(players[0], "Test Zara");
    ASSERT_NE(zara, nullptr);
    emptyHand(players[1]);
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::HAND);
    ASSERT_NE(bear, nullptr);
    declareZara(zara);
    Server_Card *offer = offerOf(players[0]);
    ASSERT_NE(offer, nullptr);

    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offer, ges), Response::RespOk);
    GameEventStorage picked;
    ASSERT_EQ(answerFirst(ges, picked), Response::RespOk); // "you may": take the bear
    ASSERT_TRUE(onTable(players[0], bear));
    EXPECT_TRUE(bear->getTapped());
    EXPECT_TRUE(bear->getAttacking());
    const CombatAttack *attack = game->getCombat().findAttack(players[0]->getPlayerId(), bear->getId());
    ASSERT_NE(attack, nullptr);
    EXPECT_EQ(attack->defenderPlayerId, players[1]->getPlayerId());
    EXPECT_EQ(attack->defenderCardId, -1);
    EXPECT_TRUE(attack->enteredAttacking);

    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_TRUE(zone(players[1], ZoneNames::HAND)->getCards().contains(bear));
    EXPECT_FALSE(bear->getAttacking());
    EXPECT_FALSE(bear->getTapped());
    EXPECT_EQ(game->getCombat().findAttack(players[0]->getPlayerId(), bear->getId()), nullptr);
}

TEST_F(AttackingDefendingOrPwTest, ADefendersPlaneswalkerIsOfferedAndChosen)
{
    startGame();
    Server_Card *zara = put(players[0], "Test Zara");
    Server_Card *walker = put(players[1], "Test Walker");
    ASSERT_NE(zara, nullptr);
    ASSERT_NE(walker, nullptr);
    emptyHand(players[1]);
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::HAND);
    ASSERT_NE(bear, nullptr);
    declareZara(zara);
    Server_Card *offer = offerOf(players[0]);
    ASSERT_NE(offer, nullptr);

    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offer, ges), Response::RespOk);
    GameEventStorage picked;
    ASSERT_EQ(answerFirst(ges, picked), Response::RespOk); // "you may": take the bear
    const Event_PromptRequest req = requestOf(picked);
    ASSERT_NE(req.prompt().prompt_id(), 0u) << "the player or the walker: the controller chooses";
    ASSERT_EQ(req.prompt().options_size(), 2);

    Command_PromptResponse cmd;
    cmd.set_prompt_id(req.prompt().prompt_id());
    cmd.add_option(1);
    ResponseContainer rc(0);
    GameEventStorage done;
    ASSERT_EQ(players[0]->cmdPromptResponse(cmd, rc, done), Response::RespOk);
    ASSERT_TRUE(onTable(players[0], bear));
    const CombatAttack *attack = game->getCombat().findAttack(players[0]->getPlayerId(), bear->getId());
    ASSERT_NE(attack, nullptr);
    EXPECT_EQ(attack->defenderPlayerId, players[1]->getPlayerId());
    EXPECT_EQ(attack->defenderCardId, walker->getId());

    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_TRUE(zone(players[1], ZoneNames::HAND)->getCards().contains(bear));
    EXPECT_EQ(game->getCombat().findAttack(players[0]->getPlayerId(), bear->getId()), nullptr);
}

// #4350 / #4367: a phased-out permanent does not exist, so it cannot be attacked.
TEST_F(AttackingDefendingOrPwTest, APhasedOutPlaneswalkerCannotBeDeclaredAsAttacked)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *walker = put(players[1], "Test Walker");
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(walker, nullptr);
    game->setActivePhase(5); // DECLARE_ATTACKERS
    Command_DeclareAttacker decl;
    decl.set_card_id(bear->getId());
    decl.set_defender_player_id(players[1]->getPlayerId());
    decl.set_defender_card_id(walker->getId());
    decl.set_force(true);
    walker->setPhasedOut(true);
    ResponseContainer rc(0);
    GameEventStorage refused;
    EXPECT_NE(players[0]->cmdDeclareAttacker(decl, rc, refused), Response::RespOk);
    EXPECT_EQ(game->getCombat().findAttack(players[0]->getPlayerId(), bear->getId()), nullptr);

    // Phasing back in makes the same declaration legal: the refusal was the existence gate.
    walker->setPhasedOut(false);
    ResponseContainer rc2(0);
    GameEventStorage allowed;
    ASSERT_EQ(players[0]->cmdDeclareAttacker(decl, rc2, allowed), Response::RespOk);
    const CombatAttack *attack = game->getCombat().findAttack(players[0]->getPlayerId(), bear->getId());
    ASSERT_NE(attack, nullptr);
    EXPECT_EQ(attack->defenderCardId, walker->getId());
}

// #4350 / #4367: a phased-out planeswalker is not offered as the defender-or-planeswalker choice (Zara).
TEST_F(AttackingDefendingOrPwTest, APhasedOutPlaneswalkerIsNotOfferedForEntersAttacking)
{
    startGame();
    Server_Card *zara = put(players[0], "Test Zara");
    Server_Card *walker = put(players[1], "Test Walker");
    ASSERT_NE(zara, nullptr);
    ASSERT_NE(walker, nullptr);
    walker->setPhasedOut(true);
    emptyHand(players[1]);
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::HAND);
    ASSERT_NE(bear, nullptr);
    declareZara(zara);
    Server_Card *offer = offerOf(players[0]);
    ASSERT_NE(offer, nullptr);

    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offer, ges), Response::RespOk);
    GameEventStorage picked;
    ASSERT_EQ(answerFirst(ges, picked), Response::RespOk); // "you may": take the bear
    EXPECT_EQ(requestOf(picked).prompt().prompt_id(), 0u) << "no planeswalker option is offered";
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    ASSERT_TRUE(onTable(players[0], bear));
    EXPECT_TRUE(bear->getAttacking());
    const CombatAttack *attack = game->getCombat().findAttack(players[0]->getPlayerId(), bear->getId());
    ASSERT_NE(attack, nullptr);
    EXPECT_EQ(attack->defenderPlayerId, players[1]->getPlayerId());
    EXPECT_EQ(attack->defenderCardId, -1);
}

TEST_F(AttackingDefendingOrPwTest, TheBorrowedCreatureReturnsToItsOwnersHandAtTheEndStep)
{
    startGame();
    Server_Card *zara = put(players[0], "Test Zara");
    ASSERT_NE(zara, nullptr);
    emptyHand(players[1]);
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::HAND);
    ASSERT_NE(bear, nullptr);
    declareZara(zara);
    Server_Card *offer = offerOf(players[0]);
    ASSERT_NE(offer, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offer, ges), Response::RespOk);
    GameEventStorage picked;
    ASSERT_EQ(answerFirst(ges, picked), Response::RespOk);
    ASSERT_TRUE(onTable(players[0], bear));

    game->setActivePhase(10); // the end step
    Server_Card *ret = offerOf(players[0]);
    ASSERT_NE(ret, nullptr) << "the delayed return is offered at the end step";
    GameEventStorage back;
    ASSERT_EQ(resolve(players[0], ret, back), Response::RespOk);
    EXPECT_TRUE(zone(players[1], ZoneNames::HAND)->getCards().contains(bear)) << "back to its owner's hand";
    EXPECT_FALSE(onTable(players[0], bear));
}

TEST(AttackingDefendingOrPwSupport, RefusedWithoutATriggerDefendingPlayer)
{
    rules::TriggerScope scope;
    scope.hasTriggeredDefendingPlayer = false;
    const auto reasons = rules::checkAbilityLink(
        rules::ScriptAbility::parse(QStringLiteral(
            "DB$ ChangeZone | DefinedPlayer$ TriggeredDefendingPlayer | Chooser$ You | ChangeType$ Creature | "
            "Origin$ Hand | Destination$ Battlefield | GainControl$ True | Tapped$ True | "
            "Attacking$ DefendingPlayer & Valid Planeswalker.ControlledBy DefendingPlayer")),
        false, nullptr, scope);
    EXPECT_TRUE(reasons.contains(QStringLiteral("param:ChangeZone.Attacking")));
}

TEST(AttackingDefendingOrPwSupport, OnlyTheDefendingPlayerOrPlaneswalkerFormOnTheHandPickIsRead)
{
    const QString kAttacking = QStringLiteral("param:ChangeZone.Attacking");
    auto reasons = [](const char *line) {
        rules::TriggerScope scope;
        scope.hasTriggeredDefendingPlayer = true;
        return rules::checkAbilityLink(rules::ScriptAbility::parse(QString::fromLatin1(line)), false, nullptr, scope);
    };
    const QString head = QStringLiteral("DB$ ChangeZone | DefinedPlayer$ TriggeredDefendingPlayer | Chooser$ You | "
                                        "ChangeType$ Creature | Origin$ Hand | GainControl$ True | Tapped$ True | ");
    const QString form = QStringLiteral("Attacking$ DefendingPlayer & Valid Planeswalker.ControlledBy DefendingPlayer");
    EXPECT_FALSE(reasons((head + "Destination$ Battlefield | " + form).toLatin1()).contains(kAttacking));
    EXPECT_TRUE(reasons((head + "Destination$ Hand | " + form).toLatin1()).contains(kAttacking));
    EXPECT_TRUE(reasons((head + "Destination$ Battlefield | Attacking$ DefendingPlayer & Valid Battle").toLatin1())
                    .contains(kAttacking));
    EXPECT_TRUE(reasons((head + "Destination$ Battlefield | Attacking$ Nonsense").toLatin1()).contains(kAttacking));
}

} // namespace
