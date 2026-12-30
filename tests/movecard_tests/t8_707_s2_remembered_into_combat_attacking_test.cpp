/** @file t8_707_s2_remembered_into_combat_attacking_test.cpp
 *  @brief `MakeCard | RememberMade$ True` then `ChangeCombatants | Defined$ Remembered | Attacking$ True`: the made
 * card enters the battlefield attacking the player its controller picks (CR 508.4), and undo takes it back out of
 *         combat. Every other use of the made card stays refused. Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
#include "game/server_counter.h"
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
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_create_counter.pb.h>
#include <libcockatrice/protocol/pb/command_deal_combat_damage.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_draw_cards.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/unless_spec.h>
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
    void sendProtocolItem(const GameEventContainer &c) override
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
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"spirit", "Name:Test Spirit\nManaCost:1 R\nTypes:Creature Spirit\nPT:1/1\n"},
    // Stormforged Armor's shape, made up: when this attacks, a card is conjured tapped and attacking.
    {"raider", "Name:Test Raider\nManaCost:2 R\nTypes:Creature Goblin\nPT:2/2\n"
               "T:Mode$ Attacks | ValidCard$ Card.Self | TriggerZones$ Battlefield | Execute$ TrigConjure\n"
               "SVar:TrigConjure:DB$ MakeCard | Conjure$ True | Name$ Test Spirit | Zone$ Battlefield | Tapped$ True | "
               "RememberMade$ True | SubAbility$ DBSetAttacking\n"
               "SVar:DBSetAttacking:DB$ ChangeCombatants | Defined$ Remembered | ConditionDefined$ Remembered | "
               "ConditionPresent$ Card.YouCtrl | Attacking$ True | SubAbility$ DBCleanup\n"
               "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"},
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Test Raider", "main");
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

QStringList reasonsOf(const QString &text)
{
    const rules::FaceSupport support = rules::checkSupport(rules::CardScript::parse(text).faces[0]);
    QStringList reasons = support.vetoReasons;
    for (const rules::AbilitySupport &ability : support.abilities) {
        reasons += ability.reasons;
    }
    return reasons;
}

class RememberedIntoCombatTest : public ::testing::Test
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

    int lifeOf(Server_Player *player) const
    {
        return player->getCounters().value(0)->getCount();
    }

    /// Gives @p player one mana of each type in @p types (WUBRGC letters) and returns their counter ids.
    QList<int> giveMana(Server_Player *player, const QString &types)
    {
        QList<int> ids;
        for (const QChar type : types) {
            const int id = ManaTapper::counterIdFor(player, type);
            EXPECT_GE(id, 0);
            if (id >= 0) {
                EXPECT_TRUE(player->getCounters().value(id)->setCount(1));
                ids.append(id);
            }
        }
        return ids;
    }

    int manaOf(Server_Player *player, QChar type) const
    {
        const int id = ManaTapper::counterIdFor(player, type);
        return id < 0 ? 0 : player->getCounters().value(id)->getCount();
    }

    int count(Server_Player *p, const char *zoneName, const QString &name) const
    {
        int n = 0;
        for (const Server_Card *c : zone(p, zoneName)->getCards()) {
            n += c->getName() == name ? 1 : 0;
        }
        return n;
    }

    /// A card from the library or hand to @p to, outside any command (so nothing triggers off it).
    Server_Card *place(Server_Player *p, const QString &name, const char *to)
    {
        return put(p, name, to);
    }

    Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        ResponseContainer rc(0);
        GameEventStorage ges;
        const Response::ResponseCode code = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return code;
    }

    Response::ResponseCode drawCmd(Server_Player *player, int number)
    {
        GameCommand command;
        command.MutableExtension(Command_DrawCards::ext)->set_number(number);
        return send(player, command);
    }

    Response::ResponseCode moveCmd(Server_Player *player, Server_Card *card, const char *from, const char *to)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(from);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(to);
        cmd->set_x(0);
        cmd->set_y(0);
        return send(player, command);
    }

    Response::ResponseCode resolveCmd(Server_Player *player, Server_Card *card)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card->getId());
        return send(player, command);
    }

    Response::ResponseCode answer(const QList<int> &picks)
    {
        const PendingResolve *pending = game->getPendingResolve();
        Command_PromptResponse response;
        response.set_prompt_id(pending->promptId);
        for (int pick : picks) {
            response.add_option(pick);
        }
        auto *responder = qobject_cast<Server_Player *>(game->getPlayers().value(pending->responderId));
        GameEventStorage ges;
        ResponseContainer rc2(0);
        const Response::ResponseCode code = responder->cmdPromptResponse(response, rc2, ges);
        ges.sendToGame(game);
        return code;
    }

    /// Answers a number prompt (PickAmounts) with @p amount for its one option.
    Response::ResponseCode answerAmount(int amount)
    {
        const PendingResolve *pending = game->getPendingResolve();
        Command_PromptResponse response;
        response.set_prompt_id(pending->promptId);
        response.add_amount(amount);
        auto *responder = qobject_cast<Server_Player *>(game->getPlayers().value(pending->responderId));
        GameEventStorage ges;
        ResponseContainer rc2(0);
        const Response::ResponseCode code = responder->cmdPromptResponse(response, rc2, ges);
        ges.sendToGame(game);
        return code;
    }

    /// Answers every question left with the first option (the picks of a cost paid through its own effect link).
    void finish()
    {
        for (int guard = 0; guard < 6 && game->getPendingResolve() != nullptr; ++guard) {
            ASSERT_EQ(answer({0}), Response::RespOk);
        }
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

    void undoOne()
    {
        Command_UndoResolve undo;
        GameEventStorage ges;
        ResponseContainer rc2(0);
        EXPECT_EQ(players[0]->cmdUndoResolve(undo, rc2, ges), Response::RespOk);
    }

    static constexpr int kDeclareAttackers = 5;
    static constexpr int kDeclareBlockers = 6;

    Server_Card *tokenOnTable() const
    {
        for (Server_Card *each : zone(players[0], ZoneNames::TABLE)->getCards()) {
            if (each->getName() == QLatin1String("Goblin")) {
                return each;
            }
        }
        return nullptr;
    }

    Server_Card *onTable(Server_Player *player, const QString &name) const
    {
        for (Server_Card *each : zone(player, ZoneNames::TABLE)->getCards()) {
            if (each->getName() == name) {
                return each;
            }
        }
        return nullptr;
    }

    /// Declares @p attacker an attacker against player 1 and confirms the attackers; returns the response.
    Response::ResponseCode declare(Server_Card *attacker)
    {
        game->setActivePhase(5);
        ResponseContainer rc(0);
        Command_DeclareAttacker cmd;
        cmd.set_card_id(attacker->getId());
        cmd.set_defender_player_id(1);
        cmd.set_defender_card_id(-1);
        GameEventStorage ges;
        EXPECT_EQ(players[0]->cmdDeclareAttacker(cmd, rc, ges), Response::RespOk);
        Command_ConfirmCombat confirm;
        confirm.set_step(Command_ConfirmCombat::ATTACKERS);
        GameEventStorage g1;
        const Response::ResponseCode code = players[0]->cmdConfirmCombat(confirm, rc, g1);
        g1.sendToGame(game);
        return code;
    }
};

} // namespace

TEST_F(RememberedIntoCombatTest, ParserAcceptsOnlyTheMadeCardChainThatEndsInACleanup)
{
    const QString head = QStringLiteral("Name:Test\nTypes:Creature Goblin\nPT:1/1\n"
                                        "T:Mode$ Attacks | ValidCard$ Card.Self | TriggerZones$ Battlefield | "
                                        "Execute$ TrigConjure\n");
    const QString make = QStringLiteral("SVar:TrigConjure:DB$ MakeCard | Conjure$ True | Name$ Test Spirit | "
                                        "Zone$ Battlefield | Tapped$ True | RememberMade$ True | "
                                        "SubAbility$ DBSetAttacking\n");
    const QString set = QStringLiteral("SVar:DBSetAttacking:DB$ ChangeCombatants | Defined$ Remembered | "
                                       "ConditionDefined$ Remembered | ConditionPresent$ Card.YouCtrl | "
                                       "Attacking$ True | SubAbility$ DBCleanup\n");
    const QString clean = QStringLiteral("SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n");
    EXPECT_EQ(reasonsOf(head + make + set + clean), QStringList());
    // The made card is read again by a later link (Kari Zev's delayed return): the server keeps no such memory.
    const QString delayed = QStringLiteral("SVar:DBDelay:DB$ DelayedTrigger | Mode$ Phase | Phase$ End of Turn | "
                                           "Execute$ TrigReturn | RememberObjects$ RememberedLKI\n"
                                           "SVar:TrigReturn:DB$ ChangeZone | Defined$ DelayTriggerRememberedLKI | "
                                           "Origin$ Battlefield | Destination$ Hand\n");
    QString later = set;
    later.replace(QStringLiteral("DBCleanup"), QStringLiteral("DBDelay"));
    EXPECT_FALSE(reasonsOf(head + make + later + delayed + clean).isEmpty());
    // Two cards made: one defender pick each is not read.
    QString two = make;
    two.replace(QStringLiteral("Name$ Test Spirit"), QStringLiteral("Name$ Test Spirit | Amount$ 2"));
    EXPECT_FALSE(reasonsOf(head + two + set + clean).isEmpty());
    // Nothing remembered by a made card: the reselect has no card to read.
    QString plain = make;
    plain.replace(QStringLiteral(" | RememberMade$ True"), QString());
    EXPECT_FALSE(reasonsOf(head + plain + set + clean).isEmpty());
    // A card made somewhere else than the battlefield does not enter combat.
    QString hand = make;
    hand.replace(QStringLiteral("Zone$ Battlefield"), QStringLiteral("Zone$ Hand"));
    EXPECT_FALSE(reasonsOf(head + hand + set + clean).isEmpty());
    // Attacking$ only reads True.
    QString other = set;
    other.replace(QStringLiteral("Attacking$ True"), QStringLiteral("Attacking$ RememberedPlayer"));
    EXPECT_FALSE(reasonsOf(head + make + other + clean).isEmpty());
}

TEST_F(RememberedIntoCombatTest, TheMadeCardEntersTappedAndAttackingThePlayerThePickNames)
{
    startGame();
    Server_Card *raider = place(players[0], QStringLiteral("Test Raider"), ZoneNames::TABLE);
    ASSERT_NE(raider, nullptr);
    ASSERT_EQ(declare(raider), Response::RespOk);
    const QList<Server_Card *> mine = offers(players[0]);
    ASSERT_EQ(mine.size(), 1);
    ASSERT_EQ(resolveCmd(players[0], mine[0]), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr) << "the defender is picked";
    ASSERT_EQ(answer({1}), Response::RespOk) << "player 2";
    finish();
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    Server_Card *spirit = onTable(players[0], QStringLiteral("Test Spirit"));
    ASSERT_NE(spirit, nullptr);
    EXPECT_TRUE(spirit->getTapped());
    EXPECT_TRUE(spirit->getAttacking());
    const CombatAttack *attack = game->getCombat().findAttack(0, spirit->getId());
    ASSERT_NE(attack, nullptr);
    EXPECT_EQ(attack->defenderPlayerId, 2);
    EXPECT_EQ(attack->defenderCardId, -1);
    EXPECT_TRUE(attack->enteredAttacking) << "never declared, so no attack trigger";
    const CombatAttack *own = game->getCombat().findAttack(0, raider->getId());
    ASSERT_NE(own, nullptr);
    EXPECT_EQ(own->defenderPlayerId, 1) << "the conjuring creature keeps its defender";
}

TEST_F(RememberedIntoCombatTest, UndoTakesTheMadeCardOutOfCombatWithTheCombatAsItWas)
{
    startGame();
    Server_Card *raider = place(players[0], QStringLiteral("Test Raider"), ZoneNames::TABLE);
    ASSERT_EQ(declare(raider), Response::RespOk);
    const int attacksBefore = int(game->getCombat().getAttacks().size());
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    ASSERT_EQ(answer({0}), Response::RespOk);
    finish();
    ASSERT_NE(onTable(players[0], QStringLiteral("Test Spirit")), nullptr);
    EXPECT_EQ(int(game->getCombat().getAttacks().size()), attacksBefore + 1);
    undoOne();
    EXPECT_EQ(onTable(players[0], QStringLiteral("Test Spirit")), nullptr);
    EXPECT_EQ(int(game->getCombat().getAttacks().size()), attacksBefore);
    EXPECT_NE(game->getCombat().findAttack(0, raider->getId()), nullptr);
    EXPECT_EQ(offers(players[0]).size(), 1) << "the trigger is offered again";
}
