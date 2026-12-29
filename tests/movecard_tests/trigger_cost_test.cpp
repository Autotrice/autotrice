/** @file trigger_cost_test.cpp
 *  @brief G9a: Triggers and chapters charge their Cost$: G9a: Triggers and chapters charge their Cost$
 *         Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_mana.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QList>
#include <QString>
#include <QStringList>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_counter.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_draw_cards.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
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

/// A permanent whose trigger fires when an opponent draws: "AB$ GainLife | Cost$ <cost>" with a SubAbility, so a run
/// of the whole chain gains 3 + 2 = 5 life.
#define COST_WATCHER(path, name, cost, extra)                                                                          \
    {                                                                                                                  \
        path, "Name:" name "\nManaCost:3 W\nTypes:Artifact\n"                                                          \
              "T:Mode$ Drawn | ValidCard$ Card.OppOwn | TriggerZones$ Battlefield | Execute$ TrigA" extra "\n"         \
              "SVar:TrigA:AB$ GainLife | Cost$ " cost " | LifeAmount$ 3 | SubAbility$ DBMore\n"                        \
              "SVar:DBMore:DB$ GainLife | LifeAmount$ 2\n"                                                             \
    }

/// G9c: like COST_WATCHER, but the cost's amount is the SVar X (@p expr) and the first link gains X life.
#define COST_WATCHER_X(path, name, cost, expr)                                                                         \
    {                                                                                                                  \
        path, "Name:" name "\nManaCost:3 W\nTypes:Artifact\n"                                                          \
              "T:Mode$ Drawn | ValidCard$ Card.OppOwn | TriggerZones$ Battlefield | Execute$ TrigA\n"                  \
              "SVar:TrigA:AB$ GainLife | Cost$ " cost " | LifeAmount$ X | SubAbility$ DBMore\n"                        \
              "SVar:DBMore:DB$ GainLife | LifeAmount$ 2\n"                                                             \
              "SVar:X:" expr "\n"                                                                                      \
    }

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"peak", "Name:Test Peak\nTypes:Land\n"
             "A:AB$ Mana | Cost$ T | Produced$ R | SpellDescription$ Add {R}.\n"},
    COST_WATCHER("mana", "Test Mana", "2", ""),
    COST_WATCHER("sac", "Test Sac", "Sac<1/Creature/creature>", ""),
    COST_WATCHER("disc", "Test Disc", "Discard<1/Card>", ""),
    COST_WATCHER("life", "Test Life", "PayLife<2>", ""),
    COST_WATCHER("exile", "Test Exile", "ExileFromGrave<1/Card>", ""),
    COST_WATCHER("sub", "Test Sub", "SubCounter<1/OIL>", ""),
    COST_WATCHER("ret", "Test Ret", "Return<1/Creature/creature>", ""),
    COST_WATCHER("both", "Test Both", "Discard<1/Card>", " | OptionalDecider$ You"),
    COST_WATCHER("selfsac", "Test Selfsac", "Sac<1/CARDNAME>", ""),
    COST_WATCHER("energy", "Test Energy", "PayEnergy<2>", ""),
    COST_WATCHER("free", "Test Free", "0", ""),
    COST_WATCHER("draw", "Test Draw", "Draw<1/You>", ""),
    COST_WATCHER("mand", "Test Mand", "Mandatory Sac<1/CARDNAME>", ""),
    COST_WATCHER("nick", "Test Nick", "Sac<1/NICKNAME>", ""),
    // G9c: an amount from an SVar. `X:Count$xPaid` is asked (and the chain's LifeAmount$ X reads it); a counted X
    // (`Number$2`) is just worked out.
    COST_WATCHER_X("xenergy", "Test Xenergy", "PayEnergy<X>", "Count$xPaid"),
    COST_WATCHER_X("xlife", "Test Xlife", "PayLife<X>", "Count$xPaid"),
    COST_WATCHER_X("xdisc", "Test Xdisc", "Discard<X/Card>", "Count$xPaid"),
    COST_WATCHER_X("xmana", "Test Xmana", "X", "Count$xPaid"),
    // t6-cost-trigger: the announced X beside a coloured shard, whose generic part several pool types may pay.
    COST_WATCHER_X("xrmana", "Test Xrmana", "X R", "Count$xPaid"),
    COST_WATCHER_X("xmand", "Test Xmand", "Mandatory Discard<X/Card>", "Count$xPaid"),
    COST_WATCHER_X("clife", "Test Clife", "PayLife<X>", "Number$2"),
    COST_WATCHER_X("csac", "Test Csac", "Sac<X/Creature/creature>", "Number$2"),
    COST_WATCHER("mdisc", "Test Mdisc", "1 Discard<1/Card>", ""),
    COST_WATCHER("mtwo", "Test Mtwo", "PayLife<2> Sac<1/Creature/creature>", ""),
    COST_WATCHER("mdd", "Test Mdd", "Discard<1/Card> Discard<1/Card>", ""),
    // P3d1: the cost parts the Unless payment learned: the event card out of a graveyard, an opponent's exiled card
    // into its owner's graveyard, and a drawn-X cost.
    COST_WATCHER_X("xdraw", "Test Xdraw", "Draw<X/You>", "Count$xPaid"),
    COST_WATCHER("mover", "Test Mover", "ExiledMoveToGrave<1/Card.OppOwn/card an opponent owns>", ""),
    {"rector", "Name:Test Rector\nManaCost:3 W\nTypes:Creature Cleric\nPT:1/2\n"
               "T:Mode$ ChangesZone | ValidCard$ Card.Self | Origin$ Battlefield | Destination$ Graveyard | "
               "Execute$ TrigA\n"
               "SVar:TrigA:AB$ GainLife | Cost$ ExileAnyGrave<1/Card.TriggeredNewCard> | LifeAmount$ 3 | "
               "SubAbility$ DBMore\n"
               "SVar:DBMore:DB$ GainLife | LifeAmount$ 2\n"},
    // t8-712: the dying card is exiled by the first part, so it can't be collected as evidence by the second.
    {"evrector", "Name:Test Evrector\nManaCost:3 W\nTypes:Creature Cleric\nPT:1/2\n"
                 "T:Mode$ ChangesZone | ValidCard$ Card.Self | Origin$ Battlefield | Destination$ Graveyard | "
                 "Execute$ TrigA\n"
                 "SVar:TrigA:AB$ GainLife | Cost$ ExileAnyGrave<1/Card.TriggeredNewCard> CollectEvidence<3> | "
                 "LifeAmount$ 3\n"},
    // The Adversaries' "you may pay {1}{R} any number of times. When you do, put that many counters on it" (#3470).
    {"times", "Name:Test Times\nManaCost:3 R\nTypes:Creature Human\nPT:2/2\n"
              "T:Mode$ Drawn | ValidCard$ Card.OppOwn | TriggerZones$ Battlefield | Execute$ TrigPay\n"
              "SVar:TrigPay:AB$ ImmediateTrigger | Cost$ Mana<1 R\\NumTimes> | Announce$ NumTimes | "
              "ConditionCheckSVar$ NumTimes | RememberSVarAmount$ NumTimes | Execute$ TrigPutCounter\n"
              "SVar:TrigPutCounter:DB$ PutCounter | CounterType$ P1P1 | CounterNum$ X\n"
              "SVar:X:Count$TriggerRememberAmount\n"},
    // t8-967 (Incinerator of the Guilty): collect evidence X, then a reflexive trigger carrying the announced X.
    {"evx", "Name:Test Evx\nManaCost:3 R\nTypes:Creature Human\nPT:2/2\n"
            "T:Mode$ Drawn | ValidCard$ Card.OppOwn | TriggerZones$ Battlefield | Execute$ TrigPay\n"
            "SVar:TrigPay:AB$ ImmediateTrigger | Cost$ CollectEvidence<X> | RememberSVarAmount$ X | "
            "Execute$ TrigPutCounter\n"
            "SVar:TrigPutCounter:DB$ PutCounter | CounterType$ P1P1 | CounterNum$ Y\n"
            "SVar:X:Count$xPaid\nSVar:Y:Count$TriggerRememberAmount\n"},
    {"saga", "Name:Test Saga\nManaCost:2 R\nTypes:Enchantment Saga\n"
             "K:Chapter:2:DBDiscard,DBMore\n"
             "SVar:DBDiscard:AB$ GainLife | Cost$ Discard<1/Card> | LifeAmount$ 3 | SubAbility$ DBMore\n"
             "SVar:DBMore:DB$ GainLife | LifeAmount$ 2\n"},
    // #4238/#4466: an owner cost with mana and a free X part, paid by the opponent who drew: the amount-bounded
    // payer branch must ask that opponent when their pool is short but untapped lands could pay.
    {"xtoll", "Name:Test Xtoll\nManaCost:2 W\nTypes:Enchantment\n"
              "T:Mode$ Drawn | ValidCard$ Card.OppOwn | TriggerZones$ Battlefield | Execute$ TrigPay\n"
              "SVar:TrigPay:AB$ GainLife | Cost$ 1 Discard<X/Card> | UnlessPayer$ TriggeredCardController | "
              "LifeAmount$ 3 | SubAbility$ DBMore\n"
              "SVar:DBMore:DB$ GainLife | LifeAmount$ 2\n"
              "SVar:X:Count$xPaid\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Mana",    "Test Sac",     "Test Disc",   "Test Life",  "Test Exile",  "Test Sub",      "Test Ret",
          "Test Both",    "Test Selfsac", "Test Energy", "Test Free",  "Test Draw",   "Test Mand",     "Test Nick",
          "Test Xenergy", "Test Xlife",   "Test Xdisc",  "Test Xmana", "Test Xmand",  "Test Clife",    "Test Csac",
          "Test Mdisc",   "Test Mtwo",    "Test Saga",   "Test Xdraw", "Test Rector", "Test Evrector", "Test Mover",
          "Test Xrmana",  "Test Times",   "Test Evx",    "Test Xtoll"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 4; ++i) {
        deck.addCard("Test Peak", "main");
    }
    for (int i = 0; i < 6; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class TriggerCostTest : public ::testing::Test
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

    Response::ResponseCode tapForMana(Server_Player *player, Server_Card *land, int ability = 0)
    {
        GameCommand tap;
        auto *tapMana = tap.MutableExtension(Command_TapForMana::ext);
        tapMana->set_card_id(land->getId());
        tapMana->set_ability_index(ability);
        return send(player, tap);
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

    /// Gives @p p an "Energy" counter holding @p amount.
    void giveEnergy(Server_Player *p, int amount)
    {
        Command_CreateCounter create;
        create.set_counter_name("Energy");
        create.mutable_counter_color()->set_r(1);
        create.mutable_counter_color()->set_g(1);
        create.mutable_counter_color()->set_b(1);
        create.set_radius(20);
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(p->cmdCreateCounter(create, rc, ges), Response::RespOk);
        ASSERT_TRUE(p->getCounters().value(energyId(p))->setCount(amount));
    }

    static int energyId(Server_Player *p)
    {
        for (const Server_Counter *counter : p->getCounters()) {
            if (counter->getName().compare(QLatin1String("energy"), Qt::CaseInsensitive) == 0) {
                return counter->getId();
            }
        }
        return -1;
    }

    int energyOf(Server_Player *p) const
    {
        const int id = energyId(p);
        return id < 0 ? 0 : p->getCounters().value(id)->getCount();
    }

    void undoOne()
    {
        Command_UndoResolve undo;
        GameEventStorage ges;
        ResponseContainer rc2(0);
        EXPECT_EQ(players[0]->cmdUndoResolve(undo, rc2, ges), Response::RespOk);
    }

    /// The watcher is on the table with the trigger offered: player 1 drew, so player 0 holds the offer.
    Server_Card *watcher(const QString &name)
    {
        Server_Card *card = place(players[0], name, ZoneNames::TABLE);
        EXPECT_EQ(drawCmd(players[1], 1), Response::RespOk);
        EXPECT_EQ(offers(players[0]).size(), 1);
        return card;
    }
};

/// Resolves the one offer and answers "pay"; returns whether a question was asked at all.
#define RESOLVE_PAYING()                                                                                               \
    do {                                                                                                               \
        ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);                                    \
        ASSERT_NE(game->getPendingResolve(), nullptr) << "the cost is asked";                                          \
        ASSERT_EQ(answer({0}), Response::RespOk);                                                                      \
        finish();                                                                                                      \
        EXPECT_EQ(game->getPendingResolve(), nullptr);                                                                 \
    } while (0)

#define RESOLVE_DECLINING()                                                                                            \
    do {                                                                                                               \
        ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);                                    \
        ASSERT_NE(game->getPendingResolve(), nullptr) << "the cost is asked";                                          \
        ASSERT_EQ(answer({1}), Response::RespOk);                                                                      \
        EXPECT_EQ(game->getPendingResolve(), nullptr);                                                                 \
    } while (0)

TEST_F(TriggerCostTest, ManaCostIsChargedFromThePoolAndRunsTheWholeChain)
{
    startGame();
    watcher(QStringLiteral("Test Mana"));
    const int colorless = ManaTapper::counterIdFor(players[0], QLatin1Char('C'));
    ASSERT_GE(colorless, 0);
    ASSERT_TRUE(players[0]->getCounters().value(colorless)->setCount(3));
    const int life = lifeOf(players[0]);
    RESOLVE_PAYING();
    EXPECT_EQ(lifeOf(players[0]), life + 5) << "paid: the link and its SubAbility both happen";
    EXPECT_EQ(players[0]->getCounters().value(colorless)->getCount(), 1) << "two mana spent";
    Command_UndoResolve undo;
    GameEventStorage ges;
    ResponseContainer rc2(0);
    EXPECT_EQ(players[0]->cmdUndoResolve(undo, rc2, ges), Response::RespOk);
    EXPECT_EQ(players[0]->getCounters().value(colorless)->getCount(), 3) << "cost and effect undo as one unit";
    EXPECT_EQ(lifeOf(players[0]), life);
}

TEST_F(TriggerCostTest, DecliningTheManaCostDoesNothingNotEvenTheSubAbility)
{
    startGame();
    watcher(QStringLiteral("Test Mana"));
    const int colorless = ManaTapper::counterIdFor(players[0], QLatin1Char('C'));
    ASSERT_TRUE(players[0]->getCounters().value(colorless)->setCount(3));
    const int life = lifeOf(players[0]);
    RESOLVE_DECLINING();
    EXPECT_EQ(lifeOf(players[0]), life) << "declined: neither the link nor its SubAbility runs";
    EXPECT_EQ(players[0]->getCounters().value(colorless)->getCount(), 3);
}

TEST_F(TriggerCostTest, SacrificeCostSacrificesBeforeTheEffect)
{
    startGame();
    place(players[0], QStringLiteral("Test Bear"), ZoneNames::TABLE);
    watcher(QStringLiteral("Test Sac"));
    const int life = lifeOf(players[0]);
    RESOLVE_PAYING();
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, QStringLiteral("Test Bear")), 0);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, QStringLiteral("Test Bear")), 1);
    EXPECT_EQ(lifeOf(players[0]), life + 5);
    Command_UndoResolve undo;
    GameEventStorage ges;
    ResponseContainer rc2(0);
    EXPECT_EQ(players[0]->cmdUndoResolve(undo, rc2, ges), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, QStringLiteral("Test Bear")), 1);
    EXPECT_EQ(lifeOf(players[0]), life);
}

TEST_F(TriggerCostTest, DecliningTheSacrificeKeepsTheCreature)
{
    startGame();
    place(players[0], QStringLiteral("Test Bear"), ZoneNames::TABLE);
    watcher(QStringLiteral("Test Sac"));
    const int life = lifeOf(players[0]);
    RESOLVE_DECLINING();
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, QStringLiteral("Test Bear")), 1);
    EXPECT_EQ(lifeOf(players[0]), life);
}

TEST_F(TriggerCostTest, TriggeredAbilityWithDiscardCostDiscards)
{
    startGame();
    place(players[0], QStringLiteral("Test Bear"), ZoneNames::HAND);
    watcher(QStringLiteral("Test Disc"));
    const int life = lifeOf(players[0]);
    const int grave = zone(players[0], ZoneNames::GRAVE)->getCards().size();
    const int hand = zone(players[0], ZoneNames::HAND)->getCards().size();
    RESOLVE_PAYING();
    EXPECT_EQ(int(zone(players[0], ZoneNames::GRAVE)->getCards().size()), grave + 1);
    EXPECT_EQ(int(zone(players[0], ZoneNames::HAND)->getCards().size()), hand - 1);
    EXPECT_EQ(lifeOf(players[0]), life + 5);
    Command_UndoResolve undo;
    GameEventStorage ges;
    ResponseContainer rc2(0);
    EXPECT_EQ(players[0]->cmdUndoResolve(undo, rc2, ges), Response::RespOk);
    EXPECT_EQ(int(zone(players[0], ZoneNames::GRAVE)->getCards().size()), grave);
    EXPECT_EQ(int(zone(players[0], ZoneNames::HAND)->getCards().size()), hand);
    EXPECT_EQ(lifeOf(players[0]), life);
}

TEST_F(TriggerCostTest, DecliningTheDiscardDiscardsNothing)
{
    startGame();
    place(players[0], QStringLiteral("Test Bear"), ZoneNames::HAND);
    watcher(QStringLiteral("Test Disc"));
    const int life = lifeOf(players[0]);
    const int grave = zone(players[0], ZoneNames::GRAVE)->getCards().size();
    RESOLVE_DECLINING();
    EXPECT_EQ(int(zone(players[0], ZoneNames::GRAVE)->getCards().size()), grave);
    EXPECT_EQ(lifeOf(players[0]), life);
}

TEST_F(TriggerCostTest, PayLifeCostLosesLifeThenRunsTheChain)
{
    startGame();
    watcher(QStringLiteral("Test Life"));
    const int life = lifeOf(players[0]);
    RESOLVE_PAYING();
    EXPECT_EQ(lifeOf(players[0]), life - 2 + 5);
    Command_UndoResolve undo;
    GameEventStorage ges;
    ResponseContainer rc2(0);
    EXPECT_EQ(players[0]->cmdUndoResolve(undo, rc2, ges), Response::RespOk);
    EXPECT_EQ(lifeOf(players[0]), life);
}

TEST_F(TriggerCostTest, DecliningPayLifeLosesNothing)
{
    startGame();
    watcher(QStringLiteral("Test Life"));
    const int life = lifeOf(players[0]);
    RESOLVE_DECLINING();
    EXPECT_EQ(lifeOf(players[0]), life);
}

TEST_F(TriggerCostTest, ExileFromGraveCostExilesACardThenRunsTheChain)
{
    startGame();
    place(players[0], QStringLiteral("Forest"), ZoneNames::GRAVE);
    watcher(QStringLiteral("Test Exile"));
    const int life = lifeOf(players[0]);
    RESOLVE_PAYING();
    EXPECT_EQ(int(zone(players[0], ZoneNames::GRAVE)->getCards().size()), 0);
    EXPECT_EQ(int(zone(players[0], ZoneNames::EXILE)->getCards().size()), 1);
    EXPECT_EQ(lifeOf(players[0]), life + 5);
}

TEST_F(TriggerCostTest, DecliningExileFromGraveKeepsTheCard)
{
    startGame();
    place(players[0], QStringLiteral("Forest"), ZoneNames::GRAVE);
    watcher(QStringLiteral("Test Exile"));
    const int life = lifeOf(players[0]);
    RESOLVE_DECLINING();
    EXPECT_EQ(int(zone(players[0], ZoneNames::GRAVE)->getCards().size()), 1);
    EXPECT_EQ(lifeOf(players[0]), life);
}

TEST_F(TriggerCostTest, SubCounterCostRemovesTheCounterThenRunsTheChain)
{
    startGame();
    Server_Card *sub = place(players[0], QStringLiteral("Test Sub"), ZoneNames::TABLE);
    ASSERT_TRUE(sub->setCounterByType(QStringLiteral("OIL"), 2, nullptr));
    ASSERT_EQ(drawCmd(players[1], 1), Response::RespOk);
    const int life = lifeOf(players[0]);
    RESOLVE_PAYING();
    EXPECT_EQ(sub->getCounter(sub->counterIdForType(QStringLiteral("OIL"))), 1);
    EXPECT_EQ(lifeOf(players[0]), life + 5);
}

TEST_F(TriggerCostTest, DecliningSubCounterKeepsTheCounter)
{
    startGame();
    Server_Card *sub = place(players[0], QStringLiteral("Test Sub"), ZoneNames::TABLE);
    ASSERT_TRUE(sub->setCounterByType(QStringLiteral("OIL"), 2, nullptr));
    ASSERT_EQ(drawCmd(players[1], 1), Response::RespOk);
    const int life = lifeOf(players[0]);
    RESOLVE_DECLINING();
    EXPECT_EQ(sub->getCounter(sub->counterIdForType(QStringLiteral("OIL"))), 2);
    EXPECT_EQ(lifeOf(players[0]), life);
}

TEST_F(TriggerCostTest, ReturnCostReturnsACreatureThenRunsTheChain)
{
    startGame();
    place(players[0], QStringLiteral("Test Bear"), ZoneNames::TABLE);
    watcher(QStringLiteral("Test Ret"));
    const int life = lifeOf(players[0]);
    const int hand = count(players[0], ZoneNames::HAND, QStringLiteral("Test Bear"));
    RESOLVE_PAYING();
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, QStringLiteral("Test Bear")), 0);
    EXPECT_EQ(count(players[0], ZoneNames::HAND, QStringLiteral("Test Bear")), hand + 1);
    EXPECT_EQ(lifeOf(players[0]), life + 5);
}

TEST_F(TriggerCostTest, DecliningReturnKeepsTheCreature)
{
    startGame();
    place(players[0], QStringLiteral("Test Bear"), ZoneNames::TABLE);
    watcher(QStringLiteral("Test Ret"));
    const int life = lifeOf(players[0]);
    RESOLVE_DECLINING();
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, QStringLiteral("Test Bear")), 1);
    EXPECT_EQ(lifeOf(players[0]), life);
}

TEST_F(TriggerCostTest, ASacrificeNobodyCanPayAsksNothingAndNothingHappens)
{
    startGame(); // no creature to sacrifice
    watcher(QStringLiteral("Test Sac"));
    const int life = lifeOf(players[0]);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr) << "can't pay, so nothing is asked";
    EXPECT_EQ(lifeOf(players[0]), life) << "and nothing happens";
}

TEST_F(TriggerCostTest, AnExileFromGraveNobodyCanPayAsksNothingAndNothingHappens)
{
    startGame(); // empty graveyard
    watcher(QStringLiteral("Test Exile"));
    const int life = lifeOf(players[0]);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr) << "can't pay, so nothing is asked";
    EXPECT_EQ(lifeOf(players[0]), life) << "and nothing happens";
}

TEST_F(TriggerCostTest, ManaCostWithAnEmptyPoolIsLeftToThePlayersAndDoesNotRunFree)
{
    startGame();
    watcher(QStringLiteral("Test Mana"));
    const int life = lifeOf(players[0]);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    if (game->getPendingResolve() != nullptr) {
        ASSERT_EQ(answer({1}), Response::RespOk);
    }
    EXPECT_EQ(lifeOf(players[0]), life) << "declined or unpaid: the chain didn't run for free";
}

TEST_F(TriggerCostTest, ACostAndAnOptionalDeciderAskOnce)
{
    startGame();
    place(players[0], QStringLiteral("Test Bear"), ZoneNames::HAND);
    watcher(QStringLiteral("Test Both"));
    const int life = lifeOf(players[0]);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(answer({0}), Response::RespOk); // pay: the one question
    int more = 0;
    for (; game->getPendingResolve() != nullptr && more < 4; ++more) {
        // Any further question may only be the discard pick, never a second yes / no.
        EXPECT_NE(game->getPendingResolve()->spec.kind, PromptSpec::UnlessPay);
        ASSERT_EQ(answer({0}), Response::RespOk);
    }
    EXPECT_EQ(lifeOf(players[0]), life + 5);
}

TEST_F(TriggerCostTest, ChapterWithACostAsksBeforeDiscardingAnything)
{
    startGame();
    place(players[0], QStringLiteral("Test Bear"), ZoneNames::HAND); // something to discard
    Server_Card *saga = place(players[0], QStringLiteral("Test Saga"), ZoneNames::HAND);
    ASSERT_NE(saga, nullptr);
    ASSERT_EQ(moveCmd(players[0], saga, ZoneNames::HAND, ZoneNames::TABLE), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    const int life = lifeOf(players[0]);
    const int hand = zone(players[0], ZoneNames::HAND)->getCards().size();
    const int grave = zone(players[0], ZoneNames::GRAVE)->getCards().size();
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr) << "a 'may' chapter must ask";
    EXPECT_EQ(int(zone(players[0], ZoneNames::GRAVE)->getCards().size()), grave) << "nothing discarded unasked";
    ASSERT_EQ(answer({1}), Response::RespOk); // decline
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(int(zone(players[0], ZoneNames::HAND)->getCards().size()), hand);
    EXPECT_EQ(lifeOf(players[0]), life) << "declined: the chain does not run";
}

TEST_F(TriggerCostTest, ChapterWithACostDiscardsWhenPaid)
{
    startGame();
    place(players[0], QStringLiteral("Test Bear"), ZoneNames::HAND);
    Server_Card *saga = place(players[0], QStringLiteral("Test Saga"), ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[0], saga, ZoneNames::HAND, ZoneNames::TABLE), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    const int life = lifeOf(players[0]);
    const int grave = zone(players[0], ZoneNames::GRAVE)->getCards().size();
    RESOLVE_PAYING();
    EXPECT_EQ(int(zone(players[0], ZoneNames::GRAVE)->getCards().size()), grave + 1);
    EXPECT_EQ(lifeOf(players[0]), life + 5);
}

TEST_F(TriggerCostTest, FreeCostRunsWithoutAsking)
{
    startGame();
    watcher(QStringLiteral("Test Free"));
    const int life = lifeOf(players[0]);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(lifeOf(players[0]), life + 5) << "Cost$ 0 charges nothing";
}

TEST_F(TriggerCostTest, EnergyCostIsPaidThenRunsTheChainAndUndoes)
{
    startGame();
    giveEnergy(players[0], 3);
    watcher(QStringLiteral("Test Energy"));
    const int life = lifeOf(players[0]);
    RESOLVE_PAYING();
    EXPECT_EQ(energyOf(players[0]), 1);
    EXPECT_EQ(lifeOf(players[0]), life + 5);
    undoOne();
    EXPECT_EQ(energyOf(players[0]), 3);
    EXPECT_EQ(lifeOf(players[0]), life);
}

TEST_F(TriggerCostTest, DecliningTheEnergyCostKeepsTheEnergy)
{
    startGame();
    giveEnergy(players[0], 3);
    watcher(QStringLiteral("Test Energy"));
    const int life = lifeOf(players[0]);
    RESOLVE_DECLINING();
    EXPECT_EQ(energyOf(players[0]), 3);
    EXPECT_EQ(lifeOf(players[0]), life);
}

TEST_F(TriggerCostTest, EnergyNobodyCanPayAsksNothing)
{
    startGame();
    giveEnergy(players[0], 1); // needs 2
    watcher(QStringLiteral("Test Energy"));
    const int life = lifeOf(players[0]);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(energyOf(players[0]), 1);
    EXPECT_EQ(lifeOf(players[0]), life);
}

TEST_F(TriggerCostTest, DrawCostDrawsThenRunsTheChainAndUndoes)
{
    startGame();
    watcher(QStringLiteral("Test Draw"));
    const int life = lifeOf(players[0]);
    const int hand = zone(players[0], ZoneNames::HAND)->getCards().size();
    RESOLVE_PAYING();
    EXPECT_EQ(int(zone(players[0], ZoneNames::HAND)->getCards().size()), hand + 1);
    EXPECT_EQ(lifeOf(players[0]), life + 5);
    undoOne();
    EXPECT_EQ(int(zone(players[0], ZoneNames::HAND)->getCards().size()), hand);
    EXPECT_EQ(lifeOf(players[0]), life);
}

TEST_F(TriggerCostTest, DecliningTheDrawDrawsNothing)
{
    startGame();
    watcher(QStringLiteral("Test Draw"));
    const int life = lifeOf(players[0]);
    const int hand = zone(players[0], ZoneNames::HAND)->getCards().size();
    RESOLVE_DECLINING();
    EXPECT_EQ(int(zone(players[0], ZoneNames::HAND)->getCards().size()), hand);
    EXPECT_EQ(lifeOf(players[0]), life);
}

TEST_F(TriggerCostTest, ADrawFromAnEmptyLibraryAsksNothing)
{
    startGame();
    watcher(QStringLiteral("Test Draw"));
    while (!zone(players[0], ZoneNames::DECK)->getCards().isEmpty()) {
        place(players[0], zone(players[0], ZoneNames::DECK)->getCards().first()->getName(), ZoneNames::GRAVE);
    }
    const int life = lifeOf(players[0]);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(lifeOf(players[0]), life);
}

TEST_F(TriggerCostTest, SelfSacrificeCostSacrificesTheSourceThenRunsTheChainAndUndoes)
{
    startGame();
    watcher(QStringLiteral("Test Selfsac"));
    const int life = lifeOf(players[0]);
    RESOLVE_PAYING();
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, QStringLiteral("Test Selfsac")), 0);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, QStringLiteral("Test Selfsac")), 1);
    EXPECT_EQ(lifeOf(players[0]), life + 5);
    undoOne();
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, QStringLiteral("Test Selfsac")), 1);
    EXPECT_EQ(lifeOf(players[0]), life);
}

TEST_F(TriggerCostTest, DecliningTheSelfSacrificeKeepsTheSource)
{
    startGame();
    watcher(QStringLiteral("Test Nick")); // NICKNAME reads the same as CARDNAME
    const int life = lifeOf(players[0]);
    RESOLVE_DECLINING();
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, QStringLiteral("Test Nick")), 1);
    EXPECT_EQ(lifeOf(players[0]), life);
}

TEST_F(TriggerCostTest, ASourceThatLeftCannotBeSacrificedAndNothingIsAsked)
{
    startGame();
    Server_Card *source = watcher(QStringLiteral("Test Selfsac"));
    ASSERT_EQ(moveCmd(players[0], source, ZoneNames::TABLE, ZoneNames::GRAVE), Response::RespOk);
    const int life = lifeOf(players[0]);
    if (offers(players[0]).isEmpty()) {
        return; // the offer left with its source: nothing can be paid or asked
    }
    resolveCmd(players[0], offers(players[0])[0]);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(lifeOf(players[0]), life);
}

TEST_F(TriggerCostTest, AMandatorySacrificeIsPaidWithoutAQuestionAndUndoes)
{
    startGame();
    watcher(QStringLiteral("Test Mand"));
    const int life = lifeOf(players[0]);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr) << "mandatory: no question";
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, QStringLiteral("Test Mand")), 0);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, QStringLiteral("Test Mand")), 1);
    EXPECT_EQ(lifeOf(players[0]), life + 5);
    undoOne();
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, QStringLiteral("Test Mand")), 1);
    EXPECT_EQ(lifeOf(players[0]), life);
}

/// The prompt's number bound (a free X is asked up to what the payer has).
#define EXPECT_X_PROMPT_MAX(expected)                                                                                  \
    do {                                                                                                               \
        ASSERT_NE(game->getPendingResolve(), nullptr) << "the number is asked";                                        \
        EXPECT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::PickAmounts);                                      \
        EXPECT_EQ(game->getPendingResolve()->spec.max, expected);                                                      \
    } while (0)

TEST_F(TriggerCostTest, PaidXLifeIsAskedUpToTheLifeTotalAndTheEffectReadsIt)
{
    startGame();
    watcher(QStringLiteral("Test Xlife"));
    const int life = lifeOf(players[0]);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(answer({0}), Response::RespOk); // pay
    EXPECT_X_PROMPT_MAX(life);
    ASSERT_EQ(answerAmount(3), Response::RespOk); // X = 3
    finish();
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(lifeOf(players[0]), life - 3 + 3 + 2) << "paid 3 life; the chain gained X (3) + 2";
    undoOne();
    EXPECT_EQ(lifeOf(players[0]), life) << "cost and effect undo as one unit";
}

TEST_F(TriggerCostTest, DecliningAPaidXAsksNoNumberAndChangesNothing)
{
    startGame();
    watcher(QStringLiteral("Test Xlife"));
    const int life = lifeOf(players[0]);
    RESOLVE_DECLINING();
    EXPECT_EQ(lifeOf(players[0]), life);
}

TEST_F(TriggerCostTest, PaidXEnergyIsLimitedToTheEnergyTheyHave)
{
    startGame();
    giveEnergy(players[0], 3);
    watcher(QStringLiteral("Test Xenergy"));
    const int life = lifeOf(players[0]);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    ASSERT_EQ(answer({0}), Response::RespOk);
    EXPECT_X_PROMPT_MAX(3);
    ASSERT_EQ(answerAmount(2), Response::RespOk);
    finish();
    EXPECT_EQ(energyOf(players[0]), 1);
    EXPECT_EQ(lifeOf(players[0]), life + 2 + 2);
    undoOne();
    EXPECT_EQ(energyOf(players[0]), 3);
    EXPECT_EQ(lifeOf(players[0]), life);
}

TEST_F(TriggerCostTest, PaidXEnergyNobodyCanPayAsksNothing)
{
    startGame();
    watcher(QStringLiteral("Test Xenergy")); // no energy at all
    const int life = lifeOf(players[0]);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(lifeOf(players[0]), life);
}

TEST_F(TriggerCostTest, ExileAnyGraveExilesTheDiedCardThenRunsTheChain)
{
    startGame();
    Server_Card *rector = place(players[0], QStringLiteral("Test Rector"), ZoneNames::TABLE);
    ASSERT_EQ(moveCmd(players[0], rector, ZoneNames::TABLE, ZoneNames::GRAVE), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    const int life = lifeOf(players[0]);
    RESOLVE_PAYING();
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, QStringLiteral("Test Rector")), 0);
    EXPECT_EQ(count(players[0], ZoneNames::EXILE, QStringLiteral("Test Rector")), 1);
    EXPECT_EQ(lifeOf(players[0]), life + 5);
    undoOne();
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, QStringLiteral("Test Rector")), 1) << "cost and effect undo as one";
    EXPECT_EQ(lifeOf(players[0]), life);
}

TEST_F(TriggerCostTest, ExileAnyGraveWithEvidenceDoesNotCountTheDiedCardTowardTheEvidence)
{
    startGame();
    Server_Card *rector = place(players[0], QStringLiteral("Test Evrector"), ZoneNames::TABLE);
    ASSERT_EQ(moveCmd(players[0], rector, ZoneNames::TABLE, ZoneNames::GRAVE), Response::RespOk);
    const int life = lifeOf(players[0]);
    const QList<Server_Card *> offered = offers(players[0]);
    ASSERT_FALSE(offered.isEmpty());
    ASSERT_EQ(resolveCmd(players[0], offered[0]), Response::RespOk);
    // Its own mana value (4) would reach 3 if the card could be collected after it was exiled: it can't, so the cost
    // is unpayable and no Pay / Don't pay question is left open (the offered event reaches the payability check).
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(lifeOf(players[0]), life);
    EXPECT_EQ(count(players[0], ZoneNames::EXILE, QStringLiteral("Test Evrector")), 0);
}

TEST_F(TriggerCostTest, EvidencePickDoesNotOfferTheCardTheCostExilesFirst)
{
    startGame();
    // Two bears (mana value 2 each) can reach 3 without the dying card; its own value (4) must not be offered or
    // counted, so the pick lists exactly the bears.
    place(players[0], QStringLiteral("Test Bear"), ZoneNames::GRAVE);
    place(players[0], QStringLiteral("Test Bear"), ZoneNames::GRAVE);
    Server_Card *rector = place(players[0], QStringLiteral("Test Evrector"), ZoneNames::TABLE);
    ASSERT_EQ(moveCmd(players[0], rector, ZoneNames::TABLE, ZoneNames::GRAVE), Response::RespOk);
    const int life = lifeOf(players[0]);
    const QList<Server_Card *> offered = offers(players[0]);
    ASSERT_FALSE(offered.isEmpty());
    ASSERT_EQ(resolveCmd(players[0], offered[0]), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr) << "the cost is payable by the bears: it is asked";
    ASSERT_EQ(answer({0}), Response::RespOk); // pay
    bool sawPick = false;
    for (int guard = 0; guard < 6 && game->getPendingResolve() != nullptr; ++guard) {
        const PromptSpec spec = game->getPendingResolve()->spec;
        QList<int> picks = {0};
        if (spec.kind == PromptSpec::PickCards && spec.options.size() > 1) {
            sawPick = true;
            EXPECT_EQ(spec.options.size(), 2) << "only the two bears are offered";
            for (const PromptOption &option : spec.options) {
                EXPECT_NE(option.cardId, rector->getId()) << "the dying card is exiled by the first part";
            }
            picks = {0, 1};
        }
        ASSERT_EQ(answer(picks), Response::RespOk);
    }
    EXPECT_TRUE(sawPick);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(count(players[0], ZoneNames::EXILE, QStringLiteral("Test Bear")), 2);
    EXPECT_EQ(lifeOf(players[0]), life + 3);
}

TEST_F(TriggerCostTest, DecliningExileAnyGraveLeavesTheCardAndTheEffect)
{
    startGame();
    Server_Card *rector = place(players[0], QStringLiteral("Test Rector"), ZoneNames::TABLE);
    ASSERT_EQ(moveCmd(players[0], rector, ZoneNames::TABLE, ZoneNames::GRAVE), Response::RespOk);
    const int life = lifeOf(players[0]);
    RESOLVE_DECLINING();
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, QStringLiteral("Test Rector")), 1);
    EXPECT_EQ(count(players[0], ZoneNames::EXILE, QStringLiteral("Test Rector")), 0);
    EXPECT_EQ(lifeOf(players[0]), life);
}

TEST_F(TriggerCostTest, ExiledMoveToGravePicksAnOpponentsExileCardAndUndoesWithTheChain)
{
    startGame();
    place(players[0], QStringLiteral("Test Bear"), ZoneNames::EXILE); // the payer's own: not a candidate
    place(players[1], QStringLiteral("Test Bear"), ZoneNames::EXILE);
    watcher(QStringLiteral("Test Mover"));
    const int life = lifeOf(players[0]);
    RESOLVE_PAYING();
    EXPECT_EQ(count(players[1], ZoneNames::EXILE, QStringLiteral("Test Bear")), 0);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, QStringLiteral("Test Bear")), 1) << "into its owner's graveyard";
    EXPECT_EQ(count(players[0], ZoneNames::EXILE, QStringLiteral("Test Bear")), 1) << "the payer's own exile untouched";
    EXPECT_EQ(lifeOf(players[0]), life + 5);
    undoOne();
    EXPECT_EQ(count(players[1], ZoneNames::EXILE, QStringLiteral("Test Bear")), 1) << "cost and effect undo as one";
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, QStringLiteral("Test Bear")), 0);
    EXPECT_EQ(lifeOf(players[0]), life);
}

TEST_F(TriggerCostTest, DecliningExiledMoveToGravePaysNothing)
{
    startGame();
    place(players[2], QStringLiteral("Test Bear"), ZoneNames::EXILE);
    watcher(QStringLiteral("Test Mover"));
    const int life = lifeOf(players[0]);
    RESOLVE_DECLINING();
    EXPECT_EQ(count(players[2], ZoneNames::EXILE, QStringLiteral("Test Bear")), 1);
    EXPECT_EQ(count(players[2], ZoneNames::GRAVE, QStringLiteral("Test Bear")), 0);
    EXPECT_EQ(lifeOf(players[0]), life);
}

TEST_F(TriggerCostTest, ExiledMoveToGraveWithNoOpponentCardIsNotAsked)
{
    startGame();
    place(players[0], QStringLiteral("Test Bear"), ZoneNames::EXILE); // only the payer's own exile
    watcher(QStringLiteral("Test Mover"));
    const int life = lifeOf(players[0]);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr) << "nothing to pay with: no question, no effect";
    EXPECT_EQ(lifeOf(players[0]), life);
    EXPECT_EQ(count(players[0], ZoneNames::EXILE, QStringLiteral("Test Bear")), 1);
}

TEST_F(TriggerCostTest, PaidXDrawIsLimitedToTheLibraryAndDrawsThatMany)
{
    startGame();
    watcher(QStringLiteral("Test Xdraw"));
    const int life = lifeOf(players[0]);
    const int hand = zone(players[0], ZoneNames::HAND)->getCards().size();
    const int deck = zone(players[0], ZoneNames::DECK)->getCards().size();
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(answer({0}), Response::RespOk); // pay
    EXPECT_X_PROMPT_MAX(deck);
    ASSERT_EQ(answerAmount(3), Response::RespOk);
    finish();
    EXPECT_EQ(int(zone(players[0], ZoneNames::HAND)->getCards().size()), hand + 3);
    EXPECT_EQ(lifeOf(players[0]), life + 3 + 2);
    undoOne();
    EXPECT_EQ(int(zone(players[0], ZoneNames::HAND)->getCards().size()), hand);
    EXPECT_EQ(lifeOf(players[0]), life);
}

TEST_F(TriggerCostTest, DecliningPaidXDrawDrawsNothing)
{
    startGame();
    watcher(QStringLiteral("Test Xdraw"));
    const int hand = zone(players[0], ZoneNames::HAND)->getCards().size();
    RESOLVE_DECLINING();
    EXPECT_EQ(int(zone(players[0], ZoneNames::HAND)->getCards().size()), hand);
}

TEST_F(TriggerCostTest, PaidXDiscardIsLimitedToTheHandAndDiscards)
{
    startGame();
    place(players[0], QStringLiteral("Test Bear"), ZoneNames::HAND);
    place(players[0], QStringLiteral("Test Bear"), ZoneNames::HAND);
    watcher(QStringLiteral("Test Xdisc"));
    const int hand = zone(players[0], ZoneNames::HAND)->getCards().size();
    const int life = lifeOf(players[0]);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    ASSERT_EQ(answer({0}), Response::RespOk);
    EXPECT_X_PROMPT_MAX(hand);
    ASSERT_EQ(answerAmount(1), Response::RespOk);
    finish();
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), hand - 1);
    EXPECT_EQ(lifeOf(players[0]), life + 1 + 2);
    undoOne();
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), hand);
    EXPECT_EQ(lifeOf(players[0]), life);
}

TEST_F(TriggerCostTest, AMandatoryPaidXIsNotAskedToPayOnlyForTheNumber)
{
    startGame();
    place(players[0], QStringLiteral("Test Bear"), ZoneNames::HAND);
    place(players[0], QStringLiteral("Test Bear"), ZoneNames::HAND);
    watcher(QStringLiteral("Test Xmand"));
    const int hand = zone(players[0], ZoneNames::HAND)->getCards().size();
    const int life = lifeOf(players[0]);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    EXPECT_X_PROMPT_MAX(hand); // straight to the number: no pay/decline question
    ASSERT_EQ(answerAmount(1), Response::RespOk);
    finish();
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), hand - 1);
    EXPECT_EQ(lifeOf(players[0]), life + 1 + 2);
    undoOne();
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), hand);
    EXPECT_EQ(lifeOf(players[0]), life);
}

TEST_F(TriggerCostTest, PaidXManaIsLimitedToThePoolAndSpentFromIt)
{
    startGame();
    watcher(QStringLiteral("Test Xmana"));
    const int colorless = ManaTapper::counterIdFor(players[0], QLatin1Char('C'));
    ASSERT_GE(colorless, 0);
    ASSERT_TRUE(players[0]->getCounters().value(colorless)->setCount(3));
    const int life = lifeOf(players[0]);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    ASSERT_EQ(answer({0}), Response::RespOk);
    EXPECT_X_PROMPT_MAX(3);
    ASSERT_EQ(answerAmount(2), Response::RespOk);
    finish();
    EXPECT_EQ(players[0]->getCounters().value(colorless)->getCount(), 1);
    EXPECT_EQ(lifeOf(players[0]), life + 2 + 2);
    undoOne();
    EXPECT_EQ(players[0]->getCounters().value(colorless)->getCount(), 3);
    EXPECT_EQ(lifeOf(players[0]), life);
}

TEST_F(TriggerCostTest, AManaCostPaidSeveralTimesReachesTheReflexiveTrigger)
{
    startGame();
    Server_Card *source = watcher(QStringLiteral("Test Times"));
    Server_Counter *red = players[0]->getCounters().value(ManaTapper::counterIdFor(players[0], QLatin1Char('R')));
    Server_Counter *colorless = players[0]->getCounters().value(ManaTapper::counterIdFor(players[0], QLatin1Char('C')));
    ASSERT_TRUE(red->setCount(2));
    ASSERT_TRUE(colorless->setCount(5));
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    ASSERT_EQ(answer({0}), Response::RespOk);
    EXPECT_X_PROMPT_MAX(2); // {1}{R} each: the two red mana allow two payments
    ASSERT_EQ(answerAmount(2), Response::RespOk);
    finish();
    EXPECT_EQ(red->getCount(), 0);
    EXPECT_EQ(colorless->getCount(), 3);
    const int plus = source->counterIdForType(QStringLiteral("+1/+1"));
    EXPECT_EQ(source->getCounter(plus), 0) << "the counters wait for the reflexive trigger";
    ASSERT_EQ(offers(players[0]).size(), 1);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    EXPECT_EQ(source->getCounter(plus), 2);
}

TEST_F(TriggerCostTest, AManaCostPaidZeroTimesMakesNoReflexiveTrigger)
{
    startGame();
    Server_Card *source = watcher(QStringLiteral("Test Times"));
    giveMana(players[0], QStringLiteral("RC"));
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    ASSERT_EQ(answer({0}), Response::RespOk);
    EXPECT_X_PROMPT_MAX(1);
    ASSERT_EQ(answerAmount(0), Response::RespOk);
    finish();
    EXPECT_TRUE(offers(players[0]).isEmpty());
    EXPECT_EQ(manaOf(players[0], QLatin1Char('R')) + manaOf(players[0], QLatin1Char('C')), 2);
    EXPECT_TRUE(source->getCounters().isEmpty());
}

TEST_F(TriggerCostTest, CollectEvidenceXExilesTheGraveyardPickAndCarriesTheAnnouncedX)
{
    startGame();
    Server_Card *source = watcher(QStringLiteral("Test Evx"));
    place(players[0], QStringLiteral("Test Bear"), ZoneNames::GRAVE);
    place(players[0], QStringLiteral("Test Bear"), ZoneNames::GRAVE);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    ASSERT_EQ(answer({0}), Response::RespOk); // pay
    EXPECT_X_PROMPT_MAX(4);                   // the graveyard's total mana value
    ASSERT_EQ(answerAmount(3), Response::RespOk);
    for (int guard = 0; guard < 6 && game->getPendingResolve() != nullptr; ++guard) {
        const PromptSpec spec = game->getPendingResolve()->spec;
        ASSERT_EQ(answer(spec.kind == PromptSpec::PickCards ? QList<int>{0, 1} : QList<int>{0}), Response::RespOk);
    }
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(count(players[0], ZoneNames::EXILE, QStringLiteral("Test Bear")), 2);
    ASSERT_EQ(offers(players[0]).size(), 1);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    EXPECT_EQ(source->getCounter(source->counterIdForType(QStringLiteral("+1/+1"))), 3) << "the announced X, not 4";
}

TEST_F(TriggerCostTest, CollectEvidenceXDeclinedOrUnpayableDoesNothing)
{
    startGame();
    watcher(QStringLiteral("Test Evx"));
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr) << "an empty graveyard can't pay X, so nothing is asked";
    EXPECT_TRUE(offers(players[0]).isEmpty());
}

TEST_F(TriggerCostTest, CollectEvidenceXDeclinedLeavesTheGraveyardAlone)
{
    startGame();
    watcher(QStringLiteral("Test Evx"));
    place(players[0], QStringLiteral("Test Bear"), ZoneNames::GRAVE);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    ASSERT_EQ(answer({1}), Response::RespOk); // don't pay
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, QStringLiteral("Test Bear")), 1);
    EXPECT_EQ(count(players[0], ZoneNames::EXILE, QStringLiteral("Test Bear")), 0);
    EXPECT_TRUE(offers(players[0]).isEmpty());
}

TEST_F(TriggerCostTest, PaidXManaWithAnEmptyPoolAsksNothing)
{
    startGame();
    watcher(QStringLiteral("Test Xmana"));
    const int life = lifeOf(players[0]);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(lifeOf(players[0]), life);
}

// #4238: a paid X (variable generic mana) with an empty pool and an untapped land asks the payer, who taps the land
// and pays. Nothing is declined from the empty pool alone.
TEST_F(TriggerCostTest, PaidXManaWithAnEmptyPoolAndUntappedLandIsAskedAndCanPay)
{
    startGame();
    Server_Card *forest = place(players[0], QStringLiteral("Forest"), ZoneNames::TABLE);
    ASSERT_NE(forest, nullptr);
    watcher(QStringLiteral("Test Xmana"));
    const int life = lifeOf(players[0]);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr) << "an untapped land can pay, so the payer is asked";
    EXPECT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::UnlessPay);
    ASSERT_EQ(answer({0}), Response::RespOk); // pay
    ASSERT_NE(game->getPendingResolve(), nullptr) << "the pool is still short: asked to tap mana first";
    EXPECT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::UnlessPay);
    EXPECT_TRUE(game->getPendingResolve()->spec.text.contains(QStringLiteral("Not enough mana")))
        << game->getPendingResolve()->spec.text.toStdString();
    ASSERT_EQ(tapForMana(players[0], forest), Response::RespOk);
    ASSERT_EQ(answer({0}), Response::RespOk); // pay again, with one mana floating
    ASSERT_NE(game->getPendingResolve(), nullptr) << "now X is picked";
    ASSERT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::PickAmounts);
    EXPECT_EQ(game->getPendingResolve()->spec.max, 1);
    ASSERT_EQ(answerAmount(1), Response::RespOk);
    finish();
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(forest->getTapped());
    EXPECT_EQ(manaOf(players[0], QLatin1Char('G')), 0);
    EXPECT_EQ(lifeOf(players[0]), life + 1 + 2) << "paid X = 1: the chain runs with that X";
}

// #4238: tapping the source while the first unless prompt is open also pays without a retry question.
TEST_F(TriggerCostTest, PaidXManaWithEmptyPoolTappedWhileAskedPaysInOneQuestion)
{
    startGame();
    Server_Card *forest = place(players[0], QStringLiteral("Forest"), ZoneNames::TABLE);
    ASSERT_NE(forest, nullptr);
    watcher(QStringLiteral("Test Xmana"));
    const int life = lifeOf(players[0]);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::UnlessPay);
    ASSERT_EQ(tapForMana(players[0], forest), Response::RespOk);
    ASSERT_EQ(answer({0}), Response::RespOk); // pay, the land already tapped
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::PickAmounts);
    EXPECT_EQ(game->getPendingResolve()->spec.max, 1);
    ASSERT_EQ(answerAmount(1), Response::RespOk);
    finish();
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(forest->getTapped());
    EXPECT_EQ(manaOf(players[0], QLatin1Char('G')), 0);
    EXPECT_EQ(lifeOf(players[0]), life + 3);
}

// #4238: `Cost$ X R` (manaX) with an empty pool and untapped lands asks the payer and lets them tap and pay.
TEST_F(TriggerCostTest, PaidXManaBesideColourWithEmptyPoolAndUntappedLandsIsAskedAndCanPay)
{
    startGame();
    Server_Card *first = place(players[0], QStringLiteral("Test Peak"), ZoneNames::TABLE);
    Server_Card *second = place(players[0], QStringLiteral("Test Peak"), ZoneNames::TABLE);
    ASSERT_TRUE(first && second);
    watcher(QStringLiteral("Test Xrmana"));
    const int life = lifeOf(players[0]);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr) << "untapped lands can pay, so the payer is asked";
    EXPECT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::UnlessPay);
    ASSERT_EQ(answer({0}), Response::RespOk); // pay
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::UnlessPay);
    EXPECT_TRUE(game->getPendingResolve()->spec.text.contains(QStringLiteral("Not enough mana")))
        << game->getPendingResolve()->spec.text.toStdString();
    ASSERT_EQ(tapForMana(players[0], first), Response::RespOk);
    ASSERT_EQ(tapForMana(players[0], second), Response::RespOk);
    ASSERT_EQ(answer({0}), Response::RespOk); // pay again, two red mana floating
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::PickAmounts);
    EXPECT_EQ(game->getPendingResolve()->spec.max, 1);
    ASSERT_EQ(answerAmount(1), Response::RespOk);
    finish();
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(first->getTapped());
    EXPECT_TRUE(second->getTapped());
    EXPECT_EQ(manaOf(players[0], QLatin1Char('R')), 0);
    EXPECT_EQ(lifeOf(players[0]), life + 1 + 2) << "paid X = 1 and R";
}

// #4238: a paid-X-with-colour cost and a repeated mana cost with no possible source still decline unasked.
TEST_F(TriggerCostTest, PaidXCostsWithEmptyPoolAndNoSourceAskNothing)
{
    startGame();
    watcher(QStringLiteral("Test Xrmana"));
    const int life = lifeOf(players[0]);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr) << "nothing can pay: declined without asking";
    EXPECT_EQ(lifeOf(players[0]), life);
}

// #4238: `Mana<1 R\NumTimes>` (manaTimes) with an empty pool and untapped lands asks the payer, who taps and pays.
TEST_F(TriggerCostTest, PaidXManaRepeatWithEmptyPoolAndUntappedLandsIsAskedAndCanPay)
{
    startGame();
    Server_Card *source = watcher(QStringLiteral("Test Times"));
    ASSERT_NE(source, nullptr);
    Server_Card *forest = place(players[0], QStringLiteral("Forest"), ZoneNames::TABLE);
    Server_Card *peak = place(players[0], QStringLiteral("Test Peak"), ZoneNames::TABLE);
    ASSERT_TRUE(forest && peak);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr) << "untapped lands can pay, so the payer is asked";
    EXPECT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::UnlessPay);
    ASSERT_EQ(answer({0}), Response::RespOk); // pay
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::UnlessPay);
    EXPECT_TRUE(game->getPendingResolve()->spec.text.contains(QStringLiteral("Not enough mana")))
        << game->getPendingResolve()->spec.text.toStdString();
    ASSERT_EQ(tapForMana(players[0], forest), Response::RespOk);
    ASSERT_EQ(tapForMana(players[0], peak), Response::RespOk);
    ASSERT_EQ(answer({0}), Response::RespOk); // pay again, G and R floating
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::PickAmounts);
    EXPECT_EQ(game->getPendingResolve()->spec.max, 1);
    ASSERT_EQ(answerAmount(1), Response::RespOk);
    finish();
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(forest->getTapped());
    EXPECT_TRUE(peak->getTapped());
    EXPECT_EQ(manaOf(players[0], QLatin1Char('G')), 0);
    EXPECT_EQ(manaOf(players[0], QLatin1Char('R')), 0);
    const int plus = source->counterIdForType(QStringLiteral("+1/+1"));
    EXPECT_EQ(source->getCounter(plus), 0) << "the counters wait for the reflexive trigger";
    ASSERT_EQ(offers(players[0]).size(), 1);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    EXPECT_EQ(source->getCounter(plus), 1) << "paid one repeat";
}

// #4238/#4466: another payer whose pool is short but who has untapped lands is asked, like the plain mana-only cost.
TEST_F(TriggerCostTest, AnotherPayerWithAShortPoolAndUntappedLandIsAsked)
{
    startGame();
    place(players[1], QStringLiteral("Test Bear"), ZoneNames::HAND);
    Server_Card *forest = place(players[1], QStringLiteral("Forest"), ZoneNames::TABLE);
    ASSERT_NE(forest, nullptr);
    watcher(QStringLiteral("Test Xtoll"));
    const int hand = int(zone(players[1], ZoneNames::HAND)->getCards().size());
    const int life = lifeOf(players[0]);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr) << "the opponent with an empty pool and an untapped land is asked";
    EXPECT_EQ(game->getPendingResolve()->responderId, players[1]->getPlayerId());
    EXPECT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::UnlessPay);
    ASSERT_EQ(answer({0}), Response::RespOk); // pay
    ASSERT_NE(game->getPendingResolve(), nullptr) << "the free X is asked";
    EXPECT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::PickAmounts);
    EXPECT_EQ(game->getPendingResolve()->spec.max, hand);
    ASSERT_EQ(answerAmount(1), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr) << "the pool is still short: asked to tap mana first";
    EXPECT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::UnlessPay);
    EXPECT_TRUE(game->getPendingResolve()->spec.text.contains(QStringLiteral("Not enough mana")))
        << game->getPendingResolve()->spec.text.toStdString();
    // Tap the land while the question is open, then pay again.
    GameCommand tap;
    auto *tapMana = tap.MutableExtension(Command_TapForMana::ext);
    tapMana->set_card_id(forest->getId());
    tapMana->set_ability_index(0);
    ASSERT_EQ(send(players[1], tap), Response::RespOk);
    ASSERT_EQ(manaOf(players[1], QLatin1Char('G')), 1);
    ASSERT_EQ(answer({0}), Response::RespOk); // pay again
    finish();
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(forest->getTapped());
    EXPECT_EQ(manaOf(players[1], QLatin1Char('G')), 0);
    EXPECT_EQ(int(zone(players[1], ZoneNames::HAND)->getCards().size()), hand - 1);
    EXPECT_EQ(lifeOf(players[0]), life + 5) << "paid: the trigger's chain runs";
}

// #4238/#4466: decline without asking only when nothing the payer controls could pay the short pool.
TEST_F(TriggerCostTest, AnotherPayerWithAnEmptyHandAndNoUntappedSourceIsNotAsked)
{
    startGame();
    Server_Card *forest = place(players[1], QStringLiteral("Forest"), ZoneNames::TABLE);
    ASSERT_NE(forest, nullptr);
    forest->setTapped(true);
    watcher(QStringLiteral("Test Xtoll"));
    // The trigger's own draw left one card in the hand; move it away so the hand is empty.
    ASSERT_FALSE(zone(players[1], ZoneNames::HAND)->getCards().isEmpty());
    ASSERT_EQ(
        moveCmd(players[1], zone(players[1], ZoneNames::HAND)->getCards().first(), ZoneNames::HAND, ZoneNames::GRAVE),
        Response::RespOk);
    const int life = lifeOf(players[0]);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr) << "nothing they control could pay: declined without asking";
    EXPECT_EQ(lifeOf(players[0]), life);
}

// #4238/#4466: with every permanent tapped, a non-empty hand still brings the question, without revealing its card.
TEST_F(TriggerCostTest, AnotherPayerWithACardInHandAndNoUntappedSourceIsAsked)
{
    startGame();
    place(players[1], QStringLiteral("Test Bear"), ZoneNames::HAND);
    Server_Card *forest = place(players[1], QStringLiteral("Forest"), ZoneNames::TABLE);
    ASSERT_NE(forest, nullptr);
    forest->setTapped(true);
    watcher(QStringLiteral("Test Xtoll"));
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr) << "the hand is not empty, so they are asked rather than leaking it";
    EXPECT_EQ(game->getPendingResolve()->responderId, players[1]->getPlayerId());
    EXPECT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::UnlessPay);
}

TEST_F(TriggerCostTest, PaidXBesideAColouredShardIsOfferedFromASurplusPool)
{
    // t6-cost-trigger: `X R` with a pool of four: the generic part has several payers, but X = 3 is payable.
    startGame();
    watcher(QStringLiteral("Test Xrmana"));
    const QList<int> mana = giveMana(players[0], QStringLiteral("WURG"));
    const int life = lifeOf(players[0]);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    ASSERT_EQ(answer({0}), Response::RespOk); // pay
    EXPECT_X_PROMPT_MAX(3);                   // X R takes four mana: the pool holds exactly that
    ASSERT_EQ(answerAmount(3), Response::RespOk);
    finish();
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    for (const int id : mana) {
        EXPECT_EQ(players[0]->getCounters().value(id)->getCount(), 0) << "the whole cost was taken";
    }
    EXPECT_EQ(lifeOf(players[0]), life + 3 + 2) << "the effect reads the paid X";
    undoOne();
    for (const int id : mana) {
        EXPECT_EQ(players[0]->getCounters().value(id)->getCount(), 1) << "cost and effect undo as one unit";
    }
    EXPECT_EQ(lifeOf(players[0]), life);
}

TEST_F(TriggerCostTest, APartialXBesideAColouredShardStillSpendsTheMana)
{
    // Three mana in the pool: X may be at most 2, and a lower X is still a real payment (never a free trigger).
    startGame();
    watcher(QStringLiteral("Test Xrmana"));
    giveMana(players[0], QStringLiteral("URG"));
    const int life = lifeOf(players[0]);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    ASSERT_EQ(answer({0}), Response::RespOk);
    EXPECT_X_PROMPT_MAX(2);
    ASSERT_EQ(answerAmount(1), Response::RespOk) << "a lower X than the pool allows";
    finish();
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(manaOf(players[0], QLatin1Char('R')) + manaOf(players[0], QLatin1Char('U')) +
                  manaOf(players[0], QLatin1Char('G')),
              1)
        << "R and one generic were taken";
    EXPECT_EQ(lifeOf(players[0]), life + 1 + 2);
}

TEST_F(TriggerCostTest, ACountedXLifeIsWorkedOutAndNeverAsked)
{
    startGame();
    watcher(QStringLiteral("Test Clife"));
    const int life = lifeOf(players[0]);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::UnlessPay) << "only pay or decline";
    ASSERT_EQ(answer({0}), Response::RespOk);
    finish();
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(lifeOf(players[0]), life - 2 + 2 + 2);
    undoOne();
    EXPECT_EQ(lifeOf(players[0]), life);
}

TEST_F(TriggerCostTest, ACountedXSacrificeSacrificesThatMany)
{
    startGame();
    place(players[0], QStringLiteral("Test Bear"), ZoneNames::TABLE);
    place(players[0], QStringLiteral("Test Bear"), ZoneNames::TABLE);
    place(players[0], QStringLiteral("Test Bear"), ZoneNames::TABLE);
    watcher(QStringLiteral("Test Csac"));
    const int life = lifeOf(players[0]);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    ASSERT_EQ(answer({0}), Response::RespOk);
    for (int guard = 0; guard < 6 && game->getPendingResolve() != nullptr; ++guard) {
        ASSERT_EQ(answer({0, 1}), Response::RespOk);
    }
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, QStringLiteral("Test Bear")), 1);
    EXPECT_EQ(lifeOf(players[0]), life + 2 + 2);
    undoOne();
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, QStringLiteral("Test Bear")), 3);
}

TEST_F(TriggerCostTest, ACountedXSacrificeWithTooFewCreaturesAsksNothing)
{
    startGame();
    place(players[0], QStringLiteral("Test Bear"), ZoneNames::TABLE);
    watcher(QStringLiteral("Test Csac")); // needs 2
    const int life = lifeOf(players[0]);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, QStringLiteral("Test Bear")), 1);
    EXPECT_EQ(lifeOf(players[0]), life);
}

TEST_F(TriggerCostTest, ManaAndDiscardAreOneQuestionAndBothPaid)
{
    startGame();
    place(players[0], QStringLiteral("Test Bear"), ZoneNames::HAND);
    place(players[0], QStringLiteral("Test Bear"), ZoneNames::HAND);
    watcher(QStringLiteral("Test Mdisc"));
    const int colorless = ManaTapper::counterIdFor(players[0], QLatin1Char('C'));
    ASSERT_TRUE(players[0]->getCounters().value(colorless)->setCount(3));
    const int hand = zone(players[0], ZoneNames::HAND)->getCards().size();
    const int life = lifeOf(players[0]);
    RESOLVE_PAYING();
    EXPECT_EQ(players[0]->getCounters().value(colorless)->getCount(), 2) << "one mana spent";
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), hand - 1);
    EXPECT_EQ(lifeOf(players[0]), life + 5);
    undoOne();
    EXPECT_EQ(players[0]->getCounters().value(colorless)->getCount(), 3) << "one unit";
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), hand);
    EXPECT_EQ(lifeOf(players[0]), life);
}

TEST_F(TriggerCostTest, DecliningManaAndDiscardPaysNeither)
{
    startGame();
    place(players[0], QStringLiteral("Test Bear"), ZoneNames::HAND);
    place(players[0], QStringLiteral("Test Bear"), ZoneNames::HAND);
    watcher(QStringLiteral("Test Mdisc"));
    const int colorless = ManaTapper::counterIdFor(players[0], QLatin1Char('C'));
    ASSERT_TRUE(players[0]->getCounters().value(colorless)->setCount(3));
    const int hand = zone(players[0], ZoneNames::HAND)->getCards().size();
    const int life = lifeOf(players[0]);
    RESOLVE_DECLINING();
    EXPECT_EQ(players[0]->getCounters().value(colorless)->getCount(), 3);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), hand);
    EXPECT_EQ(lifeOf(players[0]), life);
}

TEST_F(TriggerCostTest, ManaAndDiscardWithoutTheManaAsksAndDecliningDiscardsNothing)
{
    startGame();
    place(players[0], QStringLiteral("Test Bear"), ZoneNames::HAND);
    place(players[0], QStringLiteral("Test Bear"), ZoneNames::HAND);
    place(players[0], QStringLiteral("Test Bear"), ZoneNames::HAND);
    watcher(QStringLiteral("Test Mdisc")); // empty pool
    const int hand = zone(players[0], ZoneNames::HAND)->getCards().size();
    const int life = lifeOf(players[0]);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    // A non-empty hand may hold a Spirit Guide, and asking whenever the hand is not empty keeps that private.
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::UnlessPay);
    ASSERT_EQ(answer({1}), Response::RespOk); // decline
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), hand) << "all or none";
    EXPECT_EQ(lifeOf(players[0]), life);
}

TEST_F(TriggerCostTest, LifeAndSacrificeArePaidTogetherAndUndoneTogether)
{
    startGame();
    place(players[0], QStringLiteral("Test Bear"), ZoneNames::TABLE);
    watcher(QStringLiteral("Test Mtwo"));
    const int life = lifeOf(players[0]);
    RESOLVE_PAYING();
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, QStringLiteral("Test Bear")), 0);
    EXPECT_EQ(lifeOf(players[0]), life - 2 + 5);
    undoOne();
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, QStringLiteral("Test Bear")), 1);
    EXPECT_EQ(lifeOf(players[0]), life);
}

TEST_F(TriggerCostTest, LifeAndSacrificeWithNothingToSacrificeLosesNoLife)
{
    startGame();
    watcher(QStringLiteral("Test Mtwo")); // no creature: the sacrifice can't be paid, so the life isn't either
    const int life = lifeOf(players[0]);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(lifeOf(players[0]), life);
}

TEST(TriggerCostSupportTest, UnpayableCostsAreListedWithTheirReason)
{
    rules::CardScriptLibrary library;
    for (const auto &[path, text] : kScripts) {
        library.addScript(path, text);
    }
    auto reasonsOf = [&](const char *name) {
        const auto script = library.find(QString::fromLatin1(name)).script;
        EXPECT_NE(script, nullptr) << name;
        QStringList reasons;
        if (script) {
            const rules::FaceSupport support = rules::checkSupport(script->faces.first());
            for (const rules::AbilitySupport &ab : support.abilities) {
                reasons.append(ab.reasons);
            }
        }
        return reasons;
    };
    EXPECT_TRUE(reasonsOf("Test Disc").isEmpty()) << reasonsOf("Test Disc").join(",").toStdString();
    EXPECT_TRUE(reasonsOf("Test Mana").isEmpty());
    EXPECT_TRUE(reasonsOf("Test Free").isEmpty());
    // G9b: the source's own sacrifice, energy, draw and a mandatory sacrifice are paid now.
    for (const char *name : {"Test Selfsac", "Test Nick", "Test Energy", "Test Draw", "Test Mand"}) {
        EXPECT_TRUE(reasonsOf(name).isEmpty()) << name << ": " << reasonsOf(name).join(",").toStdString();
    }
    // G9c: an amount from an SVar and a cost of several parts are paid now; two parts of one kind stay manual.
    for (const char *name : {"Test Xenergy", "Test Xlife", "Test Xdisc", "Test Xmana", "Test Clife", "Test Csac",
                             "Test Mdisc", "Test Mtwo"}) {
        EXPECT_TRUE(reasonsOf(name).isEmpty()) << name << ": " << reasonsOf(name).join(",").toStdString();
    }
    EXPECT_TRUE(reasonsOf("Test Mdd").contains(QStringLiteral("trigger-cost:Discard<1/Card> Discard<1/Card>")))
        << reasonsOf("Test Mdd").join(",").toStdString();
}

// #4238: guard test. No unless-cost route may judge payability from the floating pool alone and then decline without
// asking: a short pool can still be paid by tapping sources. Only the shared unlessManaUnpayable (pool short AND no
// source the payer controls could pay) may use unlessManaShort; the routes ask unlessPayerMightPayMana instead.
TEST(UnlessCostGuardTest, NoRouteCallsUnlessManaShortToDeclineWithoutAsking)
{
    const QString relative =
        QStringLiteral("libcockatrice_network/libcockatrice/network/server/remote/game/server_card_effects.cpp");
    QString root;
    QDir dir = QFileInfo(QString::fromUtf8(__FILE__)).absoluteDir();
    for (int up = 0; up < 8; ++up) {
        if (QFile::exists(dir.filePath(relative))) {
            root = dir.absolutePath();
            break;
        }
        if (!dir.cdUp()) {
            break;
        }
    }
    if (root.isEmpty()) {
        dir = QDir::current();
        for (int up = 0; up < 8 && root.isEmpty(); ++up) {
            if (QFile::exists(dir.filePath(relative))) {
                root = dir.absolutePath();
                break;
            }
            if (!dir.cdUp()) {
                break;
            }
        }
    }
    ASSERT_FALSE(root.isEmpty()) << "could not find the source tree from " << __FILE__;
    const QString gameDir =
        QDir(root).filePath(QStringLiteral("libcockatrice_network/libcockatrice/network/server/remote/game"));
    // The resolver is split over these files. The one that defines the helpers comes first.
    const QStringList resolverFiles = {QStringLiteral("effects/unless_payment.cpp"),
                                       QStringLiteral("server_card_effects.cpp"),
                                       QStringLiteral("effects/link_expand.cpp"),
                                       QStringLiteral("effects/resolve_segment.cpp"),
                                       QStringLiteral("effects/resolve_segment_support.cpp"),
                                       QStringLiteral("effects/resolve_targets.cpp"),
                                       QStringLiteral("effects/resolve_undo.cpp"),
                                       QStringLiteral("effects/creature_damage.cpp"),
                                       QStringLiteral("effects/token_arm.cpp"),
                                       QStringLiteral("effects/resolve_internal.h")};
    QStringList lines;
    QStringList places;
    for (const QString &name : resolverFiles) {
        QFile file(QDir(gameDir).filePath(name));
        ASSERT_TRUE(file.open(QIODevice::ReadOnly)) << file.fileName().toStdString();
        const QStringList fileLines = QString::fromUtf8(file.readAll()).split(QLatin1Char('\n'));
        for (int i = 0; i < fileLines.size(); ++i) {
            // The header's declaration of the shared helper is not a route that uses it.
            if (name.endsWith(QLatin1String(".h")) &&
                fileLines[i].startsWith(QLatin1String("bool unlessManaUnpayable("))) {
                continue;
            }
            lines << fileLines[i];
            places << QStringLiteral("%1:%2").arg(name).arg(i + 1);
        }
    }
    int unpayableStart = -1;
    for (int i = 0; i < lines.size(); ++i) {
        if (lines[i].contains(QLatin1String("bool unlessManaUnpayable("))) {
            unpayableStart = i;
            break;
        }
    }
    ASSERT_GE(unpayableStart, 0) << "the shared unlessManaUnpayable helper must stay";
    int unpayableEnd = -1;
    int depth = 0;
    bool opened = false;
    for (int i = unpayableStart; i < lines.size(); ++i) {
        for (const QChar c : lines[i]) {
            if (c == QLatin1Char('{')) {
                ++depth;
                opened = true;
            } else if (c == QLatin1Char('}')) {
                --depth;
            }
        }
        if (opened && depth == 0) {
            unpayableEnd = i;
            break;
        }
    }
    ASSERT_GT(unpayableEnd, unpayableStart);
    const QString unpayableBody = lines.mid(unpayableStart, unpayableEnd - unpayableStart + 1).join(QLatin1Char('\n'));
    EXPECT_TRUE(unpayableBody.contains(QLatin1String("unlessManaShort(")));
    EXPECT_TRUE(unpayableBody.contains(QLatin1String("unlessPayerMightPayMana(")))
        << "the shared decline helper must ask whether the payer controls a possible mana source";

    QStringList bad;
    bool routeUsesSharedHelper = false;
    for (int i = 0; i < lines.size(); ++i) {
        const QString trimmed = lines[i].trimmed();
        if (trimmed.startsWith(QLatin1String("//")) || trimmed.startsWith(QLatin1String("*"))) {
            continue;
        }
        if (lines[i].contains(QLatin1String("unlessManaUnpayable(")) && i < unpayableStart - 1) {
            routeUsesSharedHelper = true;
        }
        if (lines[i].contains(QLatin1String("unlessManaUnpayable(")) && i > unpayableEnd) {
            routeUsesSharedHelper = true;
        }
        if (!lines[i].contains(QLatin1String("unlessManaShort("))) {
            continue;
        }
        if (trimmed.startsWith(QLatin1String("bool unlessManaShort(")) ||
            lines[i].contains(QLatin1String("return !unlessManaCovers("))) {
            continue; // the definition / inverse helper itself
        }
        if (i >= unpayableStart && i <= unpayableEnd) {
            continue; // the one shared decline check, which also calls unlessPayerMightPayMana
        }
        bad << QStringLiteral("%1: %2").arg(places[i], trimmed);
    }
    EXPECT_TRUE(routeUsesSharedHelper) << "unless-cost routes must use the shared unlessManaUnpayable / payer check";
    EXPECT_TRUE(bad.isEmpty()) << "unless-cost routes calling unlessManaShort directly can decline without asking a "
                                  "payer whose untapped sources could pay (use unlessManaUnpayable / "
                                  "unlessPayerMightPayMana instead):\n"
                               << bad.join(QLatin1Char('\n')).toStdString();

    // No other game source may call unlessManaShort either.
    QDirIterator it(gameDir, {QStringLiteral("*.cpp"), QStringLiteral("*.h")}, QDir::Files,
                    QDirIterator::Subdirectories);
    QStringList other;
    while (it.hasNext()) {
        const QString path = it.next();
        if (resolverFiles.contains(QDir(gameDir).relativeFilePath(path))) {
            continue;
        }
        QFile otherFile(path);
        if (!otherFile.open(QIODevice::ReadOnly)) {
            continue;
        }
        if (QString::fromUtf8(otherFile.readAll()).contains(QLatin1String("unlessManaShort("))) {
            other << path;
        }
    }
    EXPECT_TRUE(other.isEmpty()) << other.join(QLatin1Char('\n')).toStdString();
}

} // namespace
