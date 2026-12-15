/** @file commander_ninjutsu_test.cpp
 *  @brief Commander ninjutsu: `K:Ninjutsu:<cost>:Commander` is also an ability from the command zone. The commander
 *         enters tapped and attacking, keeps its commander status and tax, and undo puts it back in the command zone.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_prompt.h"
#include "game/server_rules_capabilities.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <QList>
#include <QProcessEnvironment>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_card_support.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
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
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"ninja", "Name:Test Ninja\nManaCost:2 U\nTypes:Creature Ninja\nPT:2/1\nK:Ninjutsu:1 U\n"},
    {"cninja", "Name:Test Commander Ninja\nManaCost:2 U B\nTypes:Legendary Creature Ninja\nPT:2/1\n"
               "K:Ninjutsu:U B:Commander\n"},
};

/// The real script of @p file ("f/fierce_guardianship.txt"), or an empty string.
QString realScript(const QString &file)
{
    const QString folder = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    QFile f(folder + "/" + file);
    return !folder.isEmpty() && f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
}

const char *kRealScripts[][2] = {
    {"s/silent_hallcreeper.txt", "silent hallcreeper"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Bear", "Test Ninja", "Test Commander Ninja"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

struct Paid
{
    Response::ResponseCode code = Response::RespInternalError;
    Response_PayCost response;
    bool hasResponse = false;

    [[nodiscard]] bool hasIssueContaining(const char *text) const
    {
        for (const std::string &issue : response.issues()) {
            if (QString::fromStdString(issue).contains(QLatin1String(text))) {
                return true;
            }
        }
        return false;
    }
};

struct Pay
{
    bool preview = false;
    int kicks = -1; ///< times kicked; negative sends none
    bool alt = false;
    bool buyback = false;
    bool hasPayment = false;
    int w = 0, u = 0, b = 0, r = 0, g = 0, c = 0;
    QList<int> sources;          ///< card ids to tap (ability 0)
    QList<QString> sourceChoice; ///< one choice per source, empty for none
};

class CommanderNinjutsuTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        for (const auto &[file, name] : kRealScripts) {
            const QString text = realScript(file);
            if (!text.isEmpty()) {
                server.library.addScript(name, text);
            }
        }
        for (int i = 0; i < 2; ++i) {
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
                          .maxPlayers = 2,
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
        for (int i = 0; i < 2; ++i) {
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
        game->setActivePhase(3); // FLASH-TIMING: first main phase, so sorcery-speed casts are allowed
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from hand or library to @p to and returns it.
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

    static void move(Server_Player *player, Server_Card *card, const char *from, const char *to)
    {
        CardToMove cardToMove;
        cardToMove.set_card_id(card->getId());
        GameEventStorage ges;
        ASSERT_EQ(player->moveCard(ges, zone(player, from), {&cardToMove}, zone(player, to), 0, 0), Response::RespOk);
    }

    static Server_Counter *counter(Server_Player *player, const QString &name)
    {
        for (Server_Counter *c : player->getCounters()) {
            if (c->getName() == name) {
                return c;
            }
        }
        return nullptr;
    }

    static int pool(Server_Player *player, const QString &name)
    {
        const Server_Counter *c = counter(player, name);
        return c ? c->getCount() : -1;
    }

    static void setPool(Server_Player *player, const QString &name, int value)
    {
        Server_Counter *c = counter(player, name);
        ASSERT_NE(c, nullptr);
        ASSERT_TRUE(c->setCount(value) || c->getCount() == value);
    }

    static Paid pay(Server_Player *player, const Server_Card *spell, GameEventStorage &ges, const Pay &p = {})
    {
        Command_PayCost cmd;
        cmd.set_card_id(spell ? spell->getId() : 12345);
        cmd.set_preview(p.preview);
        if (p.kicks >= 0) {
            cmd.set_kicks(p.kicks);
        }
        if (p.buyback) {
            cmd.set_buyback(true);
        }
        if (p.alt) {
            cmd.set_alt_cost(true);
        }
        if (p.hasPayment) {
            auto *m = cmd.mutable_payment();
            m->set_w(p.w);
            m->set_u(p.u);
            m->set_b(p.b);
            m->set_r(p.r);
            m->set_g(p.g);
            m->set_c(p.c);
        }
        for (int i = 0; i < p.sources.size(); ++i) {
            auto *source = cmd.add_sources();
            source->set_card_id(p.sources[i]);
            if (!p.sourceChoice.value(i).isEmpty()) {
                source->add_choice(p.sourceChoice[i].toStdString());
            }
        }
        ResponseContainer rc(0);
        Paid result;
        result.code = player->cmdPayCost(cmd, rc, ges);
        if (auto *re = dynamic_cast<Response_PayCost *>(rc.getResponseExtension())) {
            result.response = *re;
            result.hasResponse = true;
        }
        return result;
    }

    static Response::ResponseCode undoMana(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoMana cmd;
        ResponseContainer rc(0);
        return player->cmdUndoMana(cmd, rc, ges);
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

    /// Moves every card called @p name out of the hand of @p player into the library.
    static void emptyHandOf(Server_Player *player, const QString &name)
    {
        for (Server_Card *card : zone(player, ZoneNames::HAND)->getCards()) {
            if (card->getName() == name) {
                move(player, card, ZoneNames::HAND, ZoneNames::DECK);
            }
        }
    }

    /// Answers the open prompt with option @p index, or cancels it when negative.
    void answer(Server_Player *player, int index)
    {
        const PendingResolve *prompt = game->getPendingResolve();
        ASSERT_NE(prompt, nullptr);
        Command_PromptResponse cmd;
        cmd.set_prompt_id(prompt->promptId);
        if (index < 0) {
            cmd.set_cancel(true);
        } else {
            cmd.add_option(index);
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->cmdPromptResponse(cmd, rc, ges), Response::RespOk);
    }

    static int handSize(Server_Player *player)
    {
        return zone(player, ZoneNames::HAND)->getCards().size();
    }
};

Response::ResponseCode combatStep(Server_Player *p, Command_ConfirmCombat::Step step, GameEventStorage &ges)
{
    Command_ConfirmCombat cmd;
    cmd.set_step(step);
    cmd.set_force(true);
    ResponseContainer rc(0);
    return p->cmdConfirmCombat(cmd, rc, ges);
}
} // namespace

/// Player 0 attacks player 1 with a bear; blockers are confirmed with none declared. Returns the bear.
#define ATTACK_UNBLOCKED(bear)                                                                                         \
    startGame(true);                                                                                                   \
    Server_Player *p = players[0];                                                                                     \
    Server_Card *bear = put(p, "Test Bear");                                                                           \
    ASSERT_NE(bear, nullptr);                                                                                          \
    game->setActivePhase(5);                                                                                           \
    {                                                                                                                  \
        Command_DeclareAttacker decl;                                                                                  \
        decl.set_card_id(bear->getId());                                                                               \
        decl.set_defender_player_id(1);                                                                                \
        decl.set_defender_card_id(-1);                                                                                 \
        decl.set_force(true);                                                                                          \
        ResponseContainer rcd(0);                                                                                      \
        GameEventStorage gesd;                                                                                         \
        ASSERT_EQ(p->cmdDeclareAttacker(decl, rcd, gesd), Response::RespOk);                                           \
        ASSERT_EQ(combatStep(p, Command_ConfirmCombat::ATTACKERS, gesd), Response::RespOk);                            \
        game->setActivePhase(6);                                                                                       \
        ASSERT_EQ(combatStep(players[1], Command_ConfirmCombat::BLOCKERS, gesd), Response::RespOk);                    \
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

static Server_Card *inHand(Server_Player *p, const QString &name)
{
    for (Server_Card *card : p->getZones().value(ZoneNames::HAND)->getCards()) {
        if (card->getName() == name) {
            return card;
        }
    }
    return nullptr;
}

namespace
{
const char *kTax = "Tax: Test Commander Ninja";

/// Registers the hand copy of the commander ninja as player 0's commander and moves it to the command zone.
Server_Card *commanderInCommandZone(Server_Player *p)
{
    Server_Card *card = inHand(p, "Test Commander Ninja");
    if (!card) {
        for (Server_Card *c : p->getZones().value(ZoneNames::DECK)->getCards()) {
            if (c->getName() == QLatin1String("Test Commander Ninja")) {
                CardToMove pull;
                pull.set_card_id(int(p->getZones().value(ZoneNames::DECK)->getCards().indexOf(c)));
                GameEventStorage g;
                p->moveCard(g, p->getZones().value(ZoneNames::DECK), {&pull}, p->getZones().value(ZoneNames::HAND), 0,
                            0);
                break;
            }
        }
        card = inHand(p, "Test Commander Ninja");
    }
    if (!card) {
        return nullptr;
    }
    GameEventStorage reg;
    p->registerCommander(card, &reg, false);
    CardToMove move;
    move.set_card_id(card->getId());
    GameEventStorage ges;
    p->moveCard(ges, p->getZones().value(ZoneNames::HAND), {&move}, p->getZones().value(ZoneNames::COMMAND), 0, 0);
    for (Server_Card *c : p->getZones().value(ZoneNames::COMMAND)->getCards()) {
        if (c->getName() == QLatin1String("Test Commander Ninja")) {
            return c;
        }
    }
    return nullptr;
}

Response::ResponseCode
activate(Server_Player *p, Server_Card *card, int index, const char *zoneName, GameEventStorage &ges)
{
    Command_ActivateAbility cmd;
    cmd.set_card_id(card->getId());
    cmd.set_ability_index(index);
    cmd.set_zone(zoneName);
    ResponseContainer rc(0);
    return p->cmdActivateAbility(cmd, rc, ges);
}
} // namespace

TEST_F(CommanderNinjutsuTest, TheKeywordGivesAnAbilityFromTheHandAndOneFromTheCommandZone)
{
    startGame();
    Server_Card *hand = put(players[0], "Test Commander Ninja", ZoneNames::HAND);
    ASSERT_NE(hand, nullptr);
    GameEventStorage ges;
    EXPECT_EQ(activate(players[0], hand, 0, ZoneNames::HAND, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 1);
    GameEventStorage ges2;
    EXPECT_NE(activate(players[0], hand, 1, ZoneNames::HAND, ges2), Response::RespOk)
        << "the command-zone ability can't be activated from the hand";
}

TEST_F(CommanderNinjutsuTest, TheCommandZoneAbilityCannotBeActivatedFromTheHandOrByTheHandAbilityFromTheCommandZone)
{
    startGame(true);
    Server_Card *cmdr = commanderInCommandZone(players[0]);
    ASSERT_NE(cmdr, nullptr);
    GameEventStorage ges;
    EXPECT_NE(activate(players[0], cmdr, 0, ZoneNames::COMMAND, ges), Response::RespOk)
        << "the hand ability is not available from the command zone";
    EXPECT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 0);
    GameEventStorage ges2;
    EXPECT_EQ(activate(players[0], cmdr, 1, ZoneNames::COMMAND, ges2), Response::RespOk)
        << refusalOf(ges2).toStdString();
    EXPECT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 1);
}

TEST_F(CommanderNinjutsuTest, PlainNinjutsuHasNoCommandZoneAbility)
{
    startGame();
    Server_Card *ninja = put(players[0], "Test Ninja", ZoneNames::HAND);
    ASSERT_NE(ninja, nullptr);
    GameEventStorage ges;
    EXPECT_NE(activate(players[0], ninja, 1, ZoneNames::HAND, ges), Response::RespOk);
}

TEST_F(CommanderNinjutsuTest, ThePlayerPutsTheCommanderInTappedAttackingAndItKeepsCommanderStatusAndTax)
{
    ATTACK_UNBLOCKED(bear)
    Server_Card *cmdr = commanderInCommandZone(p);
    ASSERT_NE(cmdr, nullptr);
    ASSERT_TRUE(cmdr->isCommander());
    const int taxBefore = pool(p, kTax);
    ASSERT_GE(taxBefore, 0) << "the commander has a tax counter";
    GameEventStorage ges;
    ASSERT_EQ(activate(p, cmdr, 1, ZoneNames::COMMAND, ges), Response::RespOk) << refusalOf(ges).toStdString();
    Server_Card *token = zone(p, ZoneNames::STACK)->getCards().last();
    setPool(p, "u", 1);
    setPool(p, "b", 1);
    GameEventStorage payGes;
    pay(p, token, payGes, Pay{.hasPayment = false});
    ASSERT_NE(game->getPendingResolve(), nullptr) << "the attacker to return is asked for";
    answer(p, 0);
    EXPECT_NE(inHand(p, "Test Bear"), nullptr);
    GameEventStorage resolveGes;
    ASSERT_EQ(resolve(p, token, resolveGes), Response::RespOk) << refusalOf(resolveGes).toStdString();
    EXPECT_EQ(zone(p, ZoneNames::COMMAND)->getCards().size(), 0);
    ASSERT_EQ(zone(p, ZoneNames::TABLE)->getCards().size(), 1);
    Server_Card *entered = zone(p, ZoneNames::TABLE)->getCards().first();
    EXPECT_EQ(entered->getName(), QString("Test Commander Ninja"));
    EXPECT_TRUE(entered->getTapped());
    EXPECT_TRUE(entered->getAttacking());
    EXPECT_TRUE(entered->isCommander());
    EXPECT_EQ(pool(p, kTax), taxBefore) << "it was not cast, so no tax is added: " << pool(p, kTax) << " vs "
                                        << taxBefore;
    const CombatAttack *attack = game->getCombat().findAttack(0, entered->getId());
    ASSERT_NE(attack, nullptr);
    EXPECT_EQ(attack->defenderPlayerId, 1);

    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(p, undoGes), Response::RespOk);
    EXPECT_EQ(zone(p, ZoneNames::TABLE)->getCards().size(), 0);
    ASSERT_EQ(zone(p, ZoneNames::COMMAND)->getCards().size(), 1) << "undo puts the commander back in the command zone";
    EXPECT_TRUE(zone(p, ZoneNames::COMMAND)->getCards().first()->isCommander());
}

TEST_F(CommanderNinjutsuTest, WithAutomationOffTheCommandZoneAbilityIsRefused)
{
    startGame(true, false);
    Server_Card *cmdr = commanderInCommandZone(players[0]);
    ASSERT_NE(cmdr, nullptr);
    GameEventStorage ges;
    EXPECT_NE(activate(players[0], cmdr, 1, ZoneNames::COMMAND, ges), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 0);
}
